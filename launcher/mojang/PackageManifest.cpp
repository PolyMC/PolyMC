#include "PackageManifest.h"
#include "Logging.h"
#include <Json.h>
#include <QByteArrayView>
#include <QCryptographicHash>
#include <QDebug>
#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QJsonDocument>
#include <QJsonObject>
#include <algorithm>
#include <atomic>
#include <filesystem>
#include <stdint.h>
#include <system_error>
#include <thread>
#include <utility>
#include <vector>

using namespace Qt::StringLiterals;

#if defined(Q_OS_WIN32)
#include <windows.h>
#include <bcrypt.h>
#else
#include <errno.h>
#include <fcntl.h>
#include <unistd.h>
#endif

namespace mojang_files
{

int Path::compare(const Path& rhs) const noexcept
{
    auto left_cursor = begin();
    const auto left_end = end();
    auto right_cursor = rhs.begin();
    const auto right_end = rhs.end();

    while (left_cursor != left_end && right_cursor != right_end)
    {
        if (*left_cursor < *right_cursor)
        {
            return -1;
        }
        else if (*left_cursor > *right_cursor)
        {
            return 1;
        }
        left_cursor++;
        right_cursor++;
    }

    if (left_cursor == left_end)
    {
        if (right_cursor == right_end)
        {
            return 0;
        }
        return -1;
    }
    return 1;
}

void Package::addFile(const Path& path, const File& file)
{
    addFolder(path.parent_path());
    files[path] = file;
}

void Package::addFolder(Path folder)
{
    if (!folder.has_parent_path())
    {
        return;
    }
    do
    {
        folders.insert(folder);
        folder = folder.parent_path();
    } while (folder.has_parent_path());
}

void Package::addLink(const Path& path, const QString& target)
{
    addFolder(path.parent_path());
    symlinks[path] = target;
}

void Package::addSource(const FileSource& source)
{
    sources[source.hash] = source;
}

namespace
{
Result<> fromJson(const QJsonDocument& doc, Package& out)
{
    std::set<Path> seen_paths;
    if (!doc.isObject())
    {
        return std::unexpected(u"file manifest is not an object"_s);
    }
    const QJsonObject root = doc.object();

    const auto files_object = Json::ensureObject(root, "files");
    auto iter = files_object.begin();
    while (iter != files_object.end())
    {
        const Path object_path(iter.key());
        const auto value = iter.value();
        iter++;
        if (seen_paths.count(object_path))
        {
            return std::unexpected(
                u"duplicate path inside manifest, the manifest is invalid"_s);
        }
        if (!value.isObject())
        {
            return std::unexpected(
                u"file entry inside manifest is not an an object"_s);
        }
        seen_paths.insert(object_path);

        const auto file_object = value.toObject();
        auto type_res = Json::requireString(file_object, "type");
        if (!type_res)
        {
            return std::unexpected(std::move(type_res).error());
        }
        const QString type = *std::move(type_res);
        if (type == "directory"_L1)
        {
            out.addFolder(object_path);
            continue;
        }
        else if (type == "file"_L1)
        {
            FileSource best_source;
            File file;
            bool has_raw = false;
            file.executable =
                Json::ensureBoolean(file_object, "executable", false);
            auto downloads_res = Json::requireObject(file_object, "downloads");
            if (!downloads_res)
            {
                return std::unexpected(std::move(downloads_res).error());
            }
            const QJsonObject downloads = *std::move(downloads_res);
            for (auto download_it = downloads.begin();
                 download_it != downloads.end(); download_it++)
            {
                FileSource source;

                auto download_object_res =
                    Json::requireObject(download_it.value());
                if (!download_object_res)
                {
                    return std::unexpected(
                        std::move(download_object_res).error());
                }
                const QJsonObject download_object =
                    *std::move(download_object_res);
                auto hash_res = Json::requireString(download_object, "sha1");
                if (!hash_res)
                {
                    return std::unexpected(std::move(hash_res).error());
                }
                source.hash = *std::move(hash_res);
                const auto size_value = download_object.value(u"size"_s);
                const qint64 parsed_size = size_value.toInteger(-1);
                if (!size_value.isDouble() || parsed_size < 0)
                {
                    return std::unexpected<QString>(
                        u"Invalid size for file "_s + object_path.toString());
                }
                source.size = static_cast<std::uint64_t>(parsed_size);
                auto url_res = Json::requireString(download_object, "url");
                if (!url_res)
                {
                    return std::unexpected(std::move(url_res).error());
                }
                source.url = *std::move(url_res);

                const auto compression = download_it.key();
                if (compression == "raw"_L1)
                {
                    file.hash = source.hash;
                    file.size = source.size;
                    source.compression = Compression::Raw;
                    has_raw = true;
                }
                else if (compression == "lzma"_L1)
                {
                    source.compression = Compression::Lzma;
                }
                else
                {
                    continue;
                }
                best_source.upgrade(source);
            }
            if (best_source.isBad() || !has_raw)
            {
                return std::unexpected<QString>(
                    u"No valid compression method for file "_s +
                    object_path.toString());
            }
            out.addFile(object_path, file);
            out.sources[file.hash] = best_source;
        }
        else if (type == "link"_L1)
        {
            auto target_res = Json::requireString(file_object, "target");
            if (!target_res)
            {
                return std::unexpected(std::move(target_res).error());
            }
            out.addLink(object_path, *target_res);
        }
        else
        {
            return std::unexpected<QString>(
                u"Invalid item type in manifest: "_s + type);
        }
    }
    // make sure the containing folder exists
    out.folders.insert(Path());
    return {};
}
}  // namespace

Package Package::fromManifestContents(const QByteArray& contents)
{
    Package out;
    const auto doc = Json::requireDocument(contents, u"Manifest"_s);
    if (!doc)
    {
        qCDebug(lcLauncher)
            << u"Unable to parse manifest: %1"_s.arg(doc.error());
        out.valid = false;
        return out;
    }
    if (const auto res = fromJson(*doc, out); !res)
    {
        qCDebug(lcLauncher)
            << u"Unable to parse manifest: %1"_s.arg(res.error());
        out.valid = false;
        return out;
    }
    return out;
}

Package Package::fromManifestFile(const QString& filename)
{
    Package out;
    const auto doc = Json::requireDocument(filename, filename);
    if (!doc)
    {
        qCDebug(lcLauncher)
            << u"Unable to parse manifest file %1: %2"_s.arg(filename,
                                                             doc.error());
        out.valid = false;
        return out;
    }
    if (const auto res = fromJson(*doc, out); !res)
    {
        qCDebug(lcLauncher)
            << u"Unable to parse manifest file %1: %2"_s.arg(filename,
                                                             res.error());
        out.valid = false;
        return out;
    }
    return out;
}

namespace
{
struct PendingInspectedFile
{
    QString m_relpath;
    QString m_abspath;
    File m_file;
};

struct InspectHashShared
{
    std::vector<PendingInspectedFile>* m_items = nullptr;
    std::atomic<size_t> m_next{0};
    std::atomic<bool> m_failed{false};
};

#if defined(Q_OS_WIN32)
bool hashFileWithQt(const QString& abspath, std::vector<char>& buffer,
                    QString& outhex)
{
    QFile input(abspath);
    if (!input.open(QIODevice::ReadOnly))
    {
        qCCritical(lcLauncher) << "Folder inspection: Failed to open file:" << abspath;
        return false;
    }
    QCryptographicHash hash(QCryptographicHash::Sha1);
    while (true)
    {
        const qint64 bytes_read =
            input.read(buffer.data(), static_cast<qint64>(buffer.size()));
        if (bytes_read < 0)
        {
            qCCritical(lcLauncher) << "Folder inspection: Failed to read file:" << abspath;
            return false;
        }
        if (bytes_read == 0)
        {
            break;
        }
        hash.addData(
            QByteArrayView{buffer.data(), static_cast<qsizetype>(bytes_read)});
    }
    outhex = QString::fromLatin1(hash.result().toHex());
    return true;
}

std::wstring toWinExtendedPath(const QString& path)
{
    const QString native = QDir::toNativeSeparators(path);
    if (native.startsWith(QStringLiteral("\\\\?\\")) ||
        native.startsWith(QStringLiteral("\\\\.\\")))
    {
        return native.toStdWString();
    }
    if (native.startsWith(QStringLiteral("\\\\")))
    {
        return QString(QStringLiteral("\\\\?\\UNC\\") + native.mid(2))
            .toStdWString();
    }
    return QString(QStringLiteral("\\\\?\\") + native).toStdWString();
}

struct WinSha1Context
{
    BCRYPT_ALG_HANDLE m_alg = nullptr;
    std::vector<uint8_t> m_hashobj;

