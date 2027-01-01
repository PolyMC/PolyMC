/****************************************************************************
**
** Copyright (C) 2013 Digia Plc and/or its subsidiary(-ies).
** Contact: http://www.qt-project.org/legal
**
** This file is part of the Qt Solutions component.
**
** $QT_BEGIN_LICENSE:BSD$
** You may use this file under the terms of the BSD license as follows:
**
** "Redistribution and use in source and binary forms, with or without
** modification, are permitted provided that the following conditions are
** met:
**   * Redistributions of source code must retain the above copyright
**     notice, this list of conditions and the following disclaimer.
**   * Redistributions in binary form must reproduce the above copyright
**     notice, this list of conditions and the following disclaimer in
**     the documentation and/or other materials provided with the
**     distribution.
**   * Neither the name of Digia Plc and its Subsidiary(-ies) nor the names
**     of its contributors may be used to endorse or promote products derived
**     from this software without specific prior written permission.
**
**
** THIS SOFTWARE IS PROVIDED BY THE COPYRIGHT HOLDERS AND CONTRIBUTORS
** "AS IS" AND ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT
** LIMITED TO, THE IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR
** A PARTICULAR PURPOSE ARE DISCLAIMED. IN NO EVENT SHALL THE COPYRIGHT
** OWNER OR CONTRIBUTORS BE LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL,
** SPECIAL, EXEMPLARY, OR CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT
** LIMITED TO, PROCUREMENT OF SUBSTITUTE GOODS OR SERVICES; LOSS OF USE,
** DATA, OR PROFITS; OR BUSINESS INTERRUPTION) HOWEVER CAUSED AND ON ANY
** THEORY OF LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY, OR TORT
** (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE
** OF THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE."
**
** $QT_END_LICENSE$
**
****************************************************************************/


#include "LocalPeer.h"
#include <QCoreApplication>
#include <QDataStream>
#include <QElapsedTimer>
#include <QLocalServer>
#include <QLocalSocket>
#include <QDir>
#include <QFileInfo>
#include <QLockFile>
#include <QMetaObject>
#include <QPointer>
#include <QRegularExpression>
#include <QTimer>

#if defined(Q_OS_WIN)
#include <qt_windows.h>
#include <accctrl.h>
#include <aclapi.h>
#include <sddl.h>
#include <string>
#include <vector>
#endif
#if defined(Q_OS_UNIX)
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <sys/un.h>
#include <unistd.h>
#endif

#include <bit>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <thread>
#include <type_traits>
#include <QCryptographicHash>

static const char* ack = "ack";

namespace
{
constexpr int k_receive_timeout_ms = 2000;
constexpr int k_ack_timeout_ms = 1000;
constexpr quint32 k_max_message_bytes = 16 * 1024 * 1024;

enum class PeerAuthResult
{
    Authorized,
    Rejected,
    NeedsImpersonation,
};

#if defined(Q_OS_WIN)
bool queryTokenUserSid(HANDLE token, std::vector<uint64_t>& storage,
                       PSID& out_sid, DWORD& out_error)
{
    out_error = ERROR_SUCCESS;
    DWORD size = 0;
    GetTokenInformation(token, TokenUser, nullptr, 0, &size);
    if (size == 0 || GetLastError() != ERROR_INSUFFICIENT_BUFFER)
    {
        out_error = GetLastError();
        return false;
    }
    storage.assign(
        (static_cast<size_t>(size) + sizeof(uint64_t) - 1) / sizeof(uint64_t),
        0);
    if (!GetTokenInformation(token, TokenUser, storage.data(), size, &size))
    {
        out_error = GetLastError();
        return false;
    }
    auto* user = static_cast<PTOKEN_USER>(static_cast<void*>(storage.data()));
    if (!user->User.Sid || !IsValidSid(user->User.Sid))
    {
        out_error = ERROR_INVALID_SID;
        return false;
    }
    out_sid = user->User.Sid;
    return true;
}

bool queryTokenIntegrity(HANDLE token, std::vector<uint64_t>& storage,
                         PSID& out_sid, DWORD& out_rid, DWORD& out_error)
{
    out_error = ERROR_SUCCESS;
    DWORD size = 0;
    GetTokenInformation(token, TokenIntegrityLevel, nullptr, 0, &size);
    if (size == 0 || GetLastError() != ERROR_INSUFFICIENT_BUFFER)
    {
        out_error = GetLastError();
        return false;
    }
    storage.assign(
        (static_cast<size_t>(size) + sizeof(uint64_t) - 1) / sizeof(uint64_t),
        0);
    if (!GetTokenInformation(token, TokenIntegrityLevel, storage.data(), size,
                             &size))
    {
        out_error = GetLastError();
        return false;
    }
    auto* label = static_cast<PTOKEN_MANDATORY_LABEL>(
        static_cast<void*>(storage.data()));
    if (!label->Label.Sid || !IsValidSid(label->Label.Sid))
    {
        out_error = ERROR_INVALID_SID;
        return false;
    }
    const UCHAR count = *GetSidSubAuthorityCount(label->Label.Sid);
    if (count == 0)
    {
        out_error = ERROR_INVALID_SID;
        return false;
    }
    out_sid = label->Label.Sid;
    out_rid = *GetSidSubAuthority(label->Label.Sid,
                                  static_cast<DWORD>(count - 1));
    return true;
}

bool queryCurrentUserAndIntegrity(std::vector<uint64_t>& user_storage,
                                  PSID& out_user_sid,
                                  std::vector<uint64_t>& il_storage,
                                  PSID& out_il_sid, DWORD& out_il_rid)
{
    HANDLE token = nullptr;
    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &token))
    {
        return false;
    }
    DWORD err = ERROR_SUCCESS;
    const bool ok =
        queryTokenUserSid(token, user_storage, out_user_sid, err) &&
        queryTokenIntegrity(token, il_storage, out_il_sid, out_il_rid, err);
    CloseHandle(token);
    return ok;
}

