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

#include "MMCZip.h"
#include "FileSystem.h"
#include "Logging.h"
#include "minecraft/mod/Resource.h"
#include "tasks/TransferProgress.h"

#include <archive.h>
#include <archive_entry.h>

#include <QDebug>
#include <QDir>
#include <QFile>
#include <QFileDevice>
#include <QIODevice>

#include <algorithm>
#include <cstring>
#include <limits>
#include <string>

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

void removeExtractedFiles(const QStringList& paths)
{
    for (qsizetype i = paths.size(); i > 0; --i)
    {
        const QString& path = paths.at(i - 1);
        if (path.endsWith(u'/'))
        {
            QDir().rmdir(path);
        }
        else
        {
            QFile::remove(path);
        }
    }
}

class ZipWriter
{
public:
    ZipWriter() noexcept = default;
    ~ZipWriter() noexcept
    {
        if (m_archive)
        {
            archive_write_free(m_archive);
            m_archive = nullptr;
        }
    }

    ZipWriter(const ZipWriter&) = delete;
    ZipWriter& operator=(const ZipWriter&) = delete;

    [[nodiscard]] bool open(const QString& path)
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
        if (archive_write_set_options(m_archive, "hdrcharset=UTF-8") !=
            ARCHIVE_OK)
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

    [[nodiscard]] bool close()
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

    void abortAndFree() noexcept
    {
        if (m_archive)
        {
            archive_write_free(m_archive);
            m_archive = nullptr;
        }
    }

    [[nodiscard]] bool addDiskFile(const QFileInfo& source,
                                   const QString& relative)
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
        archive_entry_set_perm(entry,
                               permissionsToUnixMode(source.permissions()));
        const QDateTime modified = source.lastModified();
        if (modified.isValid())
        {
            archive_entry_set_mtime(entry, modified.toSecsSinceEpoch(), 0);
        }

        const int header_ret = archive_write_header(m_archive, entry);
        archive_entry_free(entry);
        if (header_ret < ARCHIVE_OK)
        {
            qCCritical(lcFS) << "Failed to write zip header for" << relative
                             << ":" << archiveErrorString(m_archive);
            return false;
        }

