// SPDX-License-Identifier: GPL-3.0-only
/*
 *  PolyMC - Minecraft Launcher
 *  Copyright (C) 2022 Sefa Eyeoglu <contact@scrumplex.net>
 *
 *  This program is free software: you can redistribute it and/or modify
 *  it under the terms of the GNU General Public License as published by
 *  the Free Software Foundation, version 3.
 *
 *  This program is distributed in the hope that it will be useful,
 *  but WITHOUT ANY WARRANTY; without even the implied warranty of
 *  MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 *  GNU General Public License for more details.
 *
 *  You should have received a copy of the GNU General Public License
 *  along with this program.  If not, see <https://www.gnu.org/licenses/>.
 *
 * This file incorporates work covered by the following copyright and
 * permission notice:
 *
 *      Copyright 2013-2021 MultiMC Contributors
 *
 *      Licensed under the Apache License, Version 2.0 (the "License");
 *      you may not use this file except in compliance with the License.
 *      You may obtain a copy of the License at
 *
 *          http://www.apache.org/licenses/LICENSE-2.0
 *
 *      Unless required by applicable law or agreed to in writing, software
 *      distributed under the License is distributed on an "AS IS" BASIS,
 *      WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
 *      See the License for the specific language governing permissions and
 *      limitations under the License.
 */

#include "FileSystem.h"
#include "Logging.h"
#include "tasks/TransferProgress.h"

#include <QDebug>
#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QSaveFile>
#include <QSet>
#include <QStandardPaths>
#include <QStringList>
#include <QTextStream>

#include <stdint.h>
#include <string>
#include <string_view>
#include <system_error>
#include <thread>
#include <vector>

#if defined Q_OS_WIN32
#include <sys/utime.h>
#include <wchar.h>
#include <windows.h>
#include <winnls.h>
#else
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#include <utime.h>
#if defined(Q_OS_LINUX) && !defined(POLYMC_HAVE_OPENAT2)
#include <sys/syscall.h>
#if __has_include(<linux/openat2.h>)
#include <linux/openat2.h>
#endif
#endif
#endif

#include <filesystem>

using namespace Qt::StringLiterals;
namespace fs = std::filesystem;

namespace
{
#if defined Q_OS_WIN32

std::wstring toStdString(const QString& path)
{
    if (path.isEmpty())
    {
        return {};
    }
    const QString native = QDir::toNativeSeparators(path);
    if (native.startsWith("\\\\?\\"_L1) || native.startsWith("\\\\.\\"_L1))
    {
        return native.toStdWString();
    }

    const QString abs_path = QDir::toNativeSeparators(
        QDir::cleanPath(QFileInfo(path).absoluteFilePath()));
    if (abs_path.startsWith("\\\\"_L1))
    {
        return QString(u"\\\\?\\UNC\\"_s + QStringView(abs_path).sliced(2))
            .toStdWString();
    }
    return QString(u"\\\\?\\"_s + abs_path).toStdWString();
}

#else

std::string toStdString(const QString& path)
{
    return path.toStdString();
}

#endif
}  // namespace