bool queryProcessUserAndIntegrity(DWORD pid,
                                  std::vector<uint64_t>& user_storage,
                                  PSID& out_user_sid, DWORD& out_il_rid,
                                  DWORD& out_error)
{
    out_error = ERROR_SUCCESS;
    HANDLE proc = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    if (!proc)
    {
        out_error = GetLastError();
        return false;
    }
    HANDLE token = nullptr;
    if (!OpenProcessToken(proc, TOKEN_QUERY, &token))
    {
        out_error = GetLastError();
        CloseHandle(proc);
        return false;
    }
    CloseHandle(proc);
    std::vector<uint64_t> il_storage;
    PSID il_sid = nullptr;
    const bool ok =
        queryTokenUserSid(token, user_storage, out_user_sid, out_error) &&
        queryTokenIntegrity(token, il_storage, il_sid, out_il_rid, out_error);
    CloseHandle(token);
    return ok;
}

QString currentUserScopeTag()
{
    std::vector<uint64_t> user_buf;
    std::vector<uint64_t> il_buf;
    PSID sid = nullptr;
    PSID il_sid = nullptr;
    DWORD il_rid = 0;
    if (queryCurrentUserAndIntegrity(user_buf, sid, il_buf, il_sid, il_rid))
    {
        LPWSTR sid_str = nullptr;
        if (ConvertSidToStringSidW(sid, &sid_str) && sid_str != nullptr)
        {
            const QString tag =
                QLatin1String("sid:") + QString::fromWCharArray(sid_str);
            LocalFree(sid_str);
            return tag;
        }
    }
    DWORD session_id = 0;
    if (::ProcessIdToSessionId(GetCurrentProcessId(), &session_id))
    {
        return QLatin1String("win-session:") + QString::number(session_id, 16);
    }
    return QLatin1String("win-unknown");
}

QString currentUserShortTag()
{
    const QByteArray digest =
        QCryptographicHash::hash(currentUserScopeTag().toUtf8(),
                                 QCryptographicHash::Sha256)
            .left(6)
            .toHex();
    return QString::fromLatin1(digest);
}

QString fullPipeNameFor(const QString& socket_name)
{
    if (socket_name.startsWith(QLatin1String("\\\\.\\pipe\\")))
    {
        return socket_name;
    }
    return QLatin1String("\\\\.\\pipe\\") + socket_name;
}

HANDLE createFirstPipeAnchor(const QString& socket_name, DWORD& out_error)
{
    out_error = ERROR_SUCCESS;
    std::vector<uint64_t> user_buf;
    std::vector<uint64_t> il_buf;
    PSID self_sid = nullptr;
    PSID self_il_sid = nullptr;
    DWORD self_il_rid = 0;
    if (!queryCurrentUserAndIntegrity(user_buf, self_sid, il_buf, self_il_sid,
                                      self_il_rid))
    {
        out_error = GetLastError();
        return INVALID_HANDLE_VALUE;
    }

    SECURITY_DESCRIPTOR sd{};
    if (!InitializeSecurityDescriptor(&sd, SECURITY_DESCRIPTOR_REVISION))
    {
        out_error = GetLastError();
        return INVALID_HANDLE_VALUE;
    }

    const DWORD sid_len = GetLengthSid(self_sid);
    const DWORD dacl_bytes =
        static_cast<DWORD>(sizeof(ACL) + sizeof(ACCESS_ALLOWED_ACE) -
                           sizeof(DWORD)) +
        sid_len;
    std::vector<uint64_t> dacl_buf(
        (static_cast<size_t>(dacl_bytes) + sizeof(uint64_t) - 1) /
            sizeof(uint64_t),
        0);
    PACL dacl = static_cast<PACL>(static_cast<void*>(dacl_buf.data()));
    const DWORD aligned_dacl_bytes =
        static_cast<DWORD>(dacl_buf.size() * sizeof(uint64_t));

    const DWORD il_sid_len = GetLengthSid(self_il_sid);
    const DWORD sacl_bytes =
        static_cast<DWORD>(sizeof(ACL) + sizeof(SYSTEM_MANDATORY_LABEL_ACE) -
                           sizeof(DWORD)) +
        il_sid_len;
    std::vector<uint64_t> sacl_buf(
        (static_cast<size_t>(sacl_bytes) + sizeof(uint64_t) - 1) /
            sizeof(uint64_t),
        0);
    PACL sacl = static_cast<PACL>(static_cast<void*>(sacl_buf.data()));
    const DWORD aligned_sacl_bytes =
        static_cast<DWORD>(sacl_buf.size() * sizeof(uint64_t));

    if (!InitializeAcl(dacl, aligned_dacl_bytes, ACL_REVISION) ||
        !AddAccessAllowedAce(dacl, ACL_REVISION, FILE_ALL_ACCESS, self_sid) ||
        !InitializeAcl(sacl, aligned_sacl_bytes, ACL_REVISION) ||
        !AddMandatoryAce(sacl, ACL_REVISION, 0,
                         SYSTEM_MANDATORY_LABEL_NO_WRITE_UP, self_il_sid) ||
        !SetSecurityDescriptorOwner(&sd, self_sid, FALSE) ||
        !SetSecurityDescriptorDacl(&sd, TRUE, dacl, FALSE) ||
        !SetSecurityDescriptorSacl(&sd, TRUE, sacl, FALSE))
    {
        out_error = GetLastError();
        return INVALID_HANDLE_VALUE;
    }

    SECURITY_ATTRIBUTES sa{};
    sa.nLength = sizeof(SECURITY_ATTRIBUTES);
    sa.bInheritHandle = FALSE;
    sa.lpSecurityDescriptor = &sd;

    const std::wstring wide_name = fullPipeNameFor(socket_name).toStdWString();
    HANDLE handle = CreateNamedPipeW(
        wide_name.c_str(),
        PIPE_ACCESS_DUPLEX | FILE_FLAG_OVERLAPPED |
            FILE_FLAG_FIRST_PIPE_INSTANCE,
        PIPE_TYPE_BYTE | PIPE_READMODE_BYTE | PIPE_WAIT |
            PIPE_REJECT_REMOTE_CLIENTS,
        PIPE_UNLIMITED_INSTANCES, 0, 0, 3000, &sa);
    if (handle == INVALID_HANDLE_VALUE)
    {
        out_error = GetLastError();
    }
    return handle;
}

