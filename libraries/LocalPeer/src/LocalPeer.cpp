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
#include <string>
#include <thread>
#include <vector>
#include <QCryptographicHash>

static const char* ack = "ack";

namespace
{
constexpr int k_receive_timeout_ms = 2000;
constexpr int k_ack_timeout_ms = 1000;
constexpr quint32 k_max_message_bytes = 16 * 1024 * 1024;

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

bool queryCurrentUserSid(std::vector<uint64_t>& storage, PSID& out_sid)
{
    HANDLE token = nullptr;
    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &token))
    {
        return false;
    }
    DWORD err = ERROR_SUCCESS;
    const bool ok = queryTokenUserSid(token, storage, out_sid, err);
    CloseHandle(token);
    return ok;
}

bool queryProcessUserSid(DWORD pid, std::vector<uint64_t>& storage,
                         PSID& out_sid, DWORD& out_error)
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
    const bool ok = queryTokenUserSid(token, storage, out_sid, out_error);
    CloseHandle(token);
    return ok;
}

QString currentUserScopeTag()
{
    std::vector<uint64_t> storage;
    PSID sid = nullptr;
    if (queryCurrentUserSid(storage, sid))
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

HANDLE createFirstPipeAnchor(const QString& socket_name)
{
    std::vector<uint64_t> user_buf;
    PSID self_sid = nullptr;
    if (!queryCurrentUserSid(user_buf, self_sid))
    {
        return INVALID_HANDLE_VALUE;
    }

    SECURITY_DESCRIPTOR sd{};
    if (!InitializeSecurityDescriptor(&sd, SECURITY_DESCRIPTOR_REVISION))
    {
        return INVALID_HANDLE_VALUE;
    }

    const DWORD sid_len = GetLengthSid(self_sid);
    const DWORD acl_bytes =
        static_cast<DWORD>(sizeof(ACL) + sizeof(ACCESS_ALLOWED_ACE) -
                           sizeof(DWORD)) +
        sid_len;
    std::vector<uint64_t> acl_buf(
        (static_cast<size_t>(acl_bytes) + sizeof(uint64_t) - 1) /
            sizeof(uint64_t),
        0);
    PACL acl = static_cast<PACL>(static_cast<void*>(acl_buf.data()));
    const DWORD aligned_acl_bytes =
        static_cast<DWORD>(acl_buf.size() * sizeof(uint64_t));
    if (!InitializeAcl(acl, aligned_acl_bytes, ACL_REVISION) ||
        !AddAccessAllowedAce(acl, ACL_REVISION, FILE_ALL_ACCESS, self_sid) ||
        !SetSecurityDescriptorOwner(&sd, self_sid, FALSE) ||
        !SetSecurityDescriptorDacl(&sd, TRUE, acl, FALSE))
    {
        return INVALID_HANDLE_VALUE;
    }

    SECURITY_ATTRIBUTES sa{};
    sa.nLength = sizeof(SECURITY_ATTRIBUTES);
    sa.bInheritHandle = FALSE;
    sa.lpSecurityDescriptor = &sd;

    QString full_name = socket_name;
    if (!full_name.startsWith(QLatin1String("\\\\.\\pipe\\")))
    {
        full_name.prepend(QLatin1String("\\\\.\\pipe\\"));
    }
    const std::wstring wide_name = full_name.toStdWString();
    return CreateNamedPipeW(
        wide_name.c_str(),
        PIPE_ACCESS_DUPLEX | FILE_FLAG_OVERLAPPED |
            FILE_FLAG_FIRST_PIPE_INSTANCE,
        PIPE_TYPE_BYTE | PIPE_READMODE_BYTE | PIPE_WAIT |
            PIPE_REJECT_REMOTE_CLIENTS,
        PIPE_UNLIMITED_INSTANCES, 0, 0, 3000, &sa);
}

bool isSameUserPeer(const QLocalSocket& socket, bool is_server)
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
    PSID self_sid = nullptr;
    if (!queryCurrentUserSid(self_buf, self_sid))
    {
        return false;
    }

    if (is_server)
    {
        ULONG client_pid = 0;
        if (!GetNamedPipeClientProcessId(pipe, &client_pid))
        {
            return false;
        }
        std::vector<uint64_t> peer_buf;
        PSID peer_sid = nullptr;
        DWORD err = ERROR_SUCCESS;
        if (!queryProcessUserSid(client_pid, peer_buf, peer_sid, err))
        {
            return false;
        }
        return EqualSid(peer_sid, self_sid) != FALSE;
    }

    ULONG server_pid = 0;
    if (!GetNamedPipeServerProcessId(pipe, &server_pid))
    {
        return false;
    }
    std::vector<uint64_t> peer_buf;
    PSID peer_sid = nullptr;
    DWORD err = ERROR_SUCCESS;
    if (queryProcessUserSid(server_pid, peer_buf, peer_sid, err))
    {
        return EqualSid(peer_sid, self_sid) != FALSE;
    }
    if (err != ERROR_ACCESS_DENIED)
    {
        return false;
    }

    // Unelevated client connecting to an elevated server owned by the same
    // user: OpenProcess fails with ERROR_ACCESS_DENIED, so verify the pipe's
    // kernel owner SID matches our own TokenUser SID (explicitly set by
    // createFirstPipeAnchor()).
    PSID owner_sid = nullptr;
    PSECURITY_DESCRIPTOR sd = nullptr;
    if (GetSecurityInfo(pipe, SE_KERNEL_OBJECT, OWNER_SECURITY_INFORMATION,
                        &owner_sid, nullptr, nullptr, nullptr, &sd) !=
        ERROR_SUCCESS)
    {
        return false;
    }
    const bool owner_ok = owner_sid != nullptr && IsValidSid(owner_sid) &&
                          EqualSid(owner_sid, self_sid) != FALSE;
    LocalFree(sd);
    return owner_ok;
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

bool canSafelyRemoveStaleSocket(const QString& socket_name)
{
    const QString full_path =
        socket_name.startsWith(QLatin1Char('/'))
            ? socket_name
            : QDir::cleanPath(QDir::tempPath()) + QLatin1Char('/') +
                  socket_name;
    const QByteArray encoded = QFile::encodeName(full_path);
    struct stat st{};
    if (::lstat(encoded.constData(), &st) != 0)
    {
        return false;
    }
    return st.st_uid == ::geteuid();
}

bool isSameUserPeer(const QLocalSocket& socket, bool /*is_server*/)
{
    const qintptr desc = socket.socketDescriptor();
    if (desc < 0)
    {
        return false;
    }
    const int fd = static_cast<int>(desc);
#if defined(Q_OS_LINUX)
    struct ucred cred{};
    socklen_t len = sizeof(cred);
    if (::getsockopt(fd, SOL_SOCKET, SO_PEERCRED, &cred, &len) != 0 ||
        len != sizeof(cred))
    {
        return false;
    }
    return cred.uid == ::geteuid();
#elif defined(Q_OS_MACOS) || defined(Q_OS_FREEBSD) || defined(Q_OS_OPENBSD)
    uid_t peer_uid = 0;
    gid_t peer_gid = 0;
    if (::getpeereid(fd, &peer_uid, &peer_gid) != 0)
    {
        return false;
    }
    return peer_uid == ::geteuid();
#elif defined(Q_OS_NETBSD)
    struct unpcbid cred{};
    socklen_t len = sizeof(cred);
    if (::getsockopt(fd, 0, LOCAL_PEEREID, &cred, &len) != 0 ||
        len != sizeof(cred))
    {
        return false;
    }
    return cred.unp_euid == ::geteuid();
#else
    (void)fd;
    return false;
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
            if (isSameUserPeer(socket, false))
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
    LocalPeerConnection(QLocalSocket* socket, LocalPeer* parent)
        : QObject(parent), m_peer(parent), m_socket(socket)
    {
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
    socketName = id.toString();
    QString lockName = QDir(QDir::tempPath()).absolutePath() + QLatin1Char('/') + socketName + QLatin1String(".lock");
    lockFile.reset(new QLockFile(lockName));
    lockFile->setStaleLockTime(0);
    server.reset(new QLocalServer());
    server->setSocketOptions(QLocalServer::UserAccessOption);
}

LocalPeer::~LocalPeer()
{
}

ApplicationId LocalPeer::applicationId() const
{
    return id;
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
        const bool same_user = isSameUserPeer(probe, false);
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
    HANDLE anchor = createFirstPipeAnchor(socketName);
    if (anchor == INVALID_HANDLE_VALUE)
    {
        qWarning("QtSingleCoreApplication: refusing to listen on local pipe "
                 "%s (first-instance creation failed, error %lu)",
                 qPrintable(socketName), GetLastError());
        return false;
    }
    const bool res = server->listen(socketName);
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
        if (!isSameUserPeer(*socket, true))
        {
            qWarning("QtLocalPeer: Rejecting connection from unauthorized "
                     "peer");
            socket->abort();
            socket->deleteLater();
            continue;
        }
        auto* connection = new LocalPeerConnection(socket, this);
        connection->start();
    }
}

#include "LocalPeer.moc"