    WinSha1Context()
    {
        if (BCryptOpenAlgorithmProvider(&m_alg, BCRYPT_SHA1_ALGORITHM, nullptr,
                                        0) == 0)
        {
            DWORD object_length = 0;
            DWORD bytes_returned = 0;
            if (BCryptGetProperty(m_alg, BCRYPT_OBJECT_LENGTH,
                                  reinterpret_cast<PUCHAR>(&object_length),
                                  sizeof(object_length), &bytes_returned,
                                  0) == 0 &&
                object_length > 0)
            {
                m_hashobj.resize(object_length);
            }
            else
            {
                BCryptCloseAlgorithmProvider(m_alg, 0);
                m_alg = nullptr;
            }
        }
    }

    ~WinSha1Context()
    {
        if (m_alg != nullptr)
        {
            BCryptCloseAlgorithmProvider(m_alg, 0);
        }
    }
};

bool hashFileNative(const QString& abspath, WinSha1Context& ctx,
                    std::vector<char>& buffer, QString& outhex)
{
    if (ctx.m_alg == nullptr)
    {
        return hashFileWithQt(abspath, buffer, outhex);
    }

    const std::wstring native = toWinExtendedPath(abspath);
    HANDLE handle =
        CreateFileW(native.c_str(), GENERIC_READ,
                    FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                    nullptr, OPEN_EXISTING, FILE_FLAG_SEQUENTIAL_SCAN, nullptr);
    if (handle == INVALID_HANDLE_VALUE)
    {
        qCCritical(lcLauncher) << "Folder inspection: Failed to open file:" << abspath;
        return false;
    }

    BCRYPT_HASH_HANDLE hash_handle = nullptr;
    if (BCryptCreateHash(ctx.m_alg, &hash_handle, ctx.m_hashobj.data(),
                         static_cast<ULONG>(ctx.m_hashobj.size()), nullptr, 0,
                         0) != 0)
    {
        CloseHandle(handle);
        return hashFileWithQt(abspath, buffer, outhex);
    }

    bool ok = true;
    while (true)
    {
        DWORD bytes_read = 0;
        if (ReadFile(handle, buffer.data(), static_cast<DWORD>(buffer.size()),
                     &bytes_read, nullptr) == 0)
        {
            qCCritical(lcLauncher) << "Folder inspection: Failed to read file:" << abspath;
            ok = false;
            break;
        }
        if (bytes_read == 0)
        {
            break;
        }
        if (BCryptHashData(hash_handle, reinterpret_cast<PUCHAR>(buffer.data()),
                           bytes_read, 0) != 0)
        {
            qCCritical(lcLauncher) << "Folder inspection: Failed to hash file:" << abspath;
            ok = false;
            break;
        }
    }

    uint8_t digest[20]{};
    if (ok && BCryptFinishHash(hash_handle, digest, sizeof(digest), 0) != 0)
    {
        qCCritical(lcLauncher) << "Folder inspection: Failed to finalize hash:" << abspath;
        ok = false;
    }

    BCryptDestroyHash(hash_handle);
    CloseHandle(handle);

    if (!ok)
    {
        return false;
    }
    outhex = QString::fromLatin1(
        QByteArray(reinterpret_cast<const char*>(digest), sizeof(digest))
            .toHex());
    return true;
}
#else
bool hashFileNative(const QString& abspath, std::vector<char>& buffer,
                    QString& outhex)
{
    const QByteArray encoded = QFile::encodeName(abspath);
    const int fd = ::open(encoded.constData(), O_RDONLY | O_CLOEXEC);
    if (fd < 0)
    {
        qCCritical(lcLauncher) << "Folder inspection: Failed to open file:" << abspath;
        return false;
    }

    QCryptographicHash hash(QCryptographicHash::Sha1);
    while (true)
    {
        const ssize_t bytes_read = ::read(fd, buffer.data(), buffer.size());
        if (bytes_read < 0)
        {
            if (errno == EINTR)
            {
                continue;
            }
            ::close(fd);
            qCCritical(lcLauncher) << "Folder inspection: Failed to read file:" << abspath;
            return false;
        }
        if (bytes_read == 0)
        {
            break;
        }
        hash.addData(QByteArrayView{buffer.data(), bytes_read});
    }
    ::close(fd);
    outhex = QString::fromLatin1(hash.result().toHex());
    return true;
}
#endif

void inspectHashWorker(InspectHashShared* shared)
{
    constexpr size_t k_read_buf_size = 131072;
    std::vector<char> buffer(k_read_buf_size);
#if defined(Q_OS_WIN32)
    WinSha1Context ctx;
#endif
    while (true)
    {
        if (shared->m_failed.load(std::memory_order_relaxed))
        {
            return;
        }
        const size_t index =
            shared->m_next.fetch_add(1, std::memory_order_relaxed);
        if (index >= shared->m_items->size())
        {
            return;
        }
        PendingInspectedFile& item = (*shared->m_items)[index];
#if defined(Q_OS_WIN32)
        const bool ok =
            hashFileNative(item.m_abspath, ctx, buffer, item.m_file.hash);
#else
        const bool ok =
            hashFileNative(item.m_abspath, buffer, item.m_file.hash);
#endif
        if (!ok)
        {
            shared->m_failed.store(true, std::memory_order_relaxed);
            return;
        }
    }
}
}  // namespace

// FIXME: The error handling is just DEFICIENT
Package Package::fromInspectedFolder(const QString& folder)
{
    const QDir root(folder);

    Package out;
    out.valid = true;
    std::vector<PendingInspectedFile> pending_files;
    QDirIterator iterator(
        folder,
        QDir::NoDotAndDotDot | QDir::AllEntries | QDir::System | QDir::Hidden,
        QDirIterator::Subdirectories);
    while (iterator.hasNext())
    {
        iterator.next();

        const auto file_info = iterator.fileInfo();
        const auto relative_path = root.relativeFilePath(file_info.filePath());
#ifndef Q_OS_WIN32
        if (file_info.isSymLink())
        {
            std::error_code error_code;
            const auto target = std::filesystem::read_symlink(
                file_info.filesystemFilePath(), error_code);
            if (error_code)
            {
                qCCritical(lcLauncher) << "Folder inspection: Unknown filesystem object:"
                            << file_info.absoluteFilePath();
                out.valid = false;
                break;
            }
            out.addLink(relative_path, QFile::decodeName(target.c_str()));
        }
        else
#endif
            if (file_info.isDir())
        {
            out.addFolder(relative_path);
        }
        else if (file_info.isFile())
        {
            PendingInspectedFile pending;
            pending.m_relpath = relative_path;
            pending.m_abspath = file_info.absoluteFilePath();
            pending.m_file.executable = file_info.isExecutable();
            pending.m_file.size = file_info.size();
            pending_files.push_back(std::move(pending));
        }
        else
        {
            // Something else... oh my
            qCCritical(lcLauncher) << "Folder inspection: Unknown filesystem object:"
                        << file_info.absoluteFilePath();
            out.valid = false;
            break;
        }
    }

    if (out.valid && !pending_files.empty())
    {
        constexpr unsigned int k_max_hash_workers = 8;
        const unsigned int hardware_threads =
            std::thread::hardware_concurrency();
        unsigned int workers = 1;
        if (pending_files.size() >= 4 && hardware_threads > 1)
        {
            const unsigned int capped =
                pending_files.size() > k_max_hash_workers
                    ? k_max_hash_workers
                    : static_cast<unsigned int>(pending_files.size());
            workers =
                std::min(capped, std::min(hardware_threads, k_max_hash_workers));
        }

        InspectHashShared shared;
        shared.m_items = &pending_files;
        if (workers <= 1)
        {
            inspectHashWorker(&shared);
        }
        else
        {
            std::vector<std::thread> threads;
            threads.reserve(workers - 1);
            for (unsigned int i = 1; i < workers; ++i)
            {
                threads.emplace_back(&inspectHashWorker, &shared);
            }
            inspectHashWorker(&shared);
            for (std::thread& thread : threads)
            {
                thread.join();
            }
        }

        if (shared.m_failed.load(std::memory_order_relaxed))
        {
            out.valid = false;
        }
        else
        {
            for (const PendingInspectedFile& item : pending_files)
            {
                out.addFile(item.m_relpath, item.m_file);
            }
        }
    }
    out.folders.insert(Path(u"."_s));
    return out;
}

namespace
{
bool shallowFirstLess(const Path& lhs, const Path& rhs)
{
    const auto lhs_depth = lhs.length();
    const auto rhs_depth = rhs.length();
    if (lhs_depth != rhs_depth)
    {
        return lhs_depth < rhs_depth;
    }
    return lhs < rhs;
}

bool deepFirstLess(const Path& lhs, const Path& rhs)
{
    const auto lhs_depth = lhs.length();
    const auto rhs_depth = rhs.length();
    if (lhs_depth != rhs_depth)
    {
        return lhs_depth > rhs_depth;
    }
    return lhs < rhs;
}
}  // namespace

UpdateOperations UpdateOperations::resolve(const Package& from,
                                           const Package& to)
{
    UpdateOperations out;

    if (!from.valid || !to.valid)
    {
        out.valid = false;
        return out;
    }

    // Files
    for (auto iter = from.files.begin(); iter != from.files.end(); iter++)
    {
        const auto& current_hash = iter->second.hash;
        const auto& current_executable = iter->second.executable;
        const auto& path = iter->first;

        const auto target_it = to.files.find(path);
        if (target_it == to.files.end())
        {
            // removed
            out.deletes.push_back(path);
            continue;
        }
        const auto& new_hash = target_it->second.hash;
        const bool new_executable = target_it->second.executable;
        if (current_hash != new_hash)
        {
            const auto source_it = to.sources.find(target_it->second.hash);
            if (source_it == to.sources.end())
            {
                out.valid = false;
                return out;
            }
            out.deletes.push_back(path);
            out.downloads.emplace(std::pair<Path, FileDownload>{
                path,
                FileDownload(source_it->second, target_it->second.executable)});
        }
        else if (current_executable != new_executable)
        {
            out.executable_fixes[path] = new_executable;
        }
    }
    for (auto iter = to.files.begin(); iter != to.files.end(); iter++)
    {
        const auto& path = iter->first;
        if (!from.files.count(path))
        {
            const auto source_it = to.sources.find(iter->second.hash);
            if (source_it == to.sources.end())
            {
                out.valid = false;
                return out;
            }
            out.downloads.emplace(std::pair<Path, FileDownload>{
                path,
                FileDownload(source_it->second, iter->second.executable)});
        }
    }

    // Folders
    for (const auto& from_path : from.folders)
    {
        if (to.folders.find(from_path) == to.folders.end())
        {
            out.rmdirs.push_back(from_path);
        }
    }
    std::sort(out.rmdirs.begin(), out.rmdirs.end(), deepFirstLess);
    for (const auto& to_path : to.folders)
    {
        if (from.folders.find(to_path) == from.folders.end())
        {
            out.mkdirs.push_back(to_path);
        }
    }
    std::sort(out.mkdirs.begin(), out.mkdirs.end(), shallowFirstLess);

    // Symlinks
    for (auto iter = from.symlinks.begin(); iter != from.symlinks.end(); iter++)
    {
        const auto& current_target = iter->second;
        const auto& path = iter->first;

        const auto target_it = to.symlinks.find(path);
        if (target_it == to.symlinks.end())
        {
            // removed
            out.deletes.push_back(path);
            continue;
        }
        const auto& new_target = target_it->second;
        if (current_target != new_target)
        {
            out.deletes.push_back(path);
            out.mklinks[path] = target_it->second;
        }
    }
    for (auto iter = to.symlinks.begin(); iter != to.symlinks.end(); iter++)
    {
        const auto& path = iter->first;
        if (!from.symlinks.count(path))
        {
            out.mklinks[path] = iter->second;
        }
    }
    out.valid = true;
    return out;
}

}  // namespace mojang_files