HANDLE openSelfPipeClient(const QString& socket_name)
{
    const std::wstring wide_name = fullPipeNameFor(socket_name).toStdWString();
    return CreateFileW(wide_name.c_str(), GENERIC_READ | GENERIC_WRITE, 0,
                       nullptr, OPEN_EXISTING, 0, nullptr);
}

PeerAuthResult authorizePeerSocket(const QLocalSocket& socket, bool is_server)
{
    static_assert(sizeof(qintptr) == sizeof(HANDLE),
                  "qintptr and HANDLE must have the same size");
    const qintptr desc = socket.socketDescriptor();
    if (desc == -1 || desc == 0)
    {
        return PeerAuthResult::Rejected;
    }
    const HANDLE pipe = std::bit_cast<HANDLE>(desc);
    if (pipe == INVALID_HANDLE_VALUE)
    {
        return PeerAuthResult::Rejected;
    }

    std::vector<uint64_t> self_buf;
    std::vector<uint64_t> self_il_buf;
    PSID self_sid = nullptr;
    PSID self_il_sid = nullptr;
    DWORD self_il_rid = 0;
    if (!queryCurrentUserAndIntegrity(self_buf, self_sid, self_il_buf,
                                      self_il_sid, self_il_rid))
    {
        return PeerAuthResult::Rejected;
    }

    if (is_server)
    {
        ULONG client_pid = 0;
        if (!GetNamedPipeClientProcessId(pipe, &client_pid))
        {
            return PeerAuthResult::Rejected;
        }
        std::vector<uint64_t> peer_buf;
        PSID peer_sid = nullptr;
        DWORD peer_il_rid = 0;
        DWORD err = ERROR_SUCCESS;
        if (queryProcessUserAndIntegrity(client_pid, peer_buf, peer_sid,
                                         peer_il_rid, err))
        {
            return (EqualSid(peer_sid, self_sid) != FALSE &&
                    peer_il_rid >= self_il_rid)
                       ? PeerAuthResult::Authorized
                       : PeerAuthResult::Rejected;
        }
        // Higher-IL same-user client (ERROR_ACCESS_DENIED) or short-lived
        // client that already exited after writing (ERROR_INVALID_PARAMETER):
        // defer exact token verification to ImpersonateNamedPipeClient() right
        // after the header bytes are read from the pipe.
        if (err == ERROR_ACCESS_DENIED || err == ERROR_INVALID_PARAMETER)
        {
            return PeerAuthResult::NeedsImpersonation;
        }
        return PeerAuthResult::Rejected;
    }

    ULONG server_pid = 0;
    if (!GetNamedPipeServerProcessId(pipe, &server_pid))
    {
        return PeerAuthResult::Rejected;
    }
    std::vector<uint64_t> peer_buf;
    PSID peer_sid = nullptr;
    DWORD peer_il_rid = 0;
    DWORD err = ERROR_SUCCESS;
    if (!queryProcessUserAndIntegrity(server_pid, peer_buf, peer_sid,
                                      peer_il_rid, err))
    {
        // Fail closed on ERROR_ACCESS_DENIED too so lower-IL clients never
        // drive a higher-IL server across the UAC boundary.
        return PeerAuthResult::Rejected;
    }
    return (EqualSid(peer_sid, self_sid) != FALSE &&
            self_il_rid >= peer_il_rid)
               ? PeerAuthResult::Authorized
               : PeerAuthResult::Rejected;
}

bool verifyPipeClientByImpersonation(const QLocalSocket& socket)
{
    static_assert(sizeof(qintptr) == sizeof(HANDLE),
                  "qintptr and HANDLE must have the same size");
    const qintptr desc = socket.socketDescriptor();
    if (desc == -1 || desc == 0)
    {
        return false;
    }
    const HANDLE pipe = std::bit_cast<HANDLE>(desc);
    if (pipe == INVALID_HANDLE_VALUE)
    {
        return false;
    }

    std::vector<uint64_t> self_buf;
    std::vector<uint64_t> self_il_buf;
    PSID self_sid = nullptr;
    PSID self_il_sid = nullptr;
    DWORD self_il_rid = 0;
    if (!queryCurrentUserAndIntegrity(self_buf, self_sid, self_il_buf,
                                      self_il_sid, self_il_rid))
    {
        return false;
    }

    if (!ImpersonateNamedPipeClient(pipe))
    {
        return false;
    }
    HANDLE thread_token = nullptr;
    const BOOL got_token = OpenThreadToken(GetCurrentThread(), TOKEN_QUERY,
                                           TRUE, &thread_token);
    RevertToSelf();
    if (!got_token || !thread_token)
    {
        return false;
    }

    std::vector<uint64_t> peer_buf;
    std::vector<uint64_t> peer_il_buf;
    PSID peer_sid = nullptr;
    PSID peer_il_sid = nullptr;
    DWORD peer_il_rid = 0;
    DWORD err = ERROR_SUCCESS;
    const bool ok =
        queryTokenUserSid(thread_token, peer_buf, peer_sid, err) &&
        queryTokenIntegrity(thread_token, peer_il_buf, peer_il_sid,
                            peer_il_rid, err) &&
        EqualSid(peer_sid, self_sid) != FALSE && peer_il_rid >= self_il_rid;
    CloseHandle(thread_token);
    return ok;
}
#elif defined(Q_OS_UNIX)
QString currentUserScopeTag()
{
    return QLatin1String("uid:") +
           QString::number(static_cast<qulonglong>(::geteuid()));
}

QString currentUserShortTag()
{
    return QString::number(static_cast<qulonglong>(::geteuid()), 16);
}

