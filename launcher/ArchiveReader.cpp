// SPDX-License-Identifier: GPL-3.0-only
/*
 *  PolyMC - Minecraft Launcher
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
 */

#include "ArchiveReader.h"
#include "FileSystem.h"
#include "Logging.h"
#include "tasks/TransferProgress.h"

#include <archive.h>
#include <archive_entry.h>

#include <QDebug>
#include <QFile>
#include <QFileDevice>
#include <QIODevice>

#include <limits>
#include <string>
#include <utility>

using namespace Qt::StringLiterals;

namespace
{
constexpr size_t k_read_block_size = 65536;
constexpr qint64 k_write_chunk_size = 65536;

QString archiveErrorString(struct archive* handle)
{
    if (!handle)
    {
        return u"Archive is not open"_s;
    }
    const char* message = archive_error_string(handle);
    if (message && *message)
    {
        return QString::fromUtf8(message);
    }
    return u"Unknown archive error"_s;
}

QString decodeEntryPath(const char* utf8, const wchar_t* wide,
                        const char* narrow)
{
    if (utf8 && *utf8)
    {
        return QString::fromUtf8(utf8);
    }
    if (wide && *wide)
    {
        return QString::fromWCharArray(wide);
    }
    if (narrow && *narrow)
    {
        return QString::fromLocal8Bit(narrow);
    }
    return {};
}

uint32_t permissionsToUnixMode(QFileDevice::Permissions permissions) noexcept
{
    uint32_t mode = 0;
    if (permissions.testFlag(QFileDevice::ReadOwner) ||
        permissions.testFlag(QFileDevice::ReadUser))
    {
        mode |= 0400U;
    }
    if (permissions.testFlag(QFileDevice::WriteOwner) ||
        permissions.testFlag(QFileDevice::WriteUser))
    {
        mode |= 0200U;
    }
    if (permissions.testFlag(QFileDevice::ExeOwner) ||
        permissions.testFlag(QFileDevice::ExeUser))
    {
        mode |= 0100U;
    }
    if (permissions.testFlag(QFileDevice::ReadGroup))
    {
        mode |= 0040U;
    }
    if (permissions.testFlag(QFileDevice::WriteGroup))
    {
        mode |= 0020U;
    }
    if (permissions.testFlag(QFileDevice::ExeGroup))
    {
        mode |= 0010U;
    }
    if (permissions.testFlag(QFileDevice::ReadOther))
    {
        mode |= 0004U;
    }
    if (permissions.testFlag(QFileDevice::WriteOther))
    {
        mode |= 0002U;
    }
    if (permissions.testFlag(QFileDevice::ExeOther))
    {
        mode |= 0001U;
    }
    if (mode == 0)
    {
        mode = 0644U;
    }
    return mode;
}
}  // namespace