        QByteArray buffer(k_write_chunk_size, Qt::Uninitialized);
        while (!file.atEnd())
        {
            const qint64 bytes_read =
                file.read(buffer.data(), k_write_chunk_size);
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
            qCCritical(lcFS) << "Failed finishing zip entry for" << relative
                             << ":" << archiveErrorString(m_archive);
            return false;
        }
        return true;
    }

    [[nodiscard]] bool addEntryFromReader(MMCZip::ArchiveReader& reader,
                                          const MMCZip::EntryInfo& info)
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
            archive_entry_set_mtime(entry, info.m_modified.toSecsSinceEpoch(),
                                    0);
        }

        QByteArray data;
        if (!info.m_is_directory)
        {
            auto read_res = reader.readEntryData();
            if (!read_res)
            {
                archive_entry_free(entry);
                qCCritical(lcFS)
                    << "Failed to read entry" << info.m_name << ":"
                    << read_res.error();
                return false;
            }
            data = *std::move(read_res);
            archive_entry_set_size(entry, data.size());
        }

        const int header_ret = archive_write_header(m_archive, entry);
        archive_entry_free(entry);
        if (header_ret < ARCHIVE_OK)
        {
            qCCritical(lcFS) << "Failed to write header for" << info.m_name
                             << ":" << archiveErrorString(m_archive);
            return false;
        }

        if (!data.isEmpty())
        {
            if (archive_write_data(m_archive, data.constData(),
                                   static_cast<size_t>(data.size())) < 0)
            {
                qCCritical(lcFS)
                    << "Failed to write data for" << info.m_name << ":"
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

private:
    struct archive* m_archive = nullptr;
};

bool isNotMetaInf(const QString& key)
{
    return !key.contains(u"META-INF"_s);
}

bool mergeZipFiles(ZipWriter& writer, const QFileInfo& from,
                   QSet<QString>& contained,
                   MMCZip::FilterFunction filter = nullptr)
{
    MMCZip::ArchiveReader reader;
    if (const auto open_res =
            reader.open(from.filePath(), MMCZip::ReadMode::ZipOnly);
        !open_res)
    {
        qCCritical(lcFS) << "Failed to open" << from.filePath() << ":"
                         << open_res.error();
        return false;
    }

    MMCZip::EntryInfo info;
    QString error;
    while (true)
    {
        const auto step = reader.nextEntry(info, &error);
        if (step == MMCZip::ArchiveReader::StepStatus::End)
        {
            break;
        }
        if (step == MMCZip::ArchiveReader::StepStatus::Error)
        {
            qCCritical(lcFS)
                << "Failed reading" << from.filePath() << ":" << error;
            return false;
        }

        if (info.m_is_symlink || info.m_is_hardlink)
        {
            if (!reader.skipEntry())
            {
                return false;
            }
            continue;
        }

        if (filter && !filter(info.m_name))
        {
            qCDebug(lcFS) << "Skipping file " << info.m_name << " from "
                          << from.fileName() << " - filtered";
            if (!reader.skipEntry())
            {
                return false;
            }
            continue;
        }
        if (contained.contains(info.m_name))
        {
            qCDebug(lcFS) << "Skipping already contained file " << info.m_name
                          << " from " << from.fileName();
            if (!reader.skipEntry())
            {
                return false;
            }
            continue;
        }
        contained.insert(info.m_name);

        if (!writer.addEntryFromReader(reader, info))
        {
            return false;
        }
    }
    return true;
}

bool compressFilesIntoWriter(ZipWriter& writer, const QString& dir,
                             const QFileInfoList& files,
                             std::shared_ptr<TransferProgress> progress)
{
    const QDir directory(dir);
    if (!directory.exists())
    {
        return false;
    }

    if (progress)
    {
        int64_t total_bytes = 0;
        for (const auto& entry : files)
        {
            if (entry.size() > 0)
            {
                total_bytes += entry.size();
            }
        }
        progress->total_items.store(files.size(), std::memory_order_relaxed);
        progress->total_bytes.store(total_bytes, std::memory_order_relaxed);
    }

    for (const auto& entry : files)
    {
        const QString relative_path =
            directory.relativeFilePath(entry.absoluteFilePath());
        if (!writer.addDiskFile(entry, relative_path))
        {
            return false;
        }
        if (progress)
        {
            progress->addProgress(1, entry.size() > 0 ? entry.size() : 0);
        }
    }
    return true;
}

bool collectFileListRecursivelyImpl(const QDir& directory, QFileInfoList* files,
                                    QSet<QString>& visited)
{
    if (!directory.exists())
    {
        return false;
    }

    const QString canonical_path = directory.canonicalPath();
    if (canonical_path.isEmpty() || visited.contains(canonical_path))
    {
        return true;
    }
    visited.insert(canonical_path);

    QFileInfoList entries = directory.entryInfoList(
        QDir::AllDirs | QDir::NoDotAndDotDot | QDir::Hidden);
    for (const auto& entry : std::as_const(entries))
    {
        if (!collectFileListRecursivelyImpl(QDir(entry.filePath()), files,
                                            visited))
        {
            return false;
        }
    }

    entries = directory.entryInfoList(QDir::Files | QDir::Hidden);
    for (const auto& entry : std::as_const(entries))
    {
        files->append(entry);
    }
    return true;
}

QString normalizeSubdir(const QString& subdir)
{
    QString clean = QDir::cleanPath(subdir);
    if (clean == "."_L1 || clean == "/"_L1)
    {
        clean.clear();
    }
    while (clean.startsWith(u'/'))
    {
        clean.remove(0, 1);
    }
    while (clean.endsWith(u'/'))
    {
        clean.chop(1);
    }
    return clean;
}

bool isEmptyZipFile(const QString& path)
{
    QFile file(path);
    if (file.size() != 22 || !file.open(QIODevice::ReadOnly))
    {
        return false;
    }
    const QByteArray header = file.read(4);
    return header.size() == 4 && header[0] == 'P' && header[1] == 'K' &&
           header[2] == 5 && header[3] == 6;
}
}  // namespace