bool isPrivateOwnedDir(const QString& dir_path)
{
    if (dir_path.isEmpty() || !dir_path.startsWith(QLatin1Char('/')))
    {
        return false;
    }
    const QByteArray encoded = QFile::encodeName(dir_path);
    struct stat st{};
    if (::lstat(encoded.constData(), &st) != 0)
    {
        return false;
    }
    return S_ISDIR(st.st_mode) && st.st_uid == ::geteuid() &&
           (st.st_mode & 0077U) == 0 &&
           ::access(encoded.constData(), R_OK | W_OK | X_OK) == 0;
}

bool fitsUnixSocketPath(const QString& dir_path, const QString& base_name)
{
    constexpr size_t k_max_sun_path = sizeof(sockaddr_un::sun_path);
    const QByteArray encoded_dir = QFile::encodeName(dir_path);
    const QByteArray encoded_base = QFile::encodeName(base_name);
    const size_t full_len = static_cast<size_t>(encoded_dir.size()) + 1 +
                            static_cast<size_t>(encoded_base.size()) + 1;
    // QLocalServer with UserAccessOption creates "<dir>/<6-char>/s" first.
    const size_t temp_len = static_cast<size_t>(encoded_dir.size()) + 10;
    return full_len <= k_max_sun_path && temp_len <= k_max_sun_path;
}

bool ensurePrivateDir(const QString& dir_path)
{
    const QByteArray encoded = QFile::encodeName(dir_path);
    ::mkdir(encoded.constData(), 0700);
    return isPrivateOwnedDir(dir_path);
}

QString resolveUnixRuntimeDir(const QString& base_name)
{
    // 1. Prefer verified XDG_RUNTIME_DIR (user-owned, mode 0700).
    const QString xdg_runtime =
        QDir::cleanPath(qEnvironmentVariable("XDG_RUNTIME_DIR"));
    if (isPrivateOwnedDir(xdg_runtime) &&
        fitsUnixSocketPath(xdg_runtime, base_name))
    {
        return xdg_runtime;
    }

    // 2. If tempPath itself is already user-private (e.g. macOS $TMPDIR), use
    //    it directly to keep sun_path short.
    const QString temp_dir = QDir::cleanPath(QDir::tempPath());
    if (isPrivateOwnedDir(temp_dir) && fitsUnixSocketPath(temp_dir, base_name))
    {
        return temp_dir;
    }

    // 3. Create a private per-user directory inside tempPath.
    const QString temp_private =
        temp_dir + QLatin1String("/polymc-ipc-") + currentUserShortTag();
    if (fitsUnixSocketPath(temp_private, base_name) &&
        ensurePrivateDir(temp_private))
    {
        return temp_private;
    }

    // 4. If another local user squatted temp_private, fall back to a private
    //    directory inside $HOME (which no other user can squat).
    const QString home = QDir::cleanPath(qEnvironmentVariable("HOME"));
    if (!home.isEmpty() && home.startsWith(QLatin1Char('/')))
    {
        const QString cache_root = home + QLatin1String("/.cache");
        const QByteArray encoded_cache = QFile::encodeName(cache_root);
        ::mkdir(encoded_cache.constData(), 0700);
        const QString home_private = cache_root + QLatin1String("/polymc-ipc");
        if (fitsUnixSocketPath(home_private, base_name) &&
            ensurePrivateDir(home_private))
        {
            return home_private;
        }
    }

    // 5. Last resort if both private locations are unavailable or exceed
    //    sun_path limits.
    return temp_dir;
}

bool isOwnedByOtherUser(const QString& path)
{
    const QByteArray encoded = QFile::encodeName(path);
    struct stat st{};
    return ::lstat(encoded.constData(), &st) == 0 && st.st_uid != ::geteuid();
}

bool canSafelyRemoveStaleSocket(const QString& socket_path)
{
    const QByteArray encoded = QFile::encodeName(socket_path);
    struct stat st{};
    if (::lstat(encoded.constData(), &st) != 0)
    {
        return false;
    }
    return S_ISSOCK(st.st_mode) && st.st_uid == ::geteuid();
}

PeerAuthResult authorizePeerSocket(const QLocalSocket& socket,
                                   bool /*is_server*/)
{
    const qintptr desc = socket.socketDescriptor();
    if (desc < 0 || desc > std::numeric_limits<int>::max())
    {
        return PeerAuthResult::Rejected;
    }
    int fd = -1;
    if constexpr (std::is_same_v<qintptr, int>)
    {
        fd = desc;
    }
    else
    {
        fd = static_cast<int>(desc);
    }
#if defined(Q_OS_LINUX)
    struct ucred cred{};
    socklen_t len = sizeof(cred);
    if (::getsockopt(fd, SOL_SOCKET, SO_PEERCRED, &cred, &len) != 0 ||
        len != sizeof(cred))
    {
        return PeerAuthResult::Rejected;
    }
    return cred.uid == ::geteuid() ? PeerAuthResult::Authorized
                                   : PeerAuthResult::Rejected;
#elif defined(Q_OS_MACOS) || defined(Q_OS_FREEBSD) || defined(Q_OS_OPENBSD)
    uid_t peer_uid = 0;
    gid_t peer_gid = 0;
    if (::getpeereid(fd, &peer_uid, &peer_gid) != 0)
    {
        return PeerAuthResult::Rejected;
    }
    return peer_uid == ::geteuid() ? PeerAuthResult::Authorized
                                   : PeerAuthResult::Rejected;
#elif defined(Q_OS_NETBSD)
    struct unpcbid cred{};
    socklen_t len = sizeof(cred);
    if (::getsockopt(fd, 0, LOCAL_PEEREID, &cred, &len) != 0 ||
        len != sizeof(cred))
    {
        return PeerAuthResult::Rejected;
    }
    return cred.unp_euid == ::geteuid() ? PeerAuthResult::Authorized
                                        : PeerAuthResult::Rejected;
#else
    (void)fd;
    return PeerAuthResult::Rejected;
#endif
}
#endif

int remainingTimeoutMs(const QElapsedTimer& timer, int timeout)
{
    if (timeout < 0)
    {
        return -1;
    }
    const qint64 remaining = static_cast<qint64>(timeout) - timer.elapsed();
    return remaining > 0 ? static_cast<int>(remaining) : 0;
}