namespace FS
{

Result<> write(const QString& filename, QByteArrayView data,
               std::optional<QFileDevice::Permissions> permissions) noexcept
{
    const QDir dir = QFileInfo(filename).dir();
    if (!QDir().mkpath(dir.absolutePath()))
    {
        return Unexpected(u"Unable to create folder "_s + dir.dirName() +
                          u" ("_s + dir.absolutePath() + u")"_s);
    }
    QSaveFile file(filename);
    if (!file.open(QSaveFile::WriteOnly))
    {
        return Unexpected(u"Couldn't open "_s + filename +
                          u" for writing: "_s + file.errorString());
    }
    if (data.size() != file.write(data.data(), data.size()))
    {
        file.cancelWriting();
        return Unexpected(u"Error writing data to "_s + filename + u": "_s +
                          file.errorString());
    }
    if (permissions)
    {
        file.setPermissions(*permissions);
    }
    if (!file.commit())
    {
        return Unexpected(u"Error while committing data to "_s + filename +
                          u": "_s + file.errorString());
    }
    return {};
}

Result<QByteArray> read(const QString& filename) noexcept
{
    QFile file(filename);
    if (!file.open(QFile::ReadOnly))
    {
        return Unexpected(u"Unable to open "_s + filename +
                          u" for reading: "_s + file.errorString());
    }
    QByteArray data = file.readAll();
    if (file.error() != QFileDevice::NoError)
    {
        return Unexpected(u"Error reading data from "_s + filename + u": "_s +
                          file.errorString());
    }
    return data;
}

bool updateTimestamp(const QString& filename) noexcept
{
#ifdef Q_OS_WIN32
    const std::wstring filename_utf_16 = toStdString(filename);
    return (_wutime64(filename_utf_16.c_str(), nullptr) == 0);
#else
    const QByteArray encoded_filename = QFile::encodeName(filename);
    return (utime(encoded_filename.constData(), nullptr) == 0);
#endif
}

bool ensureFilePathExists(const QString& path) noexcept
{
    const QFileInfo file_info(path);
    return QDir().mkpath(file_info.path());
}

bool ensureFolderPathExists(const QFileInfo& path) noexcept
{
    return QDir().mkpath(path.filePath());
}

bool ensureFolderPathExists(const QString& path) noexcept
{
    return ensureFolderPathExists(QFileInfo(path));
}

namespace
{
QString canonicalizeExistingPrefix(const QString& path, int depth);
#if defined Q_OS_WIN32
bool deleteNativePath(const std::wstring& path, DWORD* error = nullptr);
QString resolveExistingWindowsPath(const QString& path);
bool isNameSurrogateReparsePoint(const std::wstring& path);
#endif

constexpr unsigned int k_max_copy_workers = 4;

unsigned int chooseWorkerCount(size_t tasks, size_t threshold,
                               unsigned int maxworkers)
{
    if (tasks < threshold)
    {
        return 1;
    }
    const unsigned int hw = std::thread::hardware_concurrency();
    if (hw <= 1)
    {
        return 1;
    }
    const unsigned int capped_tasks =
        tasks > maxworkers ? maxworkers : static_cast<unsigned int>(tasks);
    const unsigned int worker_limit = qMin(hw, maxworkers);
    return qMin(capped_tasks, worker_limit);
}

QString canonicalKey(const QString& path)
{
    QString key = canonicalizeExistingPrefix(path, 0);
#ifdef Q_OS_WIN
    key = key.toLower();
#endif
    return key;
}

#if defined Q_OS_WIN32
bool copyRegularFileNative(const QString& source, const QString& target,
                           bool overwrite, std::error_code& error)
{
    const std::wstring src_native = toStdString(source);
    const std::wstring dst_native = toStdString(target);

    if (overwrite)
    {
        const DWORD dst_attrs = GetFileAttributesW(dst_native.c_str());
        if (dst_attrs != INVALID_FILE_ATTRIBUTES)
        {
            const bool dst_surrogate =
                (dst_attrs & FILE_ATTRIBUTE_REPARSE_POINT) != 0 &&
                isNameSurrogateReparsePoint(dst_native);
            if ((dst_attrs & FILE_ATTRIBUTE_DIRECTORY) != 0 && !dst_surrogate)
            {
                error.assign(ERROR_ACCESS_DENIED, std::system_category());
                return true;
            }
            if (!dst_surrogate)
            {
                const DWORD src_attrs = GetFileAttributesW(src_native.c_str());
                const bool src_surrogate =
                    src_attrs != INVALID_FILE_ATTRIBUTES &&
                    (src_attrs & FILE_ATTRIBUTE_REPARSE_POINT) != 0 &&
                    isNameSurrogateReparsePoint(src_native);
                if (!src_surrogate)
                {
                    std::error_code eq_ec;
                    if (fs::equivalent(fs::path(src_native),
                                       fs::path(dst_native), eq_ec) &&
                        !eq_ec)
                    {
                        return true;
                    }
                }
            }
            DWORD win_error = ERROR_SUCCESS;
            if (!deleteNativePath(dst_native, &win_error))
            {
                if (win_error != ERROR_SUCCESS)
                {
                    error.assign(static_cast<int>(win_error),
                                 std::system_category());
                }
                else
                {
                    error = std::make_error_code(std::errc::permission_denied);
                }
                return true;
            }
        }
    }

    COPYFILE2_EXTENDED_PARAMETERS params{};
    params.dwSize = sizeof(params);
    params.dwCopyFlags = COPY_FILE_FAIL_IF_EXISTS;
    const HRESULT hr =
        CopyFile2(src_native.c_str(), dst_native.c_str(), &params);
    if (FAILED(hr))
    {
        const int code = (HRESULT_FACILITY(hr) == FACILITY_WIN32)
                             ? HRESULT_CODE(hr)
                             : static_cast<int>(hr);
        error.assign(code, std::system_category());
    }
    return true;
}
#elif defined(POLYMC_HAVE_COPY_FILE_RANGE)
bool copyFdFallbackLoop(int srcfd, int dstfd, int& outerr)
{
    constexpr size_t k_buf_size = 131072;
    std::vector<char> buf(k_buf_size);
    while (true)
    {
        ssize_t nread = ::read(srcfd, buf.data(), buf.size());
        if (nread < 0)
        {
            if (errno == EINTR)
            {
                continue;
            }
            outerr = errno;
            return false;
        }
        if (nread == 0)
        {
            return true;
        }
        size_t written = 0;
        const size_t to_write = static_cast<size_t>(nread);
        while (written < to_write)
        {
            ssize_t nwritten =
                ::write(dstfd, buf.data() + written, to_write - written);
            if (nwritten < 0)
            {
                if (errno == EINTR)
                {
                    continue;
                }
                outerr = errno;
                return false;
            }
            written += static_cast<size_t>(nwritten);
        }
    }
}

bool copyRegularFileNative(const QString& source, const QString& target,
                           bool overwrite, std::error_code& error)
{
    const QByteArray src_enc = QFile::encodeName(source);
    const QByteArray dst_enc = QFile::encodeName(target);
    if (src_enc.isEmpty() || dst_enc.isEmpty())
    {
        return false;
    }

    const int src_fd = ::open(src_enc.constData(), O_RDONLY | O_CLOEXEC);
    if (src_fd < 0)
    {
        error.assign(errno, std::generic_category());
        return true;
    }

    struct stat src_st{};
    if (::fstat(src_fd, &src_st) != 0)
    {
        const int err = errno;
        ::close(src_fd);
        error.assign(err, std::generic_category());
        return true;
    }
    if (!S_ISREG(src_st.st_mode))
    {
        ::close(src_fd);
        return false;
    }

    if (overwrite)
    {
        struct stat dst_st{};
        if (::lstat(dst_enc.constData(), &dst_st) == 0)
        {
            if (S_ISDIR(dst_st.st_mode))
            {
                ::close(src_fd);
                error.assign(EISDIR, std::generic_category());
                return true;
            }
            if (!S_ISLNK(dst_st.st_mode) && dst_st.st_dev == src_st.st_dev &&
                dst_st.st_ino == src_st.st_ino)
            {
                ::close(src_fd);
                return true;
            }
            if (::unlink(dst_enc.constData()) != 0 && errno != ENOENT)
            {
                const int err = errno;
                ::close(src_fd);
                error.assign(err, std::generic_category());
                return true;
            }
        }
    }

    const mode_t mode = src_st.st_mode & 07777;
    const int dst_fd = ::open(dst_enc.constData(),
                              O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, mode);
    if (dst_fd < 0)
    {
        const int err = errno;
        ::close(src_fd);
        error.assign(err, std::generic_category());
        return true;
    }

    bool copy_ok = true;
    int copy_err = 0;
    if (src_st.st_size > 0)
    {
        static std::atomic<bool> cfr_available{true};
        bool use_fallback = !cfr_available.load(std::memory_order_relaxed);
        if (!use_fallback)
        {
            constexpr size_t k_max_cfr_chunk = 0x7ffff000U;
            while (true)
            {
                const ssize_t copied = ::copy_file_range(
                    src_fd, nullptr, dst_fd, nullptr, k_max_cfr_chunk, 0);
                if (copied > 0)
                {
                    continue;
                }
                if (copied == 0)
                {
                    break;
                }
                const int err = errno;
                if (err == EINTR)
                {
                    continue;
                }
                if (err == ENOSYS || err == EPERM)
                {
                    cfr_available.store(false, std::memory_order_relaxed);
                    use_fallback = true;
                    break;
                }
                if (err == EXDEV || err == EINVAL || err == EOPNOTSUPP)
                {
                    use_fallback = true;
                    break;
                }
                copy_ok = false;
                copy_err = err;
                break;
            }
        }
        if (use_fallback)
        {
            copy_ok = copyFdFallbackLoop(src_fd, dst_fd, copy_err);
        }
    }

    if (copy_ok)
    {
        ::fchmod(dst_fd, mode);
    }
    const int close_ret = ::close(dst_fd);
    const int close_err = (close_ret != 0) ? errno : 0;
    ::close(src_fd);

    if (!copy_ok)
    {
        ::unlink(dst_enc.constData());
        error.assign(copy_err, std::generic_category());
        return true;
    }
    if (close_ret != 0)
    {
        ::unlink(dst_enc.constData());
        error.assign(close_err, std::generic_category());
        return true;
    }
    return true;
}
#else
bool copyRegularFileNative(const QString& source, const QString& target,
                           bool overwrite, std::error_code& error)
{
    (void)source;
    (void)target;
    (void)overwrite;
    (void)error;
    return false;
}
#endif

void testAndCopy(fs::copy_options options, std::error_code& error,
                 const QString& source, const QString& target,
                 bool ensured = false, bool regular = false)
{
    if (!ensured && !ensureFilePathExists(target))
    {
        // mkpath failed which means the destination directory doesn't
        // exist.
        error = std::make_error_code(std::errc::no_such_file_or_directory);
    }
    else
    {
        const bool overwrite =
            (options & fs::copy_options::overwrite_existing) !=
            fs::copy_options::none;
        if (regular && copyRegularFileNative(source, target, overwrite, error))
        {
            if (error)
            {
                qCWarning(lcFS) << "Failed to copy files:"
                           << QString::fromStdString(error.message());
                qCDebug(lcFS) << "Source file:" << source;
                qCDebug(lcFS) << "Destination file:" << target;
            }
            return;
        }

        const fs::path src_path = toStdString(source);
        const fs::path dst_path = toStdString(target);
        if (overwrite)
        {
            std::error_code status_ec;
            const auto dst_status = fs::symlink_status(dst_path, status_ec);
            if (!status_ec && fs::exists(dst_status) &&
                !fs::is_directory(dst_status))
            {
                std::error_code src_status_ec;
                const auto src_status =
                    fs::symlink_status(src_path, src_status_ec);
                if (!src_status_ec && !fs::is_symlink(src_status) &&
                    !fs::is_symlink(dst_status))
                {
                    std::error_code eq_ec;
                    if (fs::equivalent(src_path, dst_path, eq_ec) && !eq_ec)
                    {
                        return;
                    }
                }
#if defined Q_OS_WIN32
                DWORD win_error = ERROR_SUCCESS;
                if (!deleteNativePath(dst_path.native(), &win_error))
                {
                    if (win_error != ERROR_SUCCESS)
                    {
                        error.assign(static_cast<int>(win_error),
                                     std::system_category());
                    }
                    else
                    {
                        error =
                            std::make_error_code(std::errc::permission_denied);
                    }
                }
#else
                fs::remove(dst_path, error);
#endif
            }
        }
        if (!error)
        {
            fs::copy(src_path, dst_path, options, error);
        }
    }

    if (error)
    {
        qCWarning(lcFS) << "Failed to copy files:"
                   << QString::fromStdString(error.message());
        qCDebug(lcFS) << "Source file:" << source;
        qCDebug(lcFS) << "Destination file:" << target;
    }
}

struct FileCopyJob
{
    QString source;
    QString target;
    int64_t bytes = 0;
    bool ensured = false;
};

struct CopyJobsShared
{
    const std::vector<FileCopyJob>& m_jobs;
    fs::copy_options options = fs::copy_options::none;
    TransferProgress* progress = nullptr;
    std::atomic<size_t> next{0};
    std::atomic<bool> ok{true};
};

void copyFilesWorker(CopyJobsShared* shared)
{
    const auto& jobs = shared->m_jobs;
    bool local_ok = true;
    while (true)
    {
        const size_t idx = shared->next.fetch_add(1, std::memory_order_relaxed);
        if (idx >= jobs.size())
        {
            break;
        }
        const FileCopyJob& job = jobs[idx];
        std::error_code err{};
        testAndCopy(shared->options, err, job.source, job.target, job.ensured,
                    true);
        if (err)
        {
            local_ok = false;
        }
        if (shared->progress)
        {
            shared->progress->addProgress(1, job.bytes);
        }
    }
    if (!local_ok)
    {
        shared->ok.store(false, std::memory_order_relaxed);
    }
}

bool executeCopyJobs(const std::vector<FileCopyJob>& jobs,
                     fs::copy_options options, TransferProgress* progress)
{
    if (jobs.empty())
    {
        return true;
    }
    if (progress)
    {
        int64_t total_bytes = 0;
        for (const FileCopyJob& job : jobs)
        {
            total_bytes += job.bytes;
        }
        progress->total_items.store(static_cast<int64_t>(jobs.size()),
                                    std::memory_order_relaxed);
        progress->total_bytes.store(total_bytes, std::memory_order_relaxed);
    }
    const unsigned int workers =
        chooseWorkerCount(jobs.size(), 16, k_max_copy_workers);
    if (workers <= 1)
    {
        bool ok = true;
        for (const FileCopyJob& job : jobs)
        {
            std::error_code err{};
            testAndCopy(options, err, job.source, job.target, job.ensured,
                        true);
            if (err)
            {
                ok = false;
            }
            if (progress)
            {
                progress->addProgress(1, job.bytes);
            }
        }
        return ok;
    }

    CopyJobsShared shared{jobs, options, progress};
    std::vector<std::thread> threads;
    threads.reserve(workers - 1);
    for (unsigned int i = 1; i < workers; ++i)
    {
        threads.emplace_back(&copyFilesWorker, &shared);
    }
    copyFilesWorker(&shared);
    for (std::thread& thread : threads)
    {
        thread.join();
    }
    return shared.ok.load(std::memory_order_relaxed);
}

bool copyDirectoryTree(const QString& src, const QString& dst,
                       const QString& prefix, const QString& dstkey,
                       const PathMatcher& blacklist, bool follow,
                       fs::copy_options options, QSet<QString>& ancestors,
                       std::vector<FileCopyJob>& jobs, int depth)
{
    constexpr int k_max_copy_depth = 128;
    if (depth > k_max_copy_depth)
    {
        qCWarning(lcFS) << "Max directory depth exceeded while copying:" << src;
        return false;
    }

    const QString src_key = canonicalKey(src);
    if (!src_key.isEmpty())
    {
        if (ancestors.contains(src_key))
        {
            qCWarning(lcFS) << "Skipping symlink cycle while copying:" << src;
            return true;
        }
        if (!dstkey.isEmpty() && src_key == dstkey)
        {
            qCWarning(lcFS) << "Skipping destination directory while copying:"
                       << src;
            return true;
        }
    }

    bool ok = true;
    const bool dir_ensured = ensureFolderPathExists(dst);
    if (!dir_ensured)
    {
        qCWarning(lcFS) << "Failed to create directory:" << dst;
        ok = false;
    }

    if (!src_key.isEmpty())
    {
        ancestors.insert(src_key);
    }

    const auto entries = QDir(src).entryInfoList(
        QDir::Files | QDir::Dirs | QDir::NoDotAndDotDot | QDir::Hidden);
    for (const auto& entry : entries)
    {
        const QString name = entry.fileName();
        const QString entry_path = entry.filePath();
        const QString relative = prefix.isEmpty() ? name : prefix + u'/' + name;
        const QString target = pathCombine(dst, name);

        if (blacklist.matches(relative))
        {
            qCDebug(lcFS) << "Attempted to copy blacklisted file:";
            qCDebug(lcFS) << "Source file:" << entry_path;
            qCDebug(lcFS) << "Destination file:" << target;
            continue;
        }

        const bool is_link = entry.isSymLink() || entry.isJunction();
        if (is_link && follow)
        {
#if defined Q_OS_WIN32
            const bool target_exists =
                !resolveExistingWindowsPath(entry_path).isEmpty();
#else
            const bool target_exists = entry.exists();
#endif
            if (!target_exists)
            {
                qCWarning(lcFS) << "Skipping dangling link while copying:"
                           << entry_path;
                continue;
            }
        }

        if (entry.isDir() && (!is_link || follow))
        {
            if (!copyDirectoryTree(entry_path, target, relative, dstkey,
                                   blacklist, follow, options, ancestors, jobs,
                                   depth + 1))
            {
                ok = false;
            }
            continue;
        }

        if (is_link && !follow)
        {
            std::error_code err{};
            testAndCopy(options, err, entry_path, target, dir_ensured, false);
            if (err)
            {
                ok = false;
            }
            continue;
        }

        jobs.push_back({entry_path, target, entry.size() > 0 ? entry.size() : 0,
                        dir_ensured});
    }

    if (!src_key.isEmpty())
    {
        ancestors.remove(src_key);
    }
    return ok;
}

QString toQString(const fs::path& path)
{
    return QString::fromStdU16String(path.u16string());
}
}  // namespace

bool copy::run(const QString& offset) noexcept
{
    using copy_opts = fs::copy_options;

// NOTE always deep copy on windows. the alternatives are too messy.
#if defined Q_OS_WIN32
    m_followSymlinks = true;
#endif

    const QString src = pathCombine(m_src.absolutePath(), offset);
    const QString dst = pathCombine(m_dst.absolutePath(), offset);

    bool ok = true;

    fs::copy_options opt = copy_opts::none;

    // The default behavior is to follow symlinks
    if (!m_followSymlinks)
    {
        opt |= copy_opts::copy_symlinks;
    }
    if (m_overwrite)
    {
        opt |= copy_opts::overwrite_existing;
    }

    // We can't use copy_opts::recursive because we need to take into account
    // the blacklisted paths and detect symlink cycles.
    const QFileInfo root_info(src);
    const bool root_is_link = root_info.isSymLink() || root_info.isJunction();
    if (root_is_link && m_followSymlinks)
    {
#if defined Q_OS_WIN32
        const bool target_exists = !resolveExistingWindowsPath(src).isEmpty();
#else
        const bool target_exists = root_info.exists();
#endif
        if (!target_exists)
        {
            qCWarning(lcFS) << "Source link target does not exist:" << src;
            return false;
        }
    }
    if (root_info.isDir() && (!root_is_link || m_followSymlinks))
    {
        QSet<QString> ancestors;
        std::vector<FileCopyJob> jobs;
        const QString dst_key = canonicalKey(dst);
        ok = copyDirectoryTree(src, dst, QString(), dst_key, m_blacklist,
                               m_followSymlinks, opt, ancestors, jobs, 0);
        if (!executeCopyJobs(jobs, opt, m_progress.get()))
        {
            ok = false;
        }
    }
    else
    {  // src could be a file or a directory symlink (when not following).
        const QString match_name =
            offset.isEmpty() ? QFileInfo(src).fileName() : offset;
        if (m_blacklist.matches(match_name))
        {
            qCDebug(lcFS) << "Attempted to copy blacklisted file:";
            qCDebug(lcFS) << "Source file:" << src;
            qCDebug(lcFS) << "Destination file:" << dst;
        }
        else
        {
            std::error_code err{};
            testAndCopy(opt, err, src, dst, false,
                        !root_is_link || m_followSymlinks);
            if (err)
            {
                ok = false;
            }
        }
    }

    return ok;
}

#if defined Q_OS_WIN32
namespace
{
bool isNameSurrogateReparsePoint(const std::wstring& path)
{
    HANDLE handle = CreateFileW(
        path.c_str(), FILE_READ_ATTRIBUTES,
        FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr,
        OPEN_EXISTING,
        FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
    if (handle == INVALID_HANDLE_VALUE)
    {
        return true;
    }

    FILE_ATTRIBUTE_TAG_INFO info{};
    const BOOL ok = GetFileInformationByHandleEx(handle, FileAttributeTagInfo,
                                                 &info, sizeof(info));
    CloseHandle(handle);
    if (!ok)
    {
        return true;
    }

    return (info.FileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) != 0 &&
           IsReparseTagNameSurrogate(info.ReparseTag);
}

bool removeNativeEntry(const std::wstring& path, DWORD attrs, bool surrogate,
                       DWORD* error)
{
    const bool is_dir = (attrs & FILE_ATTRIBUTE_DIRECTORY) != 0;
    const int max_attempts = (is_dir && !surrogate) ? 8 : 1;

    DWORD last_error = ERROR_SUCCESS;
    for (int attempt = 0; attempt < max_attempts; ++attempt)
    {
        if (attempt > 0)
        {
            Sleep(10);
        }

#ifdef FILE_DISPOSITION_FLAG_IGNORE_READONLY_ATTRIBUTE
        // Prefer POSIX-semantics delete + ignore-readonly (Windows 10 1809+):
        // unlinks immediately even while AV/indexers hold shared read handles
        // and never follows reparse points.
        HANDLE handle = CreateFileW(
            path.c_str(), DELETE,
            FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr,
            OPEN_EXISTING,
            FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
        if (handle != INVALID_HANDLE_VALUE)
        {
            FILE_DISPOSITION_INFO_EX info_ex{
                FILE_DISPOSITION_FLAG_DELETE |
                FILE_DISPOSITION_FLAG_POSIX_SEMANTICS |
                FILE_DISPOSITION_FLAG_IGNORE_READONLY_ATTRIBUTE};
            const BOOL ok = SetFileInformationByHandle(
                handle, FileDispositionInfoEx, &info_ex, sizeof(info_ex));
            last_error = ok ? ERROR_SUCCESS : GetLastError();
            CloseHandle(handle);
            if (ok || last_error == ERROR_FILE_NOT_FOUND ||
                last_error == ERROR_PATH_NOT_FOUND)
            {
                return true;
            }
            if (last_error != ERROR_INVALID_PARAMETER &&
                last_error != ERROR_INVALID_FUNCTION &&
                last_error != ERROR_NOT_SUPPORTED)
            {
                if (is_dir && !surrogate &&
                    (last_error == ERROR_DIR_NOT_EMPTY ||
                     last_error == ERROR_ACCESS_DENIED))
                {
                    continue;
                }
                break;
            }
        }
        else
        {
            last_error = GetLastError();
            if (last_error == ERROR_FILE_NOT_FOUND ||
                last_error == ERROR_PATH_NOT_FOUND)
            {
                return true;
            }
        }
#endif

        if ((attrs & FILE_ATTRIBUTE_READONLY) != 0 && !surrogate)
        {
            SetFileAttributesW(path.c_str(), attrs & ~FILE_ATTRIBUTE_READONLY);
        }

        const BOOL removed =
            is_dir ? RemoveDirectoryW(path.c_str()) : DeleteFileW(path.c_str());
        if (removed)
        {
            return true;
        }
        last_error = GetLastError();
        if (last_error == ERROR_FILE_NOT_FOUND ||
            last_error == ERROR_PATH_NOT_FOUND)
        {
            return true;
        }
        if (!(is_dir && !surrogate &&
              (last_error == ERROR_DIR_NOT_EMPTY ||
               last_error == ERROR_ACCESS_DENIED)))
        {
            break;
        }
    }

    qCWarning(lcFS) << "Failed to remove" << QString::fromStdWString(path)
               << "- error" << last_error;
    if (error && *error == ERROR_SUCCESS)
    {
        *error = last_error;
    }
    return false;
}

bool deleteNativePathNoFollow(const std::wstring& path, DWORD attrs,
                              bool surrogate, DWORD* error)
{
    bool ok = true;
    if ((attrs & FILE_ATTRIBUTE_DIRECTORY) != 0 && !surrogate)
    {
        std::wstring pattern = path;
        if (!pattern.empty() && pattern.back() != L'\\')
        {
            pattern.push_back(L'\\');
        }
        pattern.push_back(L'*');

        WIN32_FIND_DATAW data{};
        HANDLE find = FindFirstFileExW(pattern.c_str(), FindExInfoBasic, &data,
                                       FindExSearchNameMatch, nullptr,
                                       FIND_FIRST_EX_LARGE_FETCH);
        if (find == INVALID_HANDLE_VALUE)
        {
            const DWORD find_error = GetLastError();
            if (find_error != ERROR_FILE_NOT_FOUND &&
                find_error != ERROR_PATH_NOT_FOUND &&
                find_error != ERROR_NO_MORE_FILES)
            {
                qCWarning(lcFS) << "Failed to enumerate"
                           << QString::fromStdWString(path) << "- error"
                           << find_error;
                if (error && *error == ERROR_SUCCESS)
                {
                    *error = find_error;
                }
                ok = false;
            }
        }
        else
        {
            do
            {
                if (wcscmp(data.cFileName, L".") == 0 ||
                    wcscmp(data.cFileName, L"..") == 0)
                {
                    continue;
                }

                std::wstring child = path;
                if (!child.empty() && child.back() != L'\\')
                {
                    child.push_back(L'\\');
                }
                child.append(data.cFileName);

                bool child_surrogate = false;
                if ((data.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) != 0)
                {
                    child_surrogate =
                        data.dwReserved0 != 0
                            ? IsReparseTagNameSurrogate(data.dwReserved0)
                            : isNameSurrogateReparsePoint(child);
                }

                if (!deleteNativePathNoFollow(child, data.dwFileAttributes,
                                              child_surrogate, error))
                {
                    ok = false;
                }
            } while (FindNextFileW(find, &data));

            const DWORD next_error = GetLastError();
            FindClose(find);
            if (next_error != ERROR_NO_MORE_FILES)
            {
                qCWarning(lcFS) << "Failed to enumerate"
                           << QString::fromStdWString(path) << "- error"
                           << next_error;
                if (error && *error == ERROR_SUCCESS)
                {
                    *error = next_error;
                }
                ok = false;
            }
        }
    }

    if (!removeNativeEntry(path, attrs, surrogate, error))
    {
        ok = false;
    }
    return ok;
}

bool deleteNativePath(const std::wstring& path, DWORD* error)
{
    if (error)
    {
        *error = ERROR_SUCCESS;
    }
    if (path.empty())
    {
        return true;
    }

    const DWORD attrs = GetFileAttributesW(path.c_str());
    if (attrs == INVALID_FILE_ATTRIBUTES)
    {
        const DWORD attr_error = GetLastError();
        if (attr_error == ERROR_FILE_NOT_FOUND ||
            attr_error == ERROR_PATH_NOT_FOUND)
        {
            return true;
        }
        qCWarning(lcFS) << "Failed to remove" << QString::fromStdWString(path)
                   << "- error" << attr_error;
        if (error)
        {
            *error = attr_error;
        }
        return false;
    }

    const bool surrogate = (attrs & FILE_ATTRIBUTE_REPARSE_POINT) != 0 &&
                           isNameSurrogateReparsePoint(path);
    return deleteNativePathNoFollow(path, attrs, surrogate, error);
}

bool deletePathNoFollow(const QString& path)
{
    return deleteNativePath(toStdString(path));
}

QString normalizeFinalWinPath(std::wstring_view raw, bool ntname)
{
    QString out = QString::fromWCharArray(raw.data(),
                                          static_cast<qsizetype>(raw.size()));
    if (ntname)
    {
        out.prepend("//?/GLOBALROOT"_L1);
    }
    else if (out.startsWith("\\\\?\\UNC\\"_L1, Qt::CaseInsensitive))
    {
        out = u"//"_s + QStringView(out).sliced(8);
    }
    else if (out.size() >= 6 && out.startsWith("\\\\?\\"_L1) && out[5] == u':')
    {
        out = out.sliced(4);
    }
    out = QDir::cleanPath(QDir::fromNativeSeparators(out));
    if (out.size() >= 2 && out[1] == u':')
    {
        out[0] = out[0].toUpper();
    }
    return out;
}

QString resolveExistingWindowsPathNative(const std::wstring& native)
{
    if (native.empty())
    {
        return {};
    }
    // Open without FILE_FLAG_OPEN_REPARSE_POINT and with desiredAccess = 0 so
    // the kernel resolves symlinks, NTFS junctions, mount points, SUBST drives,
    // and 8.3 names even when the file is locked exclusively.
    HANDLE handle = CreateFileW(
        native.c_str(), 0,
        FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr,
        OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS, nullptr);
    if (handle == INVALID_HANDLE_VALUE)
    {
        return {};
    }

    DWORD name_kind = VOLUME_NAME_DOS;
    std::wstring buf(MAX_PATH, L'\0');
    DWORD len = 0;
    while (true)
    {
        const DWORD cap = static_cast<DWORD>(buf.size());
        len = GetFinalPathNameByHandleW(handle, buf.data(), cap,
                                        FILE_NAME_NORMALIZED | name_kind);
        if (len == 0)
        {
            if (GetLastError() == ERROR_PATH_NOT_FOUND &&
                name_kind == VOLUME_NAME_DOS)
            {
                // Volume has no DOS drive letter (e.g. RAM disk, virtual
                // mount, or volume-GUID mount); fall back to NT namespace.
                name_kind = VOLUME_NAME_NT;
                continue;
            }
            CloseHandle(handle);
            return {};
        }
        if (len < cap)
        {
            break;
        }
        buf.resize(len + 1);
    }
    CloseHandle(handle);
    buf.resize(len);
    return normalizeFinalWinPath(buf, name_kind == VOLUME_NAME_NT);
}

QString resolveExistingWindowsPath(const QString& path)
{
    return resolveExistingWindowsPathNative(toStdString(path));
}

qint64 directorySizeNative(const std::wstring& path,
                           const std::atomic_bool* cancelled, int depth)
{
    constexpr int k_max_size_depth = 128;
    if (path.empty() || depth > k_max_size_depth)
    {
        return 0;
    }
    if (cancelled && cancelled->load(std::memory_order_relaxed))
    {
        return 0;
    }

    std::wstring pattern = path;
    if (pattern.back() != L'\\')
    {
        pattern.push_back(L'\\');
    }
    pattern.push_back(L'*');

    WIN32_FIND_DATAW data{};
    HANDLE find = FindFirstFileExW(pattern.c_str(), FindExInfoBasic, &data,
                                   FindExSearchNameMatch, nullptr,
                                   FIND_FIRST_EX_LARGE_FETCH);
    if (find == INVALID_HANDLE_VALUE)
    {
        return 0;
    }

    qint64 total = 0;
    do
    {
        if (cancelled && cancelled->load(std::memory_order_relaxed))
        {
            FindClose(find);
            return 0;
        }
        if (wcscmp(data.cFileName, L".") == 0 ||
            wcscmp(data.cFileName, L"..") == 0)
        {
            continue;
        }

        if ((data.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) != 0)
        {
            bool surrogate = false;
            if (data.dwReserved0 != 0)
            {
                surrogate = IsReparseTagNameSurrogate(data.dwReserved0);
            }
            else
            {
                std::wstring child = path;
                if (child.back() != L'\\')
                {
                    child.push_back(L'\\');
                }
                child.append(data.cFileName);
                surrogate = isNameSurrogateReparsePoint(child);
            }
            if (surrogate)
            {
                continue;
            }
        }

        if ((data.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0)
        {
            std::wstring child = path;
            if (child.back() != L'\\')
            {
                child.push_back(L'\\');
            }
            child.append(data.cFileName);
            total += directorySizeNative(child, cancelled, depth + 1);
            if (cancelled && cancelled->load(std::memory_order_relaxed))
            {
                FindClose(find);
                return 0;
            }
        }
        else
        {
            const uint64_t size =
                (static_cast<uint64_t>(data.nFileSizeHigh) << 32) |
                static_cast<uint64_t>(data.nFileSizeLow);
            total += static_cast<qint64>(size);
        }
    } while (FindNextFileW(find, &data));

    FindClose(find);
    return total;
}
}  // namespace
#else
namespace
{
constexpr int k_max_posix_walk_depth = 128;
constexpr unsigned int k_max_posix_workers = 4;

unsigned int choosePosixWorkerCount(size_t tasks)
{
    return chooseWorkerCount(tasks, 4, k_max_posix_workers);
}

std::string joinPosixChild(std::string_view parent, std::string_view name)
{
    std::string out;
    const bool need_slash = !parent.empty() && parent.back() != '/';
    out.reserve(parent.size() + (need_slash ? 1 : 0) + name.size());
    out.append(parent);
    if (need_slash)
    {
        out.push_back('/');
    }
    out.append(name);
    return out;
}

bool queryEntryStatPosix(int dirfd, const char* name, bool needtype,
                         bool* isdir, bool* isreg, qint64* size)
{
#if defined(POLYMC_HAVE_STATX) && defined(STATX_SIZE)
    static std::atomic<bool> statx_available{true};
    if (statx_available.load(std::memory_order_relaxed))
    {
        struct statx stx{};
        const unsigned int mask =
            needtype ? (STATX_TYPE | STATX_SIZE) : STATX_SIZE;
        if (::statx(dirfd, name, AT_SYMLINK_NOFOLLOW | AT_STATX_DONT_SYNC, mask,
                    &stx) == 0)
        {
            if (isdir)
            {
                *isdir = S_ISDIR(stx.stx_mode);
            }
            if (isreg)
            {
                *isreg = S_ISREG(stx.stx_mode);
            }
            if (size)
            {
                *size = static_cast<qint64>(stx.stx_size);
            }
            return true;
        }
        if (errno == ENOSYS || errno == EPERM)
        {
            statx_available.store(false, std::memory_order_relaxed);
        }
        else
        {
            return false;
        }
    }
#else
    (void)needtype;
#endif
    struct stat st{};
    if (::fstatat(dirfd, name, &st, AT_SYMLINK_NOFOLLOW) != 0)
    {
        return false;
    }
    if (isdir)
    {
        *isdir = S_ISDIR(st.st_mode);
    }
    if (isreg)
    {
        *isreg = S_ISREG(st.st_mode);
    }
    if (size)
    {
        *size = static_cast<qint64>(st.st_size);
    }
    return true;
}

struct PosixDirWork
{
    std::string path;
    int depth = 0;
};

bool scanDirectorySizeSingle(const std::string& path, int depth,
                             bool followroot, const std::atomic_bool* cancelled,
                             std::vector<PosixDirWork>& subdirs, qint64& total)
{
    if (cancelled && cancelled->load(std::memory_order_relaxed))
    {
        return false;
    }

    int flags = O_RDONLY | O_DIRECTORY | O_CLOEXEC;
    if (!followroot)
    {
        flags |= O_NOFOLLOW;
    }
    const int dirfd = ::open(path.c_str(), flags);
    if (dirfd < 0)
    {
        return true;
    }

#if defined(POLYMC_HAVE_GETDENTS64)
    constexpr size_t k_dent_buf_size = 32768;
    std::vector<char> buf(k_dent_buf_size);
    while (true)
    {
        if (cancelled && cancelled->load(std::memory_order_relaxed))
        {
            ::close(dirfd);
            return false;
        }
        const ssize_t nread = ::getdents64(dirfd, buf.data(), buf.size());
        if (nread <= 0)
        {
            break;
        }
        size_t pos = 0;
        const size_t limit = static_cast<size_t>(nread);
        while (pos + 19 <= limit)
        {
            uint16_t reclen = 0;
            memcpy(&reclen, buf.data() + pos + 16, sizeof(reclen));
            if (reclen < 20 || pos + reclen > limit)
            {
                break;
            }
            const uint8_t dtype = static_cast<uint8_t>(buf[pos + 18]);
            const char* name = buf.data() + pos + 19;
            pos += reclen;

            if (name[0] == '.' &&
                (name[1] == '\0' || (name[1] == '.' && name[2] == '\0')))
            {
                continue;
            }
            if (dtype == DT_LNK)
            {
                continue;
            }
            if (dtype == DT_DIR)
            {
                if (depth < k_max_posix_walk_depth)
                {
                    subdirs.push_back({joinPosixChild(path, name), depth + 1});
                }
                continue;
            }
            if (dtype == DT_REG)
            {
                qint64 entry_size = 0;
                if (queryEntryStatPosix(dirfd, name, false, nullptr, nullptr,
                                        &entry_size))
                {
                    total += entry_size;
                }
                continue;
            }
            if (dtype == DT_UNKNOWN)
            {
                bool is_dir = false;
                bool is_reg = false;
                qint64 entry_size = 0;
                if (queryEntryStatPosix(dirfd, name, true, &is_dir, &is_reg,
                                        &entry_size))
                {
                    if (is_dir)
                    {
                        if (depth < k_max_posix_walk_depth)
                        {
                            subdirs.push_back(
                                {joinPosixChild(path, name), depth + 1});
                        }
                    }
                    else if (is_reg)
                    {
                        total += entry_size;
                    }
                }
            }
        }
    }
    ::close(dirfd);
#else
    DIR* dir = ::fdopendir(dirfd);
    if (!dir)
    {
        ::close(dirfd);
        return true;
    }
    struct dirent* ent = nullptr;
    while ((ent = ::readdir(dir)) != nullptr)
    {
        if (cancelled && cancelled->load(std::memory_order_relaxed))
        {
            ::closedir(dir);
            return false;
        }
        const char* name = ent->d_name;
        if (name[0] == '.' &&
            (name[1] == '\0' || (name[1] == '.' && name[2] == '\0')))
        {
            continue;
        }
        if (ent->d_type == DT_LNK)
        {
            continue;
        }
        if (ent->d_type == DT_DIR)
        {
            if (depth < k_max_posix_walk_depth)
            {
                subdirs.push_back({joinPosixChild(path, name), depth + 1});
            }
            continue;
        }
        if (ent->d_type == DT_REG)
        {
            qint64 entry_size = 0;
            if (queryEntryStatPosix(dirfd, name, false, nullptr, nullptr,
                                    &entry_size))
            {
                total += entry_size;
            }
            continue;
        }
        if (ent->d_type == DT_UNKNOWN)
        {
            bool is_dir = false;
            bool is_reg = false;
            qint64 entry_size = 0;
            if (queryEntryStatPosix(dirfd, name, true, &is_dir, &is_reg,
                                    &entry_size))
            {
                if (is_dir)
                {
                    if (depth < k_max_posix_walk_depth)
                    {
                        subdirs.push_back(
                            {joinPosixChild(path, name), depth + 1});
                    }
                }
                else if (is_reg)
                {
                    total += entry_size;
                }
            }
        }
    }
    ::closedir(dir);
#endif
    return true;
}

qint64 directorySizeSubtreePosix(const PosixDirWork& root,
                                 const std::atomic_bool* cancelled)
{
    std::vector<PosixDirWork> stack;
    stack.push_back(root);
    qint64 total = 0;
    while (!stack.empty())
    {
        PosixDirWork cur = std::move(stack.back());
        stack.pop_back();
        if (!scanDirectorySizeSingle(cur.path, cur.depth, false, cancelled,
                                     stack, total))
        {
            return 0;
        }
    }
    return total;
}

struct DirectorySizeShared
{
    const std::vector<PosixDirWork>& m_roots;
    const std::atomic_bool* cancelled = nullptr;
    std::atomic<size_t> next{0};
    std::atomic<qint64> total{0};
};

void directorySizeWorker(DirectorySizeShared* shared)
{
    const auto& roots = shared->m_roots;
    qint64 local_total = 0;
    while (true)
    {
        if (shared->cancelled &&
            shared->cancelled->load(std::memory_order_relaxed))
        {
            return;
        }
        const size_t idx = shared->next.fetch_add(1, std::memory_order_relaxed);
        if (idx >= roots.size())
        {
            break;
        }
        local_total +=
            directorySizeSubtreePosix(roots[idx], shared->cancelled);
    }
    shared->total.fetch_add(local_total, std::memory_order_relaxed);
}

qint64 directorySizePosix(const QString& path,
                          const std::atomic_bool* cancelled)
{
    if (path.isEmpty())
    {
        return 0;
    }
    if (cancelled && cancelled->load(std::memory_order_relaxed))
    {
        return 0;
    }

    const QByteArray encoded = QFile::encodeName(path);
    if (encoded.isEmpty())
    {
        return 0;
    }

    qint64 total = 0;
    std::vector<PosixDirWork> frontier;
    if (!scanDirectorySizeSingle(
            std::string(encoded.constData(),
                        static_cast<size_t>(encoded.size())),
            0, true, cancelled, frontier, total))
    {
        return 0;
    }

    // Unwrap single-child wrapper directories (e.g. assets/ -> objects/ ->
    // 00..ff) up to 2 levels so parallel scanning fans out cleanly.
    for (int unwrap = 0; unwrap < 2 && frontier.size() == 1; ++unwrap)
    {
        PosixDirWork only = std::move(frontier.back());
        frontier.clear();
        if (!scanDirectorySizeSingle(only.path, only.depth, false, cancelled,
                                     frontier, total))
        {
            return 0;
        }
    }

    if (frontier.empty())
    {
        return total;
    }

    const unsigned int workers = choosePosixWorkerCount(frontier.size());
    if (workers <= 1)
    {
        for (const PosixDirWork& item : frontier)
        {
            total += directorySizeSubtreePosix(item, cancelled);
            if (cancelled && cancelled->load(std::memory_order_relaxed))
            {
                return 0;
            }
        }
        return total;
    }

    DirectorySizeShared shared{frontier, cancelled};
    std::vector<std::thread> threads;
    threads.reserve(workers - 1);
    for (unsigned int i = 1; i < workers; ++i)
    {
        threads.emplace_back(&directorySizeWorker, &shared);
    }
    directorySizeWorker(&shared);
    for (std::thread& thread : threads)
    {
        thread.join();
    }
    if (cancelled && cancelled->load(std::memory_order_relaxed))
    {
        return 0;
    }
    return total + shared.total.load(std::memory_order_relaxed);
}

bool unlinkEntryPosix(int dirfd, const char* name, int* outerr)
{
    if (::unlinkat(dirfd, name, 0) == 0)
    {
        return true;
    }
    int err = errno;
    if (err == ENOENT)
    {
        return true;
    }
    if (err == EACCES || err == EPERM)
    {
        if (::fchmod(dirfd, 0700) == 0 && ::unlinkat(dirfd, name, 0) == 0)
        {
            return true;
        }
        err = errno;
        if (err == ENOENT)
        {
            return true;
        }
    }
    if (outerr && *outerr == 0)
    {
        *outerr = err;
    }
    return false;
}

int openDirNoFollowForDelete(const std::string& path, int* outerr)
{
    int dirfd =
        ::open(path.c_str(), O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC);
    if (dirfd < 0)
    {
        int err = errno;
        if (err == ENOENT)
        {
            return -1;
        }
        if (err == EACCES)
        {
            struct stat st{};
            if (::lstat(path.c_str(), &st) == 0 && S_ISDIR(st.st_mode) &&
                ::chmod(path.c_str(), 0700) == 0)
            {
                dirfd = ::open(path.c_str(),
                               O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC);
                if (dirfd >= 0)
                {
                    return dirfd;
                }
                err = errno;
            }
        }
        if (outerr && *outerr == 0 && err != ENOENT)
        {
            *outerr = err;
        }
        return -1;
    }

    struct stat st{};
    if (::fstat(dirfd, &st) == 0 && (st.st_mode & S_IWUSR) == 0)
    {
        ::fchmod(dirfd, (st.st_mode & 0777) | 0700);
    }
    return dirfd;
}

bool drainDirFilesAndCollectSubdirs(const std::string& path,
                                    std::vector<std::string>& subdirs,
                                    int* outerr)
{
    const int dirfd = openDirNoFollowForDelete(path, outerr);
    if (dirfd < 0)
    {
        return (*outerr == 0);
    }

    bool ok = true;
#if defined(POLYMC_HAVE_GETDENTS64)
    constexpr size_t k_dent_buf_size = 32768;
    std::vector<char> buf(k_dent_buf_size);
    while (true)
    {
        const ssize_t nread = ::getdents64(dirfd, buf.data(), buf.size());
        if (nread < 0)
        {
            const int err = errno;
            if (outerr && *outerr == 0)
            {
                *outerr = err;
            }
            ok = false;
            break;
        }
        if (nread == 0)
        {
            break;
        }
        size_t pos = 0;
        const size_t limit = static_cast<size_t>(nread);
        while (pos + 19 <= limit)
        {
            uint16_t reclen = 0;
            memcpy(&reclen, buf.data() + pos + 16, sizeof(reclen));
            if (reclen < 20 || pos + reclen > limit)
            {
                break;
            }
            const uint8_t dtype = static_cast<uint8_t>(buf[pos + 18]);
            const char* name = buf.data() + pos + 19;
            pos += reclen;

            if (name[0] == '.' &&
                (name[1] == '\0' || (name[1] == '.' && name[2] == '\0')))
            {
                continue;
            }
            bool is_dir = (dtype == DT_DIR);
            if (dtype == DT_UNKNOWN)
            {
                struct stat st{};
                if (::fstatat(dirfd, name, &st, AT_SYMLINK_NOFOLLOW) == 0)
                {
                    is_dir = S_ISDIR(st.st_mode);
                }
            }
            if (is_dir)
            {
                subdirs.push_back(joinPosixChild(path, name));
            }
            else if (!unlinkEntryPosix(dirfd, name, outerr))
            {
                ok = false;
            }
        }
    }
    ::close(dirfd);
#else
    DIR* dir = ::fdopendir(dirfd);
    if (!dir)
    {
        const int err = errno;
        ::close(dirfd);
        if (outerr && *outerr == 0)
        {
            *outerr = err;
        }
        return false;
    }
    struct dirent* ent = nullptr;
    while ((ent = ::readdir(dir)) != nullptr)
    {
        const char* name = ent->d_name;
        if (name[0] == '.' &&
            (name[1] == '\0' || (name[1] == '.' && name[2] == '\0')))
        {
            continue;
        }
        bool is_dir = (ent->d_type == DT_DIR);
        if (ent->d_type == DT_UNKNOWN)
        {
            struct stat st{};
            if (::fstatat(dirfd, name, &st, AT_SYMLINK_NOFOLLOW) == 0)
            {
                is_dir = S_ISDIR(st.st_mode);
            }
        }
        if (is_dir)
        {
            subdirs.push_back(joinPosixChild(path, name));
        }
        else if (!unlinkEntryPosix(dirfd, name, outerr))
        {
            ok = false;
        }
    }
    ::closedir(dir);
#endif
    return ok;
}

bool deleteSubtreePosix(const std::string& root, int* outerr)
{
    struct Frame
    {
        std::string path;
        bool expanded = false;
    };

    std::vector<Frame> stack;
    stack.push_back({root, false});
    bool ok = true;

    while (!stack.empty())
    {
        if (!stack.back().expanded)
        {
            stack.back().expanded = true;
            const std::string cur_path = stack.back().path;
            std::vector<std::string> children;
            if (!drainDirFilesAndCollectSubdirs(cur_path, children, outerr))
            {
                ok = false;
            }
            for (std::string& child : children)
            {
                stack.push_back({std::move(child), false});
            }
        }
        else
        {
            const std::string dir_path = std::move(stack.back().path);
            stack.pop_back();
            if (::rmdir(dir_path.c_str()) != 0)
            {
                int err = errno;
                if ((err == EACCES || err == EPERM) && !stack.empty())
                {
                    if (::chmod(stack.back().path.c_str(), 0700) == 0 &&
                        ::rmdir(dir_path.c_str()) == 0)
                    {
                        continue;
                    }
                    err = errno;
                }
                if (err != ENOENT)
                {
                    if (outerr && *outerr == 0)
                    {
                        *outerr = err;
                    }
                    ok = false;
                }
            }
        }
    }
    return ok;
}

struct DeletePathShared
{
    const std::vector<std::string>& m_subdirs;
    std::atomic<size_t> next{0};
    std::atomic<int> firsterr{0};
    std::atomic<bool> ok{true};
};

void deletePathWorker(DeletePathShared* shared)
{
    const auto& subdirs = shared->m_subdirs;
    int local_err = 0;
    bool local_ok = true;
    while (true)
    {
        const size_t idx = shared->next.fetch_add(1, std::memory_order_relaxed);
        if (idx >= subdirs.size())
        {
            break;
        }
        if (!deleteSubtreePosix(subdirs[idx], &local_err))
        {
            local_ok = false;
        }
    }
    if (!local_ok)
    {
        shared->ok.store(false, std::memory_order_relaxed);
        int expected = 0;
        shared->firsterr.compare_exchange_strong(expected, local_err,
                                                 std::memory_order_relaxed);
    }
}

bool deletePathPosix(const QString& path)
{
    if (path.isEmpty())
    {
        return true;
    }
    const QByteArray encoded = QFile::encodeName(path);
    if (encoded.isEmpty())
    {
        return true;
    }
    const std::string root(encoded.constData(),
                           static_cast<size_t>(encoded.size()));

    // Fast path: regular file or symlink (including symlink to a directory).
    if (::unlink(root.c_str()) == 0)
    {
        return true;
    }
    const int unlink_err = errno;
    if (unlink_err == ENOENT)
    {
        return true;
    }
    if (unlink_err != EISDIR && unlink_err != EPERM)
    {
        qCWarning(lcFS) << "Failed to remove files:"
                   << QString::fromStdString(
                          std::error_code(unlink_err, std::generic_category())
                              .message());
        return false;
    }

    int first_err = 0;
    std::vector<std::string> subdirs;
    bool ok = drainDirFilesAndCollectSubdirs(root, subdirs, &first_err);

    const unsigned int workers = choosePosixWorkerCount(subdirs.size());
    if (workers <= 1)
    {
        for (const std::string& child : subdirs)
        {
            if (!deleteSubtreePosix(child, &first_err))
            {
                ok = false;
            }
        }
    }
    else
    {
        DeletePathShared shared{subdirs};
        std::vector<std::thread> threads;
        threads.reserve(workers - 1);
        for (unsigned int i = 1; i < workers; ++i)
        {
            threads.emplace_back(&deletePathWorker, &shared);
        }
        deletePathWorker(&shared);
        for (std::thread& thread : threads)
        {
            thread.join();
        }
        if (!shared.ok.load(std::memory_order_relaxed))
        {
            ok = false;
            if (first_err == 0)
            {
                first_err = shared.firsterr.load(std::memory_order_relaxed);
            }
        }
    }

    if (::rmdir(root.c_str()) != 0)
    {
        const int rmdir_err = errno;
        if (rmdir_err != ENOENT)
        {
            ok = false;
            if (first_err == 0)
            {
                first_err = rmdir_err;
            }
        }
    }

    if (!ok)
    {
        qCWarning(lcFS) << "Failed to remove files:"
                   << QString::fromStdString(
                          std::error_code(first_err, std::generic_category())
                              .message());
    }
    return ok;
}
}  // namespace
#endif

bool replaceFile(const QString& from, const QString& to) noexcept
{
    if (from.isEmpty() || to.isEmpty())
    {
        return false;
    }
#if defined Q_OS_WIN32
    const std::wstring from_path = toStdString(from);
    const std::wstring to_path = toStdString(to);
    if (MoveFileExW(from_path.c_str(), to_path.c_str(),
                    MOVEFILE_REPLACE_EXISTING) != 0)
    {
        return true;
    }
    if (GetLastError() == ERROR_ACCESS_DENIED)
    {
        const DWORD attrs = GetFileAttributesW(to_path.c_str());
        if (attrs != INVALID_FILE_ATTRIBUTES &&
            (attrs & FILE_ATTRIBUTE_READONLY) != 0 &&
            (attrs & FILE_ATTRIBUTE_DIRECTORY) == 0 &&
            ((attrs & FILE_ATTRIBUTE_REPARSE_POINT) == 0 ||
             !isNameSurrogateReparsePoint(to_path)))
        {
            SetFileAttributesW(to_path.c_str(),
                               attrs & ~FILE_ATTRIBUTE_READONLY);
            if (MoveFileExW(from_path.c_str(), to_path.c_str(),
                            MOVEFILE_REPLACE_EXISTING) != 0)
            {
                return true;
            }
        }
    }
    return false;
#else
    return ::rename(QFile::encodeName(from).constData(),
                    QFile::encodeName(to).constData()) == 0;
#endif
}

bool move(const QString& from, const QString& to) noexcept
{
    if (from.isEmpty() || to.isEmpty() || isPathInside(from, to, true))
    {
        return false;
    }

    const fs::path from_path = toStdString(from);
    const fs::path to_path = toStdString(to);

    std::error_code status_ec;
    const auto from_status = fs::symlink_status(from_path, status_ec);
    if (status_ec || !fs::exists(from_status))
    {
        return false;
    }
    status_ec.clear();
    const auto to_status = fs::symlink_status(to_path, status_ec);
    if (to_status.type() != fs::file_type::not_found)
    {
        return false;
    }

    if (!ensureFilePathExists(to))
    {
        return false;
    }

    std::error_code rename_ec;
#if defined Q_OS_WIN32
    // Virus scanners on Windows briefly lock freshly written files, which makes
    // renaming their folder fail. Retry transient lock errors briefly, then
    // fall back to copy + delete.
    const std::wstring from_native = from_path.native();
    const std::wstring to_native = to_path.native();
    for (int attempt = 0; attempt < 10; ++attempt)
    {
        if (MoveFileW(from_native.c_str(), to_native.c_str()) != 0)
        {
            return true;
        }
        const DWORD last_error = GetLastError();
        rename_ec.assign(static_cast<int>(last_error), std::system_category());
        if (last_error != ERROR_ACCESS_DENIED &&
            last_error != ERROR_SHARING_VIOLATION &&
            last_error != ERROR_LOCK_VIOLATION)
        {
            break;
        }
        Sleep(200);
    }
#else
    fs::rename(from_path, to_path, rename_ec);
    if (!rename_ec)
    {
        return true;
    }
#endif

    qCWarning(lcFS) << "Could not rename" << from << "to" << to << "("
               << QString::fromStdString(rename_ec.message())
               << "), copying instead";
    if (!copy(from, to).followSymlinks(false).run())
    {
        deletePath(to);
        return false;
    }
    deletePath(from);
    return true;
}

qint64 directorySize(const QString& path,
                     const std::atomic_bool* cancelled) noexcept
{
#if defined Q_OS_WIN32
    return directorySizeNative(toStdString(path), cancelled, 0);
#else
    return directorySizePosix(path, cancelled);
#endif
}

bool deletePath(const QString& path) noexcept
{
#if defined Q_OS_WIN32
    return deletePathNoFollow(path);
#else
    return deletePathPosix(path);
#endif
}

bool trash(const QString& path, QString* trashed) noexcept
{
    return QFile::moveToTrash(path, trashed);
}

QString pathCombine(const QString& path1, const QString& path2) noexcept
{
    if (path1.isEmpty())
    {
        return path2;
    }
    if (path2.isEmpty())
    {
        return path1;
    }
    return QDir::cleanPath(path1 + u'/' + path2);
}

QString pathCombine(const QString& path1, const QString& path2,
                    const QString& path3) noexcept
{
    return pathCombine(pathCombine(path1, path2), path3);
}

QString pathCombine(const QString& path1, const QString& path2,
                    const QString& path3, const QString& path4) noexcept
{
    return pathCombine(pathCombine(path1, path2, path3), path4);
}

bool isSafeRelativePath(QStringView path) noexcept
{
    if (path.isEmpty() || path.contains(QChar(u'\0')) ||
        path.startsWith(u'/') || path.startsWith(u'\\'))
    {
        return false;
    }
    if (path.size() >= 2 && path[1] == u':')
    {
        return false;
    }
#ifdef Q_OS_WIN
    if (path.contains(u':'))
    {
        return false;
    }
#endif

    qsizetype pos = 0;
    const qsizetype len = path.size();
    while (pos <= len)
    {
        qsizetype end = pos;
        while (end < len && path[end] != u'/' && path[end] != u'\\')
        {
            ++end;
        }
        QStringView segment = path.sliced(pos, end - pos);
        while (segment.endsWith(u' '))
        {
            segment.chop(1);
        }
        if (segment.size() >= 2 && segment.count(u'.') == segment.size())
        {
            return false;
        }
        pos = end + 1;
    }
    return true;
}

namespace
{
bool isWindowsReservedDeviceName(QStringView base)
{
    while (base.endsWith(u' ') || base.endsWith(u'.'))
    {
        base.chop(1);
    }
    const qsizetype dot = base.indexOf(u'.');
    if (dot >= 0)
    {
        base = base.first(dot);
    }
    if (base.isEmpty() || base.size() > 4)
    {
        return false;
    }
    if (base.compare("CON"_L1, Qt::CaseInsensitive) == 0 ||
        base.compare("PRN"_L1, Qt::CaseInsensitive) == 0 ||
        base.compare("AUX"_L1, Qt::CaseInsensitive) == 0 ||
        base.compare("NUL"_L1, Qt::CaseInsensitive) == 0)
    {
        return true;
    }
    if (base.size() == 4 &&
        (base.startsWith("COM"_L1, Qt::CaseInsensitive) ||
         base.startsWith("LPT"_L1, Qt::CaseInsensitive)) &&
        base[3] >= u'1' && base[3] <= u'9')
    {
        return true;
    }
    return false;
}

std::vector<QStringView> splitRelativeSegments(QStringView relative)
{
    std::vector<QStringView> parts;
    qsizetype pos = 0;
    const qsizetype len = relative.size();
    while (pos < len)
    {
        qsizetype end = pos;
        while (end < len && relative[end] != u'/' && relative[end] != u'\\')
        {
            ++end;
        }
        const QStringView part = relative.sliced(pos, end - pos);
        if (!part.isEmpty() && part != "."_L1)
        {
            parts.push_back(part);
        }
        pos = end + 1;
    }
    return parts;
}

QString joinPathSegments(const std::vector<QStringView>& segments)
{
    qsizetype total =
        segments.empty() ? 0 : static_cast<qsizetype>(segments.size()) - 1;
    for (const QStringView segment : segments)
    {
        total += segment.size();
    }
    QString out;
    out.reserve(total);
    for (size_t i = 0; i < segments.size(); ++i)
    {
        if (i > 0)
        {
            out.append(u'/');
        }
        out.append(segments[i]);
    }
    return out;
}

QString canonicalizeExistingPrefix(const QString& path, int depth)
{
    constexpr int k_max_symlink_depth = 16;
    if (path.isEmpty() || depth > k_max_symlink_depth)
    {
        return {};
    }

#if defined Q_OS_WIN32
    const QFileInfo raw_info(path);
    const QString abs_clean = QDir::cleanPath(raw_info.absoluteFilePath());
    QStringList tail;
    QString cursor = abs_clean;
    while (true)
    {
        const std::wstring native = toStdString(cursor);
        const DWORD attrs = GetFileAttributesW(native.c_str());
        if (attrs != INVALID_FILE_ATTRIBUTES ||
            GetLastError() == ERROR_SHARING_VIOLATION)
        {
            QString resolved = resolveExistingWindowsPathNative(native);
            if (resolved.isEmpty() && attrs != INVALID_FILE_ATTRIBUTES &&
                (attrs & FILE_ATTRIBUTE_REPARSE_POINT) != 0 &&
                isNameSurrogateReparsePoint(native))
            {
                const QFileInfo link_info(cursor);
                const QString target = link_info.isJunction()
                                           ? link_info.junctionTarget()
                                           : link_info.symLinkTarget();
                if (target.isEmpty())
                {
                    return {};
                }
                resolved = canonicalizeExistingPrefix(target, depth + 1);
                if (resolved.isEmpty())
                {
                    return {};
                }
            }
            if (resolved.isEmpty())
            {
                const QFileInfo cur_info(cursor);
                const QString parent = QDir::cleanPath(cur_info.path());
                const QString leaf = cur_info.fileName();
                if (parent == cursor || leaf.isEmpty())
                {
                    resolved = cursor;
                }
                else
                {
                    tail.append(leaf);
                    cursor = parent;
                    continue;
                }
            }
            for (qsizetype i = tail.size() - 1; i >= 0; --i)
            {
                resolved = pathCombine(resolved, tail.at(i));
            }
            return QDir::cleanPath(resolved);
        }

        const QFileInfo cur_info(cursor);
        const QString parent = QDir::cleanPath(cur_info.path());
        const QString leaf = cur_info.fileName();
        if (parent == cursor || leaf.isEmpty())
        {
            break;
        }
        tail.append(leaf);
        cursor = parent;
    }
    return abs_clean;
#else
    std::error_code wc_ec;
    const fs::path wc_path = fs::weakly_canonical(toStdString(path), wc_ec);
    if (wc_ec == std::errc::too_many_symbolic_link_levels)
    {
        return {};
    }
    const QString candidate =
        (!wc_ec && !wc_path.empty()) ? toQString(wc_path) : path;
    const QString abs_clean =
        QDir::cleanPath(QFileInfo(candidate).absoluteFilePath());

    QStringList tail;
    QString cursor = abs_clean;
    while (true)
    {
        std::error_code sym_ec;
        const fs::path cur_path = toStdString(cursor);
        const auto st = fs::symlink_status(cur_path, sym_ec);
        if (!sym_ec && fs::exists(st))
        {
            std::error_code can_ec;
            const fs::path canon = fs::canonical(cur_path, can_ec);
            QString resolved;
            if (!can_ec && !canon.empty())
            {
                resolved = QDir::cleanPath(toQString(canon));
            }
            else if (can_ec == std::errc::too_many_symbolic_link_levels)
            {
                return {};
            }
            else if (fs::is_symlink(st))
            {
                const QString target = QFileInfo(cursor).symLinkTarget();
                if (target.isEmpty())
                {
                    return {};
                }
                resolved = canonicalizeExistingPrefix(target, depth + 1);
                if (resolved.isEmpty())
                {
                    return {};
                }
            }
            else
            {
                return {};
            }

            for (qsizetype i = tail.size() - 1; i >= 0; --i)
            {
                resolved = pathCombine(resolved, tail.at(i));
            }
            return QDir::cleanPath(resolved);
        }

        const QFileInfo cur_info(cursor);
        const QString parent = QDir::cleanPath(cur_info.path());
        const QString leaf = cur_info.fileName();
        if (parent == cursor || leaf.isEmpty())
        {
            break;
        }
        tail.append(leaf);
        cursor = parent;
    }
    return abs_clean;
#endif
}
}  // namespace

bool isSafeFileName(QStringView name) noexcept
{
    if (name.isEmpty() || name.contains(u'/') || name.contains(u'\\') ||
        name.contains(u':') || name.contains(QChar(u'\0')))
    {
        return false;
    }
    for (const QChar ch : name)
    {
        if (ch.unicode() < 0x20)
        {
            return false;
        }
    }

    QStringView trimmed = name;
    while (trimmed.endsWith(u' '))
    {
        trimmed.chop(1);
    }
    if (trimmed.isEmpty() || trimmed == "."_L1 ||
        (trimmed.size() >= 2 && trimmed.count(u'.') == trimmed.size()))
    {
        return false;
    }
#ifdef Q_OS_WIN
    if (isWindowsReservedDeviceName(trimmed))
    {
        return false;
    }
#endif
    return true;
}

QString cleanRelativePath(QStringView path) noexcept
{
    if (!isSafeRelativePath(path))
    {
        return {};
    }
    return joinPathSegments(splitRelativeSegments(path));
}

bool isPathInside(const QString& base, const QString& target,
                  bool allow) noexcept
{
    if (base.isEmpty() || target.isEmpty())
    {
        return false;
    }

    const QString canon_base = canonicalizeExistingPrefix(base, 0);
    const QString canon_target = canonicalizeExistingPrefix(target, 0);
    if (canon_base.isEmpty() || canon_target.isEmpty())
    {
        return false;
    }

#ifdef Q_OS_WIN
    constexpr Qt::CaseSensitivity cs = Qt::CaseInsensitive;
#else
    constexpr Qt::CaseSensitivity cs = Qt::CaseSensitive;
#endif
    if (canon_target.compare(canon_base, cs) == 0)
    {
        return allow;
    }
    const QString prefix =
        canon_base.endsWith(u'/') ? canon_base : canon_base + u'/';
    return canon_target.startsWith(prefix, cs);
}

std::optional<QString> resolvePathInside(const QString& base,
                                         QStringView relative,
                                         bool allow) noexcept
{
    if (base.isEmpty())
    {
        return std::nullopt;
    }

    const QString base_abs =
        QDir::cleanPath(QFileInfo(base).absoluteFilePath());
    if (relative.isEmpty())
    {
        if (!allow)
        {
            return std::nullopt;
        }
        return isPathInside(base_abs, base_abs, true)
                   ? std::optional<QString>(base_abs)
                   : std::nullopt;
    }
    if (!isSafeRelativePath(relative))
    {
        return std::nullopt;
    }

    const auto parts = splitRelativeSegments(relative);
    if (parts.empty())
    {
        if (!allow)
        {
            return std::nullopt;
        }
        return isPathInside(base_abs, base_abs, true)
                   ? std::optional<QString>(base_abs)
                   : std::nullopt;
    }

    const QString rel_joined = joinPathSegments(parts);
    const QString combined = pathCombine(base_abs, rel_joined);

    // Fast path: walk top-down from base_abs across the validated relative
    // segments without following links. If every existing segment is a plain
    // non-link entry (stopping at the first missing segment, since non-existent
    // subtrees cannot contain links), the resolved path cannot escape base_abs.
    // Fall back to full canonicalization on any link, reparse point, or
    // unexpected OS error.
    bool needs_canonical = false;
    QString canonical_target = combined;
#if defined Q_OS_WIN32
    std::wstring cursor = toStdString(base_abs);
    if (cursor.empty())
    {
        return std::nullopt;
    }
    std::vector<QStringView> win_parts;
    win_parts.reserve(parts.size());
    for (QStringView win_part : parts)
    {
        // Win32 APIs without \\?\ strip trailing spaces and dots, so normalize
        // them here to catch aliases to existing junctions/symlinks (e.g.
        // "junc /evil.txt").
        while (win_part.endsWith(u' ') || win_part.endsWith(u'.'))
        {
            win_part.chop(1);
        }
        if (win_part.isEmpty())
        {
            return std::nullopt;
        }
        win_parts.push_back(win_part);
    }
    const DWORD base_attrs = GetFileAttributesW(cursor.c_str());
    if (base_attrs == INVALID_FILE_ATTRIBUTES ||
        (base_attrs & FILE_ATTRIBUTE_REPARSE_POINT) != 0)
    {
        needs_canonical = true;
        canonical_target = pathCombine(base_abs, joinPathSegments(win_parts));
    }
    for (size_t i = 0; !needs_canonical && i < win_parts.size(); ++i)
    {
        if (cursor.back() != L'\\')
        {
            cursor.push_back(L'\\');
        }
        const QStringView seg = win_parts[i];
        cursor.append(seg.utf16(), seg.utf16() + seg.size());

        const DWORD attrs = GetFileAttributesW(cursor.c_str());
        if (attrs == INVALID_FILE_ATTRIBUTES)
        {
            const DWORD err = GetLastError();
            if (err == ERROR_FILE_NOT_FOUND || err == ERROR_PATH_NOT_FOUND)
            {
                break;
            }
            needs_canonical = true;
            canonical_target =
                pathCombine(base_abs, joinPathSegments(win_parts));
            break;
        }
        if ((attrs & FILE_ATTRIBUTE_REPARSE_POINT) != 0)
        {
            needs_canonical = true;
            canonical_target =
                pathCombine(base_abs, joinPathSegments(win_parts));
            break;
        }
    }
#else
    QByteArray cursor = QFile::encodeName(base_abs);
    if (cursor.isEmpty())
    {
        return std::nullopt;
    }
    bool probed = false;
#if defined(POLYMC_HAVE_OPENAT2) || \
    (defined(Q_OS_LINUX) && defined(SYS_openat2))
    static std::atomic<bool> openat2_available{true};
    if (openat2_available.load(std::memory_order_relaxed))
    {
        const int base_fd =
            ::open(cursor.constData(), O_PATH | O_DIRECTORY | O_CLOEXEC);
        if (base_fd >= 0)
        {
            const QByteArray rel_native = QFile::encodeName(rel_joined);
#if defined(POLYMC_HAVE_OPENAT2)
            struct open_how how{};
            how.flags = O_PATH | O_CLOEXEC;
            how.mode = 0;
            how.resolve = RESOLVE_BENEATH | RESOLVE_NO_SYMLINKS;
            const int fd =
                ::openat2(base_fd, rel_native.constData(), &how, sizeof(how));
#else
#ifdef RESOLVE_BENEATH
            struct open_how how{};
            how.flags = O_PATH | O_CLOEXEC;
            how.mode = 0;
            how.resolve = RESOLVE_BENEATH | RESOLVE_NO_SYMLINKS;
#else
            struct OpenHowCompat
            {
                uint64_t flags;
                uint64_t mode;
                uint64_t resolve;
            };
            OpenHowCompat how{};
            how.flags = O_PATH | O_CLOEXEC;
            how.mode = 0;
            how.resolve = 0x08 | 0x04;
#endif
            const int fd = static_cast<int>(::syscall(SYS_openat2, base_fd,
                                                      rel_native.constData(),
                                                      &how, sizeof(how)));
#endif
            const int open_err = (fd < 0) ? errno : 0;
            ::close(base_fd);
            if (fd >= 0)
            {
                ::close(fd);
                probed = true;
            }
            else if (open_err == ENOSYS || open_err == EPERM)
            {
                openat2_available.store(false, std::memory_order_relaxed);
            }
            else if (open_err == ENOENT || open_err == ENOTDIR)
            {
                probed = true;
            }
            else
            {
                needs_canonical = true;
                probed = true;
            }
        }
    }
#endif
    if (!probed)
    {
        for (const QStringView part : parts)
        {
            if (!cursor.endsWith('/'))
            {
                cursor.append('/');
            }
            cursor.append(QFile::encodeName(part.toString()));

            struct stat st{};
            if (::lstat(cursor.constData(), &st) != 0)
            {
                if (errno == ENOENT || errno == ENOTDIR)
                {
                    break;
                }
                needs_canonical = true;
                break;
            }
            if (S_ISLNK(st.st_mode))
            {
                needs_canonical = true;
                break;
            }
        }
    }
#endif

    if (needs_canonical && !isPathInside(base_abs, canonical_target, allow))
    {
        return std::nullopt;
    }
    return combined;
}

QString urlToSafeCachePath(const QUrl& url, QStringView fallback) noexcept
{
    const QString raw_host = url.host();
    const QString safe_host = raw_host.isEmpty()
                                  ? QStringLiteral("local")
                                  : removeInvalidFilenameChars(raw_host);
    const QString norm_path = url.adjusted(QUrl::NormalizePathSegments).path();
    QStringList safe_segments;
    for (const QStringView segment :
         QStringView(norm_path).tokenize(u'/', Qt::SkipEmptyParts))
    {
        if (segment == "."_L1 || segment == ".."_L1)
        {
            continue;
        }
        safe_segments.append(removeInvalidFilenameChars(segment));
    }
    const QString tail = safe_segments.isEmpty()
                             ? removeInvalidFilenameChars(fallback)
                             : safe_segments.join(u'/');
    return safe_host + u'/' + tail;
}

QString resolveExecutable(QString path) noexcept
{
    if (path.isEmpty())
    {
        return QString();
    }
    path = QDir::fromNativeSeparators(path);
    if (!path.contains(u'/'))
    {
        path = QStandardPaths::findExecutable(path);
    }
    const QFileInfo path_info(path);
    if (!path_info.exists() || !path_info.isExecutable())
    {
        return QString();
    }
    return path_info.absoluteFilePath();
}

/**
 * Normalize path
 *
 * Any paths inside the current folder will be normalized to relative paths (to
 * current) Other paths will be made absolute
 */
QString normalizePath(const QString& path) noexcept
{
    const QDir current_dir(QDir::currentPath());
    const QString current_absolute = QDir::cleanPath(current_dir.absolutePath());

    const QDir target_dir(path);
    const QString target_absolute = QDir::cleanPath(target_dir.absolutePath());

#ifdef Q_OS_WIN
    constexpr Qt::CaseSensitivity case_sensitivity = Qt::CaseInsensitive;
#else
    constexpr Qt::CaseSensitivity case_sensitivity = Qt::CaseSensitive;
#endif
    const QString current_prefix = current_absolute.endsWith(u'/')
                                       ? current_absolute
                                       : current_absolute + u'/';

    if (target_absolute.compare(current_absolute, case_sensitivity) == 0 ||
        target_absolute.startsWith(current_prefix, case_sensitivity))
    {
        return current_dir.relativeFilePath(target_absolute);
    }
    return target_absolute;
}

namespace
{
constexpr QStringView k_bad_filename_chars = u"\"\\/?<>:;*|!+\r\n";
}  // namespace

QString removeInvalidFilenameChars(QStringView string,
                                   QChar replacement) noexcept
{
    const QChar safe_pad =
        (replacement == u'.' || replacement == u' ' ||
         replacement.unicode() < 0x20 ||
         k_bad_filename_chars.contains(replacement))
            ? u'_'
            : replacement;
    QString out;
    out.reserve(string.size());
    for (const QChar ch : string)
    {
        out.append((ch.unicode() < 0x20 || k_bad_filename_chars.contains(ch))
                       ? replacement
                       : ch);
    }
    while (out.endsWith(u' ') || out.endsWith(u'.'))
    {
        out.chop(1);
    }
    if (out.isEmpty() || out == "."_L1 || out == ".."_L1)
    {
        return QString(safe_pad);
    }
    if (isWindowsReservedDeviceName(out))
    {
        out.prepend(safe_pad);
    }
    return out;
}

QString dirNameFromString(QStringView string, const QString& directory) noexcept
{
    int num = 0;
    const QString base_name = removeInvalidFilenameChars(string, u'-');
    QString dir_name;
    do
    {
        if (num == 0)
        {
            dir_name = base_name;
        }
        else
        {
            dir_name = base_name + u"("_s + QString::number(num) + u")"_s;
        }

        // If it's over 9000
        if (num > 9000)
        {
            return u""_s;
        }
        num++;
    } while (QFileInfo(pathCombine(directory, dir_name)).exists());
    return dir_name;
}

// Does the folder path contain any '!'? If yes, return true, otherwise false.
// (This is a problem for Java)
bool checkProblemticPathJava(const QDir& folder) noexcept
{
    return folder.absolutePath().contains(u'!');
}

QString getDesktopDir() noexcept
{
    return QStandardPaths::writableLocation(QStandardPaths::DesktopLocation);
}

namespace
{
void removeExistingForMerge(const fs::path& target,
                            const fs::file_status& status,
                            std::error_code& error)
{
    if (!fs::exists(status))
    {
        return;
    }
#if defined Q_OS_WIN32
    DWORD win_error = ERROR_SUCCESS;
    if (!deleteNativePath(target.native(), &win_error))
    {
        if (win_error != ERROR_SUCCESS)
        {
            error.assign(static_cast<int>(win_error), std::system_category());
        }
        else
        {
            error = std::make_error_code(std::errc::permission_denied);
        }
    }
#else
    if (fs::is_directory(status))
    {
        fs::remove_all(target, error);
    }
    else
    {
        fs::remove(target, error);
    }
#endif
}

bool isJunctionEntry(const fs::path& path) noexcept
{
#if defined Q_OS_WIN32
    const DWORD attrs = GetFileAttributesW(path.c_str());
    if (attrs == INVALID_FILE_ATTRIBUTES ||
        (attrs & FILE_ATTRIBUTE_REPARSE_POINT) == 0)
    {
        return false;
    }
    WIN32_FIND_DATAW find_data{};
    HANDLE handle = FindFirstFileW(path.c_str(), &find_data);
    if (handle == INVALID_HANDLE_VALUE)
    {
        return true;
    }
    FindClose(handle);
    return find_data.dwReserved0 == IO_REPARSE_TAG_MOUNT_POINT;
#else
    (void)path;
    return false;
#endif
}
}  // namespace

bool mergeFolders(const QString& destination, const QString& source) noexcept
{
    if (destination.isEmpty() || source.isEmpty() ||
        isPathInside(source, destination, true))
    {
        return false;
    }

    bool ok = true;
    std::error_code ec;
    const fs::path full_src_path = toStdString(source);
    const fs::path full_dst_path = toStdString(destination);

    fs::create_directories(full_dst_path, ec);
    if (ec)
    {
        qCCritical(lcFS) << "Failed to create destination directory"
                         << destination << ":"
                         << QString::fromStdString(ec.message());
        return false;
    }

    struct MergeDir
    {
        fs::path m_src_dir;
        fs::path m_dst_dir;
    };
    struct MergeEntry
    {
        fs::directory_entry m_entry;
        fs::path m_dst_path;
    };

    // Traverse iteratively instead of calling lexically_relative(), which
    // breaks on Windows extended-length paths in MinGW libstdc++.
    std::vector<MergeEntry> entries;
    std::vector<MergeDir> pending_dirs;
    pending_dirs.push_back({full_src_path, full_dst_path});
    while (!pending_dirs.empty() && !ec)
    {
        const fs::path src_dir = std::move(pending_dirs.back().m_src_dir);
        const fs::path dst_dir = std::move(pending_dirs.back().m_dst_dir);
        pending_dirs.pop_back();

        for (fs::directory_iterator it(src_dir, ec), end; !ec && it != end;
             it.increment(ec))
        {
            const fs::directory_entry& entry = *it;
            const fs::path name = entry.path().filename();
            if (name.empty() || name == "." || name == "..")
            {
                continue;
            }

            const fs::path child_dst = dst_dir / name;
            if (isJunctionEntry(entry.path()))
            {
                qCWarning(lcFS)
                    << "Skipping junction during folder merge:"
                    << toQString(entry.path());
                continue;
            }
            entries.push_back({entry, child_dst});

            std::error_code type_ec;
            if (!entry.is_symlink(type_ec) && !type_ec &&
                entry.is_directory(type_ec) && !type_ec)
            {
                pending_dirs.push_back({entry.path(), child_dst});
            }
        }
    }
    if (ec)
    {
        qCCritical(lcFS) << "Failed to go through" << source << ":"
                         << QString::fromStdString(ec.message());
        return false;
    }

    for (const auto& merge_entry : entries)
    {
        const fs::directory_entry& entry = merge_entry.m_entry;
        const fs::path& child_dst = merge_entry.m_dst_path;
        std::error_code entry_ec;
        const auto dst_status = fs::symlink_status(child_dst, entry_ec);
        if (dst_status.type() == fs::file_type::not_found)
        {
            entry_ec.clear();
        }

        if (!entry_ec && entry.is_symlink(entry_ec))
        {
            fs::create_directories(child_dst.parent_path(), entry_ec);
            if (!entry_ec)
            {
                removeExistingForMerge(child_dst, dst_status, entry_ec);
            }
            if (!entry_ec)
            {
                fs::rename(entry.path(), child_dst, entry_ec);
                if (entry_ec)
                {
                    entry_ec.clear();
                    fs::copy_symlink(entry.path(), child_dst, entry_ec);
                }
            }
        }
        else if (!entry_ec && entry.is_directory(entry_ec))
        {
            if (!entry_ec && fs::exists(dst_status) &&
                !fs::is_directory(dst_status))
            {
                removeExistingForMerge(child_dst, dst_status, entry_ec);
            }
            if (!entry_ec && !fs::is_directory(dst_status))
            {
                fs::create_directories(child_dst, entry_ec);
            }
        }
        else if (!entry_ec && entry.is_regular_file(entry_ec))
        {
            fs::create_directories(child_dst.parent_path(), entry_ec);
            if (!entry_ec)
            {
                removeExistingForMerge(child_dst, dst_status, entry_ec);
            }
            if (!entry_ec)
            {
                fs::rename(entry.path(), child_dst, entry_ec);
                if (entry_ec)
                {
                    entry_ec.clear();
                    fs::copy_file(entry.path(), child_dst,
                                  fs::copy_options::overwrite_existing,
                                  entry_ec);
                }
            }
        }
        if (entry_ec)
        {
            qCCritical(lcFS)
                << u"File copy failed with: %1. File was %2 -> %3"_s.arg(
                       QString::fromStdString(entry_ec.message()),
                       toQString(entry.path()), toQString(child_dst));
            ok = false;
        }
    }

    return ok;
}

}  // namespace FS