namespace MMCZip
{

ArchiveReader::~ArchiveReader() noexcept
{
    close();
}

ArchiveReader::ArchiveReader(ArchiveReader&& other) noexcept
    : m_archive(other.m_archive), m_entry(other.m_entry)
{
    other.m_archive = nullptr;
    other.m_entry = nullptr;
}

ArchiveReader& ArchiveReader::operator=(ArchiveReader&& other) noexcept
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

Result<> ArchiveReader::open(const QString& path, ReadMode mode)
{
    close();

    m_archive = archive_read_new();
    if (!m_archive)
    {
        return std::unexpected(u"Could not allocate archive reader"_s);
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
        return std::unexpected(err);
    }
    return {};
}

void ArchiveReader::close() noexcept
{
    if (m_archive)
    {
        archive_read_free(m_archive);
        m_archive = nullptr;
    }
    m_entry = nullptr;
}

ArchiveReader::StepStatus ArchiveReader::nextEntry(EntryInfo& info,
                                                   QString* error)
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
        info.m_mode = static_cast<uint32_t>(archive_entry_perm(m_entry));
        info.m_has_mode = true;
    }
    if (archive_entry_mtime_is_set(m_entry))
    {
        const qint64 secs = static_cast<qint64>(archive_entry_mtime(m_entry));
        const qint64 msec =
            static_cast<qint64>(archive_entry_mtime_nsec(m_entry)) / 1000000;
        info.m_modified = QDateTime::fromSecsSinceEpoch(secs).addMSecs(msec);
    }

    return StepStatus::Entry;
}