bool isSocketWaitTimeout(const QLocalSocket& socket, int timeout)
{
    if (socket.error() == QLocalSocket::SocketTimeoutError)
    {
        return true;
    }
    // On Windows (qlocalsocket_win.cpp), waitForBytesWritten() and
    // waitForReadyRead() return false on timeout without setting
    // SocketTimeoutError, leaving error() == UnknownSocketError while the
    // socket remains in ConnectedState.
    return timeout >= 0 && socket.state() == QLocalSocket::ConnectedState &&
           socket.error() == QLocalSocket::UnknownSocketError;
}

bool connectToPeerSocket(QLocalSocket& socket, const QString& socket_name,
                         int timeout)
{
    const int tries = 2;
    const int connect_timeout = timeout < 0 ? -1 : timeout / 2;
    for (int i = 0; i < tries; ++i)
    {
        // Try twice, in case the other instance is just starting up
        socket.connectToServer(socket_name);
        if (socket.waitForConnected(connect_timeout))
        {
            if (authorizePeerSocket(socket, false) ==
                PeerAuthResult::Authorized)
            {
                return true;
            }
            qWarning("QtLocalPeer: Rejecting connection to unauthorized peer "
                     "at %s",
                     qPrintable(socket_name));
            socket.abort();
            return false;
        }
        if (i < (tries - 1))
        {
            std::this_thread::sleep_for(std::chrono::milliseconds(250));
        }
    }
    return false;
}

bool readExactBytes(QLocalSocket& socket, qsizetype count,
                    const QElapsedTimer& timer, int timeout, QByteArray& out)
{
    out.clear();
    out.reserve(count);
    while (out.size() < count)
    {
        if (socket.bytesAvailable() > 0)
        {
            const QByteArray chunk = socket.read(count - out.size());
            if (!chunk.isEmpty())
            {
                out.append(chunk);
                continue;
            }
        }
        if (socket.state() == QLocalSocket::UnconnectedState)
        {
            return false;
        }
        const int wait_ms = remainingTimeoutMs(timer, timeout);
        if (timeout >= 0 && wait_ms <= 0)
        {
            return false;
        }
        if (!socket.waitForReadyRead(wait_ms))
        {
            if (socket.bytesAvailable() == 0)
            {
                return false;
            }
        }
    }
    return true;
}

class LocalPeerConnection : public QObject
{
    Q_OBJECT

public:
    LocalPeerConnection(QLocalSocket* socket, LocalPeer* parent,
                        bool needs_impersonation = false)
        : QObject(parent),
          m_peer(parent),
          m_socket(socket)
#if defined(Q_OS_WIN)
          ,
          m_needs_impersonation(needs_impersonation)
#endif
    {
#if !defined(Q_OS_WIN)
        (void)needs_impersonation;
#endif
        m_socket->setParent(this);
        m_timeout.setSingleShot(true);
        connect(&m_timeout, &QTimer::timeout, this,
                &LocalPeerConnection::onTimeout);
        connect(m_socket, &QLocalSocket::readyRead, this,
                &LocalPeerConnection::onReadyRead);
        connect(m_socket, &QLocalSocket::disconnected, this,
                &LocalPeerConnection::onDisconnected);
        connect(m_socket, &QLocalSocket::errorOccurred, this,
                &LocalPeerConnection::onError);
    }

    void closeImmediately()
    {
        m_finished = true;
        m_timeout.stop();
        if (m_socket)
        {
            disconnect(m_socket, nullptr, this, nullptr);
            m_socket->abort();
        }
    }

    void start()
    {
        m_timeout.start(k_receive_timeout_ms);
        if (m_socket->bytesAvailable() > 0)
        {
            onReadyRead();
        }
        if (!m_finished && m_socket->state() == QLocalSocket::UnconnectedState)
        {
            onDisconnected();
        }
    }

private Q_SLOTS:
    void onReadyRead()
    {
        if (m_finished)
        {
            return;
        }

        if (m_state == State::ReadingHeader)
        {
            if (m_socket->bytesAvailable() <
                static_cast<qint64>(sizeof(quint32)))
            {
                return;
            }
            QDataStream ds(m_socket);
            ds >> m_expected_size;
            if (ds.status() != QDataStream::Ok)
            {
                qWarning("QtLocalPeer: Failed to read message header: %s",
                         qPrintable(m_socket->errorString()));
                finish();
                return;
            }
#if defined(Q_OS_WIN)
            if (m_needs_impersonation)
            {
                m_needs_impersonation = false;
                if (!verifyPipeClientByImpersonation(*m_socket))
                {
                    qWarning("QtLocalPeer: Rejecting connection after "
                             "impersonation check");
                    finish();
                    return;
                }
            }
#endif
            // Messages are small commands, don't let anyone connecting make us
            // allocate gigabytes.
            if (m_expected_size > k_max_message_bytes)
            {
                qWarning("QtLocalPeer: Refusing message of %u bytes",
                         m_expected_size);
                finish();
                return;
            }
            m_buffer.reserve(static_cast<qsizetype>(m_expected_size));
            m_state = State::ReadingBody;
        }

        if (m_state == State::ReadingBody)
        {
            const qsizetype expected = static_cast<qsizetype>(m_expected_size);
            while (m_buffer.size() < expected && m_socket->bytesAvailable() > 0)
            {
                const qint64 remaining = expected - m_buffer.size();
                const QByteArray chunk = m_socket->read(remaining);
                if (chunk.isEmpty())
                {
                    break;
                }
                m_buffer.append(chunk);
            }

            if (m_buffer.size() == expected)
            {
                m_state = State::AwaitingReply;
                m_timeout.stop();
                QMetaObject::invokeMethod(
                    this, &LocalPeerConnection::dispatchReceived,
                    Qt::QueuedConnection);
            }
        }
    }