namespace Archive
{

Reader::~Reader() noexcept
{
    close();
}

Reader::Reader(Reader&& other) noexcept
    : m_archive(other.m_archive), m_entry(other.m_entry)
{
    other.m_archive = nullptr;
    other.m_entry = nullptr;
}

Reader& Reader::operator=(Reader&& other) noexcept
{
    if (this != &other)
    {
        close();
        m_archive = other.m_archive;
        m_entry = other.m_entry;
        other.m_archive = nullptr;
        other.m_entry = nullptr;
    }
    return *this;
}

Result<> Reader::open(const QString& path, ReadMode mode)
{
    close();

    m_archive = archive_read_new();
    if (!m_archive)
    {
        return Unexpected(u"Could not allocate archive reader"_s);
    }

    archive_read_support_format_zip(m_archive);
    if (mode == ReadMode::AllSupported)
    {
        archive_read_support_format_tar(m_archive);
        archive_read_support_filter_gzip(m_archive);
    }

#ifdef Q_OS_WIN
    const std::wstring wide_path = path.toStdWString();
    const int ret = archive_read_open_filename_w(m_archive, wide_path.c_str(),
                                                 k_read_block_size);
#else
    const QByteArray encoded_path = QFile::encodeName(path);
    const int ret = archive_read_open_filename(
        m_archive, encoded_path.constData(), k_read_block_size);
#endif
    if (ret != ARCHIVE_OK)
    {
        const QString err = archiveErrorString(m_archive);
        close();
        return Unexpected(err);
    }
    return {};
}

void Reader::close() noexcept
{
    if (m_archive)
    {
        archive_read_free(m_archive);
        m_archive = nullptr;
    }
    m_entry = nullptr;
}

Reader::StepStatus Reader::nextEntry(EntryInfo& info, QString* error)
{
    if (!m_archive)
    {
        if (error)
        {
            *error = u"Archive is not open"_s;
        }
        return StepStatus::Error;
    }

    int ret = ARCHIVE_RETRY;
    while (ret == ARCHIVE_RETRY)
    {
        ret = archive_read_next_header(m_archive, &m_entry);
    }

    if (ret == ARCHIVE_EOF)
    {
        m_entry = nullptr;
        return StepStatus::End;
    }
    if (ret < ARCHIVE_WARN)
    {
        if (error)
        {
            *error = archiveErrorString(m_archive);
        }
        m_entry = nullptr;
        return StepStatus::Error;
    }
    if (ret == ARCHIVE_WARN)
    {
        qCWarning(lcFS) << "Archive warning:" << archiveErrorString(m_archive);
    }

    info = EntryInfo{};
    info.m_name = decodeEntryPath(archive_entry_pathname_utf8(m_entry),
                                  archive_entry_pathname_w(m_entry),
                                  archive_entry_pathname(m_entry));
    info.m_symlink_target = decodeEntryPath(archive_entry_symlink_utf8(m_entry),
                                            archive_entry_symlink_w(m_entry),
                                            archive_entry_symlink(m_entry));
    info.m_hardlink_target = decodeEntryPath(
        archive_entry_hardlink_utf8(m_entry), archive_entry_hardlink_w(m_entry),
        archive_entry_hardlink(m_entry));

    const auto file_type = archive_entry_filetype(m_entry) & AE_IFMT;
    info.m_is_hardlink = !info.m_hardlink_target.isEmpty();
    info.m_is_symlink = (file_type == AE_IFLNK);
    info.m_is_directory =
        (file_type == AE_IFDIR) ||
        (!info.m_is_symlink && !info.m_is_hardlink && info.m_name.endsWith(u'/'));
    info.m_is_regular = !info.m_is_directory && !info.m_is_symlink &&
                        !info.m_is_hardlink &&
                        (file_type == AE_IFREG || file_type == 0);

    if (archive_entry_size_is_set(m_entry))
    {
        const int64_t size = archive_entry_size(m_entry);
        info.m_size = size > 0 ? size : 0;
    }
    if (archive_entry_perm_is_set(m_entry))
    {
        info.m_mode = archive_entry_perm(m_entry);
        info.m_has_mode = true;
    }
    if (archive_entry_mtime_is_set(m_entry))
    {
        const qint64 secs = archive_entry_mtime(m_entry);
        const qint64 msec = archive_entry_mtime_nsec(m_entry) / 1000000;
        info.m_modified = QDateTime::fromSecsSinceEpoch(secs).addMSecs(msec);
    }

    return StepStatus::Entry;
}

Result<QByteArray> Reader::readEntryData()
{
    if (!m_archive || !m_entry)
    {
        return Unexpected(u"No active archive entry"_s);
    }

    QByteArray data;
    if (archive_entry_size_is_set(m_entry))
    {
        const int64_t expected = archive_entry_size(m_entry);
        if (expected > 0 &&
            expected <= static_cast<int64_t>(std::numeric_limits<int>::max()))
        {
            data.reserve(static_cast<qsizetype>(expected));
        }
    }

    const void* buffer = nullptr;
    size_t size = 0;
    la_int64_t offset = 0;
    while (true)
    {
        const int ret =
            archive_read_data_block(m_archive, &buffer, &size, &offset);
        if (ret == ARCHIVE_EOF)
        {
            break;
        }
        if (ret == ARCHIVE_RETRY)
        {
            continue;
        }
        if (ret < ARCHIVE_WARN)
        {
            return Unexpected(archiveErrorString(m_archive));
        }
        if (offset > data.size())
        {
            const qsizetype gap = offset - data.size();
            data.append(gap, '\0');
        }
        if (size > 0)
        {
            data.append(static_cast<const char*>(buffer),
                        static_cast<qsizetype>(size));
        }
    }
    return data;
}

Result<int64_t> Reader::extractEntryToFile(const QString& target,
                                           TransferProgress* progress)
{
    if (!m_archive || !m_entry)
    {
        return Unexpected(u"No active archive entry"_s);
    }

    FS::ensureFilePathExists(target);
    QFile out(target);
    if (!out.open(QIODevice::WriteOnly | QIODevice::Truncate))
    {
        return Unexpected(
            u"Could not write %1: %2"_s.arg(target, out.errorString()));
    }

    int64_t total_written = 0;
    const void* buffer = nullptr;
    size_t size = 0;
    la_int64_t offset = 0;
    while (true)
    {
        const int ret =
            archive_read_data_block(m_archive, &buffer, &size, &offset);
        if (ret == ARCHIVE_EOF)
        {
            break;
        }
        if (ret == ARCHIVE_RETRY)
        {
            continue;
        }
        if (ret < ARCHIVE_WARN)
        {
            out.close();
            QFile::remove(target);
            return Unexpected(archiveErrorString(m_archive));
        }
        if (offset > total_written)
        {
            if (!out.seek(offset))
            {
                out.close();
                QFile::remove(target);
                return Unexpected(
                    u"Could not seek %1: %2"_s.arg(target, out.errorString()));
            }
            total_written = offset;
        }
        if (size > 0)
        {
            const qint64 written = out.write(static_cast<const char*>(buffer),
                                             static_cast<qint64>(size));
            if (written != static_cast<qint64>(size))
            {
                const QString err = out.errorString();
                out.close();
                QFile::remove(target);
                return Unexpected(
                    u"Could not write %1: %2"_s.arg(target, err));
            }
            total_written += written;
            if (progress)
            {
                progress->done_bytes.fetch_add(written,
                                               std::memory_order_relaxed);
                if (progress->bar_is_bytes.load(std::memory_order_relaxed))
                {
                    progress->bar_current.store(compressedBytesRead(),
                                                std::memory_order_relaxed);
                }
            }
        }
    }

    out.close();
    return total_written;
}

bool Reader::skipEntry() noexcept
{
    if (!m_archive || !m_entry)
    {
        return true;
    }
    return archive_read_data_skip(m_archive) >= ARCHIVE_WARN;
}

int64_t Reader::compressedBytesRead() const noexcept
{
    if (!m_archive)
    {
        return 0;
    }
    const int64_t bytes = archive_filter_bytes(m_archive, -1);
    return bytes > 0 ? bytes : 0;
}

ZipWriter::~ZipWriter() noexcept
{
    abortAndFree();
}

ZipWriter::ZipWriter(ZipWriter&& other) noexcept : m_archive(other.m_archive)
{
    other.m_archive = nullptr;
}

ZipWriter& ZipWriter::operator=(ZipWriter&& other) noexcept
{
    if (this != &other)
    {
        abortAndFree();
        m_archive = other.m_archive;
        other.m_archive = nullptr;
    }
    return *this;
}

bool ZipWriter::open(const QString& path)
{
    abortAndFree();
    m_archive = archive_write_new();
    if (!m_archive)
    {
        return false;
    }
    if (archive_write_set_format_zip(m_archive) != ARCHIVE_OK)
    {
        qCCritical(lcFS)
            << "Failed to configure zip format:" << archiveErrorString(m_archive);
        abortAndFree();
        return false;
    }
    if (archive_write_set_options(m_archive, "hdrcharset=UTF-8") != ARCHIVE_OK)
    {
        qCWarning(lcFS) << "Failed to set UTF-8 zip option:"
                        << archiveErrorString(m_archive);
    }
#ifdef Q_OS_WIN
    const std::wstring wide_path = path.toStdWString();
    const int open_ret =
        archive_write_open_filename_w(m_archive, wide_path.c_str());
#else
    const QByteArray encoded_path = QFile::encodeName(path);
    const int open_ret =
        archive_write_open_filename(m_archive, encoded_path.constData());
#endif
    if (open_ret != ARCHIVE_OK)
    {
        qCCritical(lcFS) << "Failed to open archive for writing:" << path
                         << archiveErrorString(m_archive);
        abortAndFree();
        return false;
    }
    return true;
}

bool ZipWriter::close()
{
    if (!m_archive)
    {
        return true;
    }
    const int close_ret = archive_write_close(m_archive);
    const int free_ret = archive_write_free(m_archive);
    m_archive = nullptr;
    return close_ret == ARCHIVE_OK && free_ret == ARCHIVE_OK;
}

void ZipWriter::abortAndFree() noexcept
{
    if (m_archive)
    {
        archive_write_free(m_archive);
        m_archive = nullptr;
    }
}

void ZipWriter::setCompressed(bool compressed) noexcept
{
    const int ret = compressed
                        ? archive_write_zip_set_compression_deflate(m_archive)
                        : archive_write_zip_set_compression_store(m_archive);
    if (ret != ARCHIVE_OK)
    {
        qCWarning(lcFS) << "Failed to set the zip compression:"
                        << archiveErrorString(m_archive);
    }
}

bool ZipWriter::addData(const QString& name, const QByteArray& data)
{
    struct archive_entry* entry = archive_entry_new();
    if (!entry)
    {
        return false;
    }

    const QByteArray name_utf8 = name.toUtf8();
    archive_entry_set_pathname_utf8(entry, name_utf8.constData());
    archive_entry_set_filetype(entry, AE_IFREG);
    archive_entry_set_size(entry, data.size());
    archive_entry_set_perm(entry, 0644U);
    archive_entry_set_mtime(entry, QDateTime::currentSecsSinceEpoch(), 0);

    const int header_ret = archive_write_header(m_archive, entry);
    archive_entry_free(entry);
    if (header_ret < ARCHIVE_OK ||
        archive_write_data(m_archive, data.constData(),
                           static_cast<size_t>(data.size())) != data.size() ||
        archive_write_finish_entry(m_archive) < ARCHIVE_OK)
    {
        qCCritical(lcFS) << "Failed to write" << name << ":"
                         << archiveErrorString(m_archive);
        return false;
    }
    return true;
}

bool ZipWriter::addDiskFile(const QFileInfo& source, const QString& relative)
{
    QFile file(source.absoluteFilePath());
    if (!file.open(QIODevice::ReadOnly))
    {
        qCCritical(lcFS) << "Failed to open file for zipping:"
                         << source.absoluteFilePath() << file.errorString();
        return false;
    }

    struct archive_entry* entry = archive_entry_new();
    if (!entry)
    {
        return false;
    }

    const QByteArray name_utf8 = relative.toUtf8();
    archive_entry_set_pathname_utf8(entry, name_utf8.constData());
    archive_entry_set_filetype(entry, AE_IFREG);
    archive_entry_set_size(entry, file.size());
    archive_entry_set_perm(entry, permissionsToUnixMode(source.permissions()));
    const QDateTime modified = source.lastModified();
    if (modified.isValid())
    {
        archive_entry_set_mtime(entry, modified.toSecsSinceEpoch(), 0);
    }

    const int header_ret = archive_write_header(m_archive, entry);
    archive_entry_free(entry);
    if (header_ret < ARCHIVE_OK)
    {
        qCCritical(lcFS) << "Failed to write zip header for" << relative << ":"
                         << archiveErrorString(m_archive);
        return false;
    }

    QByteArray buffer(k_write_chunk_size, Qt::Uninitialized);
    while (!file.atEnd())
    {
        const qint64 bytes_read = file.read(buffer.data(), k_write_chunk_size);
        if (bytes_read < 0)
        {
            qCCritical(lcFS)
                << "Failed reading file for zipping:"
                << source.absoluteFilePath() << file.errorString();
            return false;
        }
        if (bytes_read == 0)
        {
            break;
        }
        if (archive_write_data(m_archive, buffer.constData(),
                               static_cast<size_t>(bytes_read)) < 0)
        {
            qCCritical(lcFS)
                << "Failed writing zip data for" << relative << ":"
                << archiveErrorString(m_archive);
            return false;
        }
    }

    if (archive_write_finish_entry(m_archive) < ARCHIVE_OK)
    {
        qCCritical(lcFS) << "Failed finishing zip entry for" << relative << ":"
                         << archiveErrorString(m_archive);
        return false;
    }
    return true;
}

bool ZipWriter::addEntryFromReader(Reader& reader, const EntryInfo& info)
{
    struct archive_entry* entry = archive_entry_new();
    if (!entry)
    {
        return false;
    }

    const QByteArray name_utf8 = info.m_name.toUtf8();
    archive_entry_set_pathname_utf8(entry, name_utf8.constData());
    if (info.m_is_directory)
    {
        archive_entry_set_filetype(entry, AE_IFDIR);
        archive_entry_set_size(entry, 0);
        archive_entry_set_perm(entry, info.m_has_mode ? info.m_mode : 0755U);
    }
    else
    {
        archive_entry_set_filetype(entry, AE_IFREG);
        archive_entry_set_perm(entry, info.m_has_mode ? info.m_mode : 0644U);
    }
    if (info.m_modified.isValid())
    {
        archive_entry_set_mtime(entry, info.m_modified.toSecsSinceEpoch(), 0);
    }

    QByteArray data;
    if (!info.m_is_directory)
    {
        auto read_res = reader.readEntryData();
        if (!read_res)
        {
            archive_entry_free(entry);
            qCCritical(lcFS) << "Failed to read entry" << info.m_name << ":"
                             << read_res.error();
            return false;
        }
        data = std::move(read_res).value();
        archive_entry_set_size(entry, data.size());
    }

    const int header_ret = archive_write_header(m_archive, entry);
    archive_entry_free(entry);
    if (header_ret < ARCHIVE_OK)
    {
        qCCritical(lcFS) << "Failed to write header for" << info.m_name << ":"
                         << archiveErrorString(m_archive);
        return false;
    }

    if (!data.isEmpty())
    {
        if (archive_write_data(m_archive, data.constData(),
                               static_cast<size_t>(data.size())) < 0)
        {
            qCCritical(lcFS) << "Failed to write data for" << info.m_name << ":"
                             << archiveErrorString(m_archive);
            return false;
        }
    }

    if (archive_write_finish_entry(m_archive) < ARCHIVE_OK)
    {
        qCCritical(lcFS) << "Failed to finish entry" << info.m_name << ":"
                         << archiveErrorString(m_archive);
        return false;
    }
    return true;
}

}  // namespace Archive