Result<QByteArray> ArchiveReader::readEntryData()
{
    if (!m_archive || !m_entry)
    {
        return std::unexpected(u"No active archive entry"_s);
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
            return std::unexpected(archiveErrorString(m_archive));
        }
        if (offset > data.size())
        {
            const qsizetype gap = static_cast<qsizetype>(offset - data.size());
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

Result<int64_t> ArchiveReader::extractEntryToFile(const QString& target,
                                                  TransferProgress* progress)
{
    if (!m_archive || !m_entry)
    {
        return std::unexpected(u"No active archive entry"_s);
    }

    FS::ensureFilePathExists(target);
    QFile out(target);
    if (!out.open(QIODevice::WriteOnly | QIODevice::Truncate))
    {
        return std::unexpected(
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
            return std::unexpected(archiveErrorString(m_archive));
        }
        if (offset > total_written)
        {
            if (!out.seek(offset))
            {
                out.close();
                QFile::remove(target);
                return std::unexpected(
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
                return std::unexpected(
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

bool ArchiveReader::skipEntry() noexcept
{
    if (!m_archive || !m_entry)
    {
        return true;
    }
    return archive_read_data_skip(m_archive) >= ARCHIVE_WARN;
}

int64_t ArchiveReader::compressedBytesRead() const noexcept
{
    if (!m_archive)
    {
        return 0;
    }
    const int64_t bytes =
        static_cast<int64_t>(archive_filter_bytes(m_archive, -1));
    return bytes > 0 ? bytes : 0;
}

bool canOpenArchive(const QString& archive)
{
    if (isEmptyZipFile(archive))
    {
        return true;
    }
    ArchiveReader reader;
    return reader.open(archive, ReadMode::ZipOnly).has_value();
}

Result<QStringList> listEntries(const QString& archive)
{
    if (isEmptyZipFile(archive))
    {
        return QStringList{};
    }

    ArchiveReader reader;
    if (auto res = reader.open(archive, ReadMode::ZipOnly); !res)
    {
        return std::unexpected(std::move(res).error());
    }

    QStringList entries;
    EntryInfo info;
    QString error;
    while (true)
    {
        const auto step = reader.nextEntry(info, &error);
        if (step == ArchiveReader::StepStatus::End)
        {
            break;
        }
        if (step == ArchiveReader::StepStatus::Error)
        {
            return std::unexpected(error);
        }
        entries.append(info.m_name);
        if (!reader.skipEntry())
        {
            return std::unexpected(u"Failed to skip archive entry"_s);
        }
    }
    return entries;
}

std::pair<QString, QString> findFolderOfFileInEntries(
    const QStringList& entries, const QSet<QString>& targets)
{
    int best_depth = std::numeric_limits<int>::max();
    QString best_folder;
    QString best_name;

    for (const QString& raw_entry : entries)
    {
        QString entry = raw_entry;
        entry.replace(u'\\', u'/');
        while (entry.startsWith(u'/'))
        {
            entry.remove(0, 1);
        }
        if (entry.isEmpty() || entry.endsWith(u'/'))
        {
            continue;
        }

        const qsizetype slash = entry.lastIndexOf(u'/');
        const QString file_name =
            slash < 0 ? entry : entry.mid(slash + 1);
        if (!targets.contains(file_name))
        {
            continue;
        }

        const QString folder = slash < 0 ? QString() : entry.left(slash + 1);
        const int depth = static_cast<int>(folder.count(u'/'));
        if (depth < best_depth)
        {
            best_depth = depth;
            best_folder = folder;
            best_name = file_name;
            if (best_depth == 0)
            {
                break;
            }
        }
    }

    return {best_folder, best_name};
}

bool compressDirFiles(const QString& archive, const QString& dir,
                      QFileInfoList files)
{
    return compressDirFiles(archive, dir, std::move(files), nullptr);
}

bool compressDirFiles(const QString& archive, const QString& dir,
                      QFileInfoList files,
                      std::shared_ptr<TransferProgress> progress)
{
    FS::ensureFilePathExists(archive);
    ZipWriter writer;
    if (!writer.open(archive))
    {
        QFile::remove(archive);
        return false;
    }

    const bool result =
        compressFilesIntoWriter(writer, dir, files, std::move(progress));

    if (!result || !writer.close())
    {
        writer.abortAndFree();
        QFile::remove(archive);
        return false;
    }

    return true;
}

bool createModdedJar(const QString& source, const QString& target,
                     const std::vector<Mod::Ptr>& mods)
{
    ZipWriter writer;
    if (!writer.open(target))
    {
        QFile::remove(target);
        qCCritical(lcFS) << "Failed to open the minecraft.jar for modding";
        return false;
    }

    QSet<QString> added_files;

    for (auto it = mods.crbegin(); it != mods.crend(); ++it)
    {
        const auto* mod = it->get();
        if (!mod->enabled())
        {
            continue;
        }
        if (mod->type() == ResourceType::ZIPFILE)
        {
            if (!mergeZipFiles(writer, mod->fileinfo(), added_files))
            {
                writer.abortAndFree();
                QFile::remove(target);
                qCCritical(lcFS) << "Failed to add" << mod->fileinfo().fileName()
                                 << "to the jar.";
                return false;
            }
        }
        else if (mod->type() == ResourceType::SINGLEFILE)
        {
            const auto file_info = mod->fileinfo();
            if (!added_files.contains(file_info.fileName()))
            {
                if (!writer.addDiskFile(file_info, file_info.fileName()))
                {
                    writer.abortAndFree();
                    QFile::remove(target);
                    qCCritical(lcFS)
                        << "Failed to add" << mod->fileinfo().fileName()
                        << "to the jar.";
                    return false;
                }
                added_files.insert(file_info.fileName());
            }
        }
        else if (mod->type() == ResourceType::FOLDER)
        {
            const auto file_info = mod->fileinfo();
            const QString what_to_zip = file_info.absoluteFilePath();
            QDir dir(what_to_zip);
            dir.cdUp();
            const QString parent_dir_path = dir.absolutePath();
            QFileInfoList found;
            collectFileListRecursively(what_to_zip, QString(), &found);

            const QDir parent_dir(parent_dir_path);
            QFileInfoList files;
            QStringList relative_paths;
            for (const auto& entry : std::as_const(found))
            {
                const QString relative_path =
                    parent_dir.relativeFilePath(entry.absoluteFilePath());
                if (!added_files.contains(relative_path))
                {
                    files.append(entry);
                    relative_paths.append(relative_path);
                }
            }

            if (!compressFilesIntoWriter(writer, parent_dir_path, files,
                                         nullptr))
            {
                writer.abortAndFree();
                QFile::remove(target);
                qCCritical(lcFS) << "Failed to add" << mod->fileinfo().fileName()
                                 << "to the jar.";
                return false;
            }
            for (const auto& relative_path : std::as_const(relative_paths))
            {
                added_files.insert(relative_path);
            }
            qCDebug(lcFS) << "Adding folder " << file_info.fileName()
                          << " from " << file_info.absoluteFilePath();
        }
        else
        {
            writer.abortAndFree();
            QFile::remove(target);
            qCCritical(lcFS) << "Failed to add unknown mod type"
                             << mod->fileinfo().fileName() << "to the jar.";
            return false;
        }
    }

    if (!mergeZipFiles(writer, QFileInfo(source), added_files, &isNotMetaInf))
    {
        writer.abortAndFree();
        QFile::remove(target);
        qCCritical(lcFS) << "Failed to insert minecraft.jar contents.";
        return false;
    }

    if (!writer.close())
    {
        writer.abortAndFree();
        QFile::remove(target);
        qCCritical(lcFS) << "Failed to finalize minecraft.jar!";
        return false;
    }
    return true;
}

std::optional<QStringList> extractDir(const QString& archive,
                                      const QString& dir)
{
    return extractDir(archive, QString(), dir, nullptr);
}

std::optional<QStringList> extractDir(
    const QString& archive, const QString& dir,
    std::shared_ptr<TransferProgress> progress)
{
    return extractDir(archive, QString(), dir, std::move(progress));
}

std::optional<QStringList> extractDir(const QString& archive,
                                      const QString& subdir, const QString& dir)
{
    return extractDir(archive, subdir, dir, nullptr);
}

std::optional<QStringList> extractDir(
    const QString& archive, const QString& subdir, const QString& dir,
    std::shared_ptr<TransferProgress> progress)
{
    if (isEmptyZipFile(archive))
    {
        return QStringList{};
    }

    qCDebug(lcFS) << "Extracting subdir" << subdir << "from" << archive << "to"
                  << dir;

    ArchiveReader reader;
    if (const auto open_res = reader.open(archive, ReadMode::ZipOnly);
        !open_res)
    {
        qCWarning(lcFS) << "Could not open archive for unzipping:" << archive
                        << "Error:" << open_res.error();
        return std::nullopt;
    }

    bool own_byte_bar = false;
    const int64_t archive_file_size = QFileInfo(archive).size();
    if (progress &&
        progress->bar_total.load(std::memory_order_relaxed) == 0 &&
        archive_file_size > 0)
    {
        progress->bar_is_bytes.store(true, std::memory_order_relaxed);
        progress->bar_total.store(archive_file_size, std::memory_order_relaxed);
        own_byte_bar = true;
    }

    const QString clean_subdir = normalizeSubdir(subdir);
    QStringList extracted;
    EntryInfo info;
    QString error;

    while (true)
    {
        const auto step = reader.nextEntry(info, &error);
        if (step == ArchiveReader::StepStatus::End)
        {
            break;
        }
        if (step == ArchiveReader::StepStatus::Error)
        {
            qCWarning(lcFS) << "Failed reading archive" << archive << ":"
                            << error;
            removeExtractedFiles(extracted);
            return std::nullopt;
        }

        if (!FS::isSafeRelativePath(info.m_name))
        {
            qCDebug(lcFS)
                << "extractDir: Skipping file that tries to place itself in "
                   "an absolute location or in a parent directory:"
                << info.m_name;
            if (!reader.skipEntry())
            {
                removeExtractedFiles(extracted);
                return std::nullopt;
            }
            continue;
        }

        QString normalized_raw = info.m_name;
        normalized_raw.replace(u'\\', u'/');
        const bool is_dir_entry = info.m_is_directory;
        const QString clean_name = QDir::cleanPath(normalized_raw);

        QString name;
        if (clean_subdir.isEmpty())
        {
            name = (clean_name == "."_L1) ? QString() : clean_name;
        }
        else if (clean_name == clean_subdir)
        {
            name.clear();
        }
        else if (clean_name.startsWith(clean_subdir + u'/'))
        {
            name = clean_name.mid(clean_subdir.size() + 1);
        }
        else
        {
            if (!reader.skipEntry())
            {
                removeExtractedFiles(extracted);
                return std::nullopt;
            }
            continue;
        }

        if (is_dir_entry && !name.isEmpty() && !name.endsWith(u'/'))
        {
            name.append(u'/');
        }
        const QString original_name = name;

        const auto resolved =
            FS::resolvePathInside(dir, name, is_dir_entry || name.isEmpty());
        if (!resolved)
        {
            qCDebug(lcFS) << "extractDir: Skipping file that tries to place "
                             "itself outside of the target directory:"
                          << original_name;
            if (!reader.skipEntry())
            {
                removeExtractedFiles(extracted);
                return std::nullopt;
            }
            continue;
        }

        // Symbolic and hard links inside ZIPs could point anywhere, and later
        // entries would be written through them.
        if (info.m_is_symlink || info.m_is_hardlink)
        {
            qCDebug(lcFS) << "extractDir: Skipping link" << original_name;
            if (!reader.skipEntry())
            {
                removeExtractedFiles(extracted);
                return std::nullopt;
            }
            continue;
        }

        QString absolute_file_path = *resolved;
        if (is_dir_entry || name.isEmpty())
        {
            if (!absolute_file_path.endsWith(u'/'))
            {
                absolute_file_path.append(u'/');
            }
            if (!FS::ensureFolderPathExists(absolute_file_path))
            {
                qCWarning(lcFS)
                    << "Failed to create directory" << absolute_file_path;
                removeExtractedFiles(extracted);
                return std::nullopt;
            }
            if (!reader.skipEntry())
            {
                removeExtractedFiles(extracted);
                return std::nullopt;
            }
            extracted.append(absolute_file_path);
        }
        else
        {
            const auto write_res =
                reader.extractEntryToFile(absolute_file_path, progress.get());
            if (!write_res)
            {
                qCWarning(lcFS)
                    << "Failed to extract file" << original_name << "to"
                    << absolute_file_path << ":" << write_res.error();
                removeExtractedFiles(extracted);
                return std::nullopt;
            }
            extracted.append(absolute_file_path);
            QFile::setPermissions(absolute_file_path,
                                  QFileDevice::Permission::ReadUser |
                                      QFileDevice::Permission::WriteUser |
                                      QFileDevice::Permission::ExeUser);
        }

        if (progress)
        {
            progress->done_items.fetch_add(1, std::memory_order_relaxed);
            if (own_byte_bar)
            {
                progress->bar_current.store(reader.compressedBytesRead(),
                                            std::memory_order_relaxed);
            }
        }

        qCDebug(lcFS) << "Extracted file" << original_name << "to"
                      << absolute_file_path;
    }

    if (progress && own_byte_bar)
    {
        progress->bar_current.store(archive_file_size,
                                    std::memory_order_relaxed);
    }

    return extracted;
}

bool extractFile(const QString& archive, const QString& file,
                 const QString& target)
{
    ArchiveReader reader;
    if (const auto open_res = reader.open(archive, ReadMode::ZipOnly);
        !open_res)
    {
        qCWarning(lcFS) << "Could not open archive for unzipping:" << archive
                        << "Error:" << open_res.error();
        return false;
    }

    QString wanted = file;
    wanted.replace(u'\\', u'/');
    while (wanted.startsWith(u'/'))
    {
        wanted.remove(0, 1);
    }

    EntryInfo info;
    QString error;
    while (true)
    {
        const auto step = reader.nextEntry(info, &error);
        if (step != ArchiveReader::StepStatus::Entry)
        {
            return false;
        }
        QString candidate = info.m_name;
        candidate.replace(u'\\', u'/');
        while (candidate.startsWith(u'/'))
        {
            candidate.remove(0, 1);
        }
        if (candidate == wanted)
        {
            if (info.m_is_directory || info.m_is_symlink || info.m_is_hardlink)
            {
                return false;
            }
            return reader.extractEntryToFile(target).has_value();
        }
        if (!reader.skipEntry())
        {
            return false;
        }
    }
}

std::optional<QByteArray> readFile(const QString& archive, const QString& file)
{
    const QByteArray wanted = file.toUtf8();
    auto files = readFiles(archive, {QByteArrayView(wanted)});
    if (!files)
    {
        return std::nullopt;
    }
    auto it = files->find(wanted);
    if (it == files->end())
    {
        return std::nullopt;
    }
    return std::move(it.value());
}

Result<QHash<QByteArray, QByteArray>> readFiles(
    const QString& archive, std::initializer_list<QByteArrayView> files)
{
    ArchiveReader reader;
    if (auto open_res = reader.open(archive, ReadMode::ZipOnly); !open_res)
    {
        return std::unexpected(std::move(open_res).error());
    }

    QHash<QByteArray, QByteArray> results;
    if (files.size() == 0)
    {
        return results;
    }

    qsizetype remaining = static_cast<qsizetype>(files.size());
    EntryInfo info;
    QString error;
    while (remaining > 0)
    {
        const auto step = reader.nextEntry(info, &error);
        if (step == ArchiveReader::StepStatus::End)
        {
            break;
        }
        if (step == ArchiveReader::StepStatus::Error)
        {
            return std::unexpected(error);
        }

        const QByteArray entry_utf8 = info.m_name.toUtf8();
        const QByteArrayView entry_view(entry_utf8);
        bool matched = false;
        for (const QByteArrayView target : files)
        {
            if (entry_view != target)
            {
                continue;
            }
            const QByteArray key = target.toByteArray();
            if (!results.contains(key))
            {
                if (auto data = reader.readEntryData())
                {
                    results.insert(key, std::move(*data));
                    --remaining;
                }
                matched = true;
            }
            break;
        }

        if (!matched && !reader.skipEntry())
        {
            break;
        }
    }

    return results;
}

bool collectFileListRecursively(const QString& root, const QString& subdir,
                                QFileInfoList* files)
{
    const QDir root_directory(root);
    if (!root_directory.exists())
    {
        return false;
    }

    const QDir directory = subdir.isEmpty() ? root_directory : QDir(subdir);

    QSet<QString> visited_canonical_dirs;
    return collectFileListRecursivelyImpl(directory, files,
                                          visited_canonical_dirs);
}

}  // namespace MMCZip