    void dispatchReceived()
    {
        if (m_finished)
        {
            return;
        }

        const QByteArray payload = std::move(m_buffer);
        m_buffer.clear();

        QPointer<LocalPeerConnection> self(this);
        QPointer<LocalPeer> peer(m_peer);
        QByteArray reply;
        if (peer)
        {
            peer->dispatchRequest(payload, reply);
        }
        if (!self || m_finished)
        {
            return;
        }
        if (m_socket->state() == QLocalSocket::UnconnectedState)
        {
            finish();
            return;
        }
        m_state = State::SendingAck;
        m_socket->write(ack, qstrlen(ack));
        if (!reply.isEmpty() &&
            reply.size() <= static_cast<qsizetype>(k_max_message_bytes))
        {
            QDataStream ds(m_socket);
            ds.writeBytes(reply.constData(), static_cast<uint>(reply.size()));
        }
        m_socket->flush();

        if (m_socket->state() == QLocalSocket::UnconnectedState)
        {
            finish();
            return;
        }
        m_timeout.start(k_ack_timeout_ms);
    }

    void onDisconnected()
    {
        if (m_finished)
        {
            return;
        }
        if ((m_state == State::ReadingHeader ||
             m_state == State::ReadingBody) &&
            m_socket->bytesAvailable() > 0)
        {
            onReadyRead();
            if (m_finished)
            {
                return;
            }
        }
        if (m_state == State::AwaitingReply)
        {
            // A complete request is already queued for dispatchReceived(); do
            // not drop it just because the peer closed its write/read side
            // early. dispatchReceived() will finish() after handling it.
            return;
        }
        if (m_state == State::ReadingHeader)
        {
            qWarning(
                "QtLocalPeer: Connection closed before receiving a message: %s",
                qPrintable(m_socket->errorString()));
        }
        else if (m_state == State::ReadingBody)
        {
            qWarning("QtLocalPeer: Message reception failed %s",
                     qPrintable(m_socket->errorString()));
        }
        finish();
    }

    void onError(QLocalSocket::LocalSocketError error)
    {
        if (m_finished)
        {
            return;
        }
        if (error == QLocalSocket::PeerClosedError)
        {
            if (m_socket->state() == QLocalSocket::UnconnectedState)
            {
                onDisconnected();
            }
            return;
        }
        if (m_state == State::AwaitingReply)
        {
            return;
        }
        if (m_state != State::SendingAck)
        {
            qWarning("QtLocalPeer: Message reception failed %s",
                     qPrintable(m_socket->errorString()));
        }
        finish();
    }

    void onTimeout()
    {
        if (m_finished)
        {
            return;
        }
        if (m_state == State::ReadingHeader)
        {
            qWarning(
                "QtLocalPeer: Connection closed before receiving a message: "
                "timed out");
        }
        else if (m_state == State::ReadingBody)
        {
            qWarning("QtLocalPeer: Message reception failed: timed out");
        }
        finish();
    }

private:
    enum class State
    {
        ReadingHeader,
        ReadingBody,
        AwaitingReply,
        SendingAck
    };

    void finish()
    {
        if (m_finished)
        {
            return;
        }
        m_finished = true;
        m_timeout.stop();
        disconnect(m_socket, nullptr, this, nullptr);
        if (m_socket->state() != QLocalSocket::UnconnectedState)
        {
            m_socket->disconnectFromServer();
        }
        deleteLater();
    }

    QPointer<LocalPeer> m_peer;
    QLocalSocket* m_socket = nullptr;
    QTimer m_timeout;
    QByteArray m_buffer;
    quint32 m_expected_size = 0;
    State m_state = State::ReadingHeader;
#if defined(Q_OS_WIN)
    bool m_needs_impersonation = false;
#endif
    bool m_finished = false;
};
}  // namespace

ApplicationId ApplicationId::fromTraditionalApp()
{
    QString protoId = QCoreApplication::applicationFilePath();
#if defined(Q_OS_WIN)
    protoId = protoId.toLower();
#endif
    auto prefix = protoId.section(QLatin1Char('/'), -1);
    prefix.remove(QRegularExpression("[^a-zA-Z]"));
    prefix.truncate(6);
    QByteArray idc = protoId.toUtf8();
    quint16 idNum = qChecksum(idc);
    auto socketName = QLatin1String("qtsingleapp-") + prefix + QLatin1Char('-') +
                      QString::number(idNum, 16) + QLatin1Char('-') +
                      currentUserShortTag();
    return ApplicationId(socketName);
}

ApplicationId ApplicationId::fromPath(const QString& dataPath)
{
    QString normalizedPath;
    if (!dataPath.isEmpty())
    {
        const QFileInfo info(dataPath);
        normalizedPath = info.canonicalFilePath();
        if (normalizedPath.isEmpty())
        {
            normalizedPath = QDir::cleanPath(info.absoluteFilePath());
        }
#if defined(Q_OS_WIN)
        normalizedPath = normalizedPath.toLower();
#endif
    }
    QCryptographicHash hash(QCryptographicHash::Algorithm::Sha256);
    hash.addData(currentUserScopeTag().toUtf8());
    hash.addData(QByteArrayView("\0", 1));
    hash.addData(normalizedPath.toUtf8());
    const QByteArray digest = hash.result().left(16).toHex();
    return ApplicationId(QLatin1String("qtsingleapp-") +
                         QString::fromLatin1(digest));
}

ApplicationId ApplicationId::fromCustomId(const QString& id)
{
    return ApplicationId(QLatin1String("qtsingleapp-") + id + QLatin1Char('-') +
                         currentUserShortTag());
}

ApplicationId ApplicationId::fromRawString(const QString& id)
{
    return ApplicationId(id);
}

LocalPeer::LocalPeer(QObject * parent, const ApplicationId &appId)
    : QObject(parent), id(appId)
{
    const QString base_name = id.toString();
#if defined(Q_OS_UNIX)
    const QString runtime_dir = resolveUnixRuntimeDir(base_name);
    socketName = runtime_dir + QLatin1Char('/') + base_name;
    const QString lockName = socketName + QLatin1String(".lock");
#else
    socketName = base_name;
    const QString lockName = QDir(QDir::tempPath()).absolutePath() +
                             QLatin1Char('/') + socketName +
                             QLatin1String(".lock");
#endif
    lockFile.reset(new QLockFile(lockName));
    lockFile->setStaleLockTime(0);
    server.reset(new QLocalServer());
    server->setSocketOptions(QLocalServer::UserAccessOption);
}

LocalPeer::~LocalPeer()
{
    // Destroy active client connections before closing server and releasing
    // lockFile so all server-side pipe/socket handles close while locked.
    const auto connections = findChildren<LocalPeerConnection*>(
        QString(), Qt::FindDirectChildrenOnly);
    for (LocalPeerConnection* conn : connections)
    {
        conn->closeImmediately();
        delete conn;
    }
    server.reset();
    lockFile.reset();
}

ApplicationId LocalPeer::applicationId() const
{
    return id;
}

QString LocalPeer::socketPath() const
{
    return socketName;
}

QString LocalPeer::lockPath() const
{
    return lockFile ? lockFile->fileName() : QString();
}

bool LocalPeer::tryLockWithStaleCleanup()
{
    bool locked = lockFile->tryLock();
    if (!locked && lockFile->error() == QLockFile::LockFailedError)
    {
        qint64 pid = 0;
        bool hasInfo = lockFile->getLockInfo(&pid, nullptr, nullptr);
        if (!hasInfo)
        {
            // Give a simultaneously starting peer a moment to finish writing
            // lock metadata before treating an empty/corrupt file as stale.
            std::this_thread::sleep_for(std::chrono::milliseconds(50));
            hasInfo = lockFile->getLockInfo(&pid, nullptr, nullptr);
        }

        // With staleLockTime(0), QLockFile will not clean up an empty/corrupt
        // lock file, nor a stale lock whose PID happens to match ours (e.g.
        // across PID namespaces). removeStaleLockFile() still refuses to delete
        // the file while an active handle or flock holds it.
        if (!hasInfo || pid == QCoreApplication::applicationPid())
        {
            if (lockFile->removeStaleLockFile())
            {
                locked = lockFile->tryLock();
            }
        }
    }
    return locked;
}

bool LocalPeer::probeSocketListening() const
{
    QLocalSocket probe;
    probe.connectToServer(socketName);
    if (probe.waitForConnected(250))
    {
        const bool same_user =
            authorizePeerSocket(probe, false) == PeerAuthResult::Authorized;
        probe.abort();
        return same_user;
    }
    return false;
}

bool LocalPeer::isClient()
{
    if (lockFile->isLocked() || server->isListening())
        return false;

    if (!tryLockWithStaleCleanup())
    {
        if (lockFile->error() == QLockFile::LockFailedError)
        {
#if defined(Q_OS_UNIX)
            if (isOwnedByOtherUser(lockFile->fileName()))
            {
                qWarning("QtLocalPeer: Lock file %s is owned by another user",
                         qPrintable(lockFile->fileName()));
                return probeSocketListening();
            }
#endif
            return true;
        }

        qWarning("QtLocalPeer: Failed to lock %s (error %d)",
                 qPrintable(lockFile->fileName()),
                 static_cast<int>(lockFile->error()));

        // Lock file could not be created; probe whether a live instance is listening
        if (probeSocketListening())
        {
            return true;
        }
    }

#if defined(Q_OS_WIN)
    DWORD anchor_err = ERROR_SUCCESS;
    HANDLE anchor = INVALID_HANDLE_VALUE;
    for (int attempt = 0; attempt < 10; ++attempt)
    {
        anchor = createFirstPipeAnchor(socketName, anchor_err);
        if (anchor != INVALID_HANDLE_VALUE)
        {
            break;
        }
        if (anchor_err != ERROR_ACCESS_DENIED || probeSocketListening())
        {
            break;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(25));
    }
    if (anchor == INVALID_HANDLE_VALUE)
    {
        const QByteArray name_utf8 = socketName.toUtf8();
        qWarning("QtSingleCoreApplication: refusing to listen on local pipe "
                 "%s (first-instance creation failed, error %lu)",
                 name_utf8.constData(), anchor_err);
        return false;
    }
    // Occupy anchor with a self-client handle before server->listen() so
    // racing external clients cannot connect to anchor and get dropped when
    // anchor closes.
    HANDLE self_client = openSelfPipeClient(socketName);
    const bool res = server->listen(socketName);
    if (self_client != INVALID_HANDLE_VALUE)
    {
        CloseHandle(self_client);
    }
    CloseHandle(anchor);
#else
    bool res = server->listen(socketName);
    if (!res && server->serverError() == QAbstractSocket::AddressInUseError &&
        canSafelyRemoveStaleSocket(socketName))
    {
        QLocalServer::removeServer(socketName);
        res = server->listen(socketName);
    }
#endif
    if (!res)
        qWarning("QtSingleCoreApplication: listen on local socket failed, %s", qPrintable(server->errorString()));
    QObject::connect(server.get(), &QLocalServer::newConnection, this, &LocalPeer::receiveConnection, Qt::UniqueConnection);
    return false;
}

bool LocalPeer::isOtherInstanceRunning()
{
    if (lockFile->isLocked() || server->isListening())
    {
        return false;
    }

    if (!QFileInfo::exists(lockFile->fileName()))
    {
        return false;
    }

    if (tryLockWithStaleCleanup())
    {
        lockFile->unlock();
        return false;
    }

    if (lockFile->error() == QLockFile::LockFailedError)
    {
#if defined(Q_OS_UNIX)
        if (isOwnedByOtherUser(lockFile->fileName()))
        {
            return probeSocketListening();
        }
#endif
        return true;
    }

    return probeSocketListening();
}

LocalPeer::LockStatus LocalPeer::tryAcquireLockWithStatus()
{
    if (lockFile->isLocked() || server->isListening())
    {
        return LockStatus::Acquired;
    }

    if (tryLockWithStaleCleanup())
    {
        return LockStatus::Acquired;
    }

    if (lockFile->error() == QLockFile::LockFailedError)
    {
#if defined(Q_OS_UNIX)
        if (isOwnedByOtherUser(lockFile->fileName()))
        {
            qWarning("QtLocalPeer: Lock file %s is owned by another user",
                     qPrintable(lockFile->fileName()));
            return probeSocketListening() ? LockStatus::AlreadyLocked
                                          : LockStatus::Error;
        }
#endif
        return LockStatus::AlreadyLocked;
    }

    qWarning("QtLocalPeer: Failed to lock %s (error %d)",
             qPrintable(lockFile->fileName()),
             static_cast<int>(lockFile->error()));

    return probeSocketListening() ? LockStatus::AlreadyLocked
                                  : LockStatus::Error;
}

bool LocalPeer::tryAcquireLock()
{
    return tryAcquireLockWithStatus() == LockStatus::Acquired;
}


LocalPeer::SendStatus LocalPeer::sendMessageWithStatus(
    const QByteArray &message, int timeout)
{
    QLocalSocket socket;
    if (!connectToPeerSocket(socket, socketName, timeout))
    {
        return SendStatus::NoListener;
    }

    QDataStream ds(&socket);
    ds.writeBytes(message.constData(), static_cast<uint>(message.size()));
    if (!socket.waitForBytesWritten(timeout))
    {
        if (socket.error() == QLocalSocket::PeerClosedError ||
            socket.state() == QLocalSocket::UnconnectedState)
        {
            return SendStatus::PeerClosed;
        }
        return SendStatus::TimedOut;
    }

    // wait for 'ack'
    const qint64 ackLen = static_cast<qint64>(qstrlen(ack));
    QElapsedTimer ackTimer;
    ackTimer.start();
    while (socket.bytesAvailable() < ackLen)
    {
        int waitMs = -1;
        if (timeout >= 0)
        {
            const qint64 remainingMs = static_cast<qint64>(timeout) - ackTimer.elapsed();
            if (remainingMs <= 0)
            {
                return SendStatus::TimedOut;
            }
            waitMs = static_cast<int>(remainingMs);
        }
        if (!socket.waitForReadyRead(waitMs))
        {
            if (socket.error() == QLocalSocket::PeerClosedError ||
                socket.state() == QLocalSocket::UnconnectedState)
            {
                return SendStatus::PeerClosed;
            }
            return SendStatus::TimedOut;
        }
    }

    // make sure we got 'ack'
    if (socket.read(ackLen) != ack)
    {
        return SendStatus::TimedOut;
    }
    return SendStatus::Delivered;
}

LocalPeerRequestStatus LocalPeer::sendRequestToExisting(
    const QByteArray &message, QByteArray &reply, int timeout)
{
    reply.clear();
    if (message.size() > static_cast<qsizetype>(k_max_message_bytes))
    {
        return LocalPeerRequestStatus::Failed;
    }

    QLocalSocket socket;
    if (!connectToPeerSocket(socket, socketName, timeout))
    {
        return LocalPeerRequestStatus::NotConnected;
    }

    QElapsedTimer timer;
    timer.start();

    QDataStream ds(&socket);
    ds.writeBytes(message.constData(), static_cast<uint>(message.size()));
    if (!socket.waitForBytesWritten(remainingTimeoutMs(timer, timeout)))
    {
        if (socket.error() == QLocalSocket::PeerClosedError ||
            socket.state() == QLocalSocket::UnconnectedState)
        {
            return LocalPeerRequestStatus::PeerClosed;
        }
        return isSocketWaitTimeout(socket, timeout)
                   ? LocalPeerRequestStatus::TimedOut
                   : LocalPeerRequestStatus::Failed;
    }

    const qsizetype ack_len = static_cast<qsizetype>(qstrlen(ack));
    QByteArray ack_bytes;
    if (!readExactBytes(socket, ack_len, timer, timeout, ack_bytes))
    {
        if (ack_bytes.isEmpty() &&
            (socket.error() == QLocalSocket::PeerClosedError ||
             socket.state() == QLocalSocket::UnconnectedState))
        {
            return LocalPeerRequestStatus::PeerClosed;
        }
        return isSocketWaitTimeout(socket, timeout)
                   ? LocalPeerRequestStatus::TimedOut
                   : LocalPeerRequestStatus::Failed;
    }
    if (ack_bytes != ack)
    {
        return LocalPeerRequestStatus::Failed;
    }

    QByteArray header;
    if (!readExactBytes(socket, static_cast<qsizetype>(sizeof(quint32)), timer,
                        timeout, header))
    {
        return isSocketWaitTimeout(socket, timeout)
                   ? LocalPeerRequestStatus::TimedOut
                   : LocalPeerRequestStatus::Failed;
    }

    quint32 reply_size = 0;
    QDataStream header_stream(header);
    header_stream >> reply_size;
    if (header_stream.status() != QDataStream::Ok ||
        reply_size > k_max_message_bytes)
    {
        return LocalPeerRequestStatus::Failed;
    }

    if (!readExactBytes(socket, static_cast<qsizetype>(reply_size), timer,
                        timeout, reply))
    {
        reply.clear();
        return isSocketWaitTimeout(socket, timeout)
                   ? LocalPeerRequestStatus::TimedOut
                   : LocalPeerRequestStatus::Failed;
    }
    return LocalPeerRequestStatus::Ok;
}

void LocalPeer::dispatchRequest(const QByteArray &message, QByteArray &reply)
{
    Q_EMIT requestReceived(message, &reply);
}

void LocalPeer::receiveConnection()
{
    while (QLocalSocket* socket = server->nextPendingConnection())
    {
        const PeerAuthResult auth = authorizePeerSocket(*socket, true);
        if (auth == PeerAuthResult::Rejected)
        {
            qWarning("QtLocalPeer: Rejecting connection from unauthorized "
                     "peer");
            socket->abort();
            socket->deleteLater();
            continue;
        }
        auto* connection = new LocalPeerConnection(
            socket, this, auth == PeerAuthResult::NeedsImpersonation);
        connection->start();
    }
}

#include "LocalPeer.moc"
