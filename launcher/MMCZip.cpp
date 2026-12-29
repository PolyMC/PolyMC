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
#include "ArchiveReader.h"
#include "FileSystem.h"
#include "Logging.h"
#include "minecraft/mod/Resource.h"
#include "tasks/TransferProgress.h"

#include <QDebug>
#include <QDir>
#include <QFile>
#include <QFileDevice>
#include <QIODevice>

#include <limits>
#include <utility>

using namespace Qt::StringLiterals;

namespace
{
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

bool isNotMetaInf(const QString& key)
{
    return !key.contains("META-INF"_L1);
}

Result<> mergeZipFiles(Archive::ZipWriter& writer, const QFileInfo& from,
                       QSet<QString>& contained,
                       MMCZip::FilterFunction filter = nullptr)
{
    Archive::Reader reader;
    if (auto open_res = reader.open(from.filePath(), Archive::ReadMode::ZipOnly);
        !open_res)
    {
        return Unexpected(u"Failed to open %1: %2"_s.arg(
            from.filePath(), open_res.error()));
    }

    while (true)
    {
        auto next_res = reader.nextEntry();
        if (!next_res)
        {
            return Unexpected(u"Failed reading %1: %2"_s.arg(
                from.filePath(), next_res.error()));
        }
        if (!next_res.value())
        {
            break;
        }
        const Archive::EntryInfo& info = *next_res.value();

        if (info.m_is_symlink || info.m_is_hardlink)
        {
            if (auto skip_res = reader.skipEntry(); !skip_res)
            {
                return skip_res;
            }
            continue;
        }

        if (filter && !filter(info.m_name))
        {
            qCDebug(lcFS) << "Skipping file " << info.m_name << " from "
                          << from.fileName() << " - filtered";
            if (auto skip_res = reader.skipEntry(); !skip_res)
            {
                return skip_res;
            }
            continue;
        }
        if (contained.contains(info.m_name))
        {
            qCDebug(lcFS) << "Skipping already contained file " << info.m_name
                          << " from " << from.fileName();
            if (auto skip_res = reader.skipEntry(); !skip_res)
            {
                return skip_res;
            }
            continue;
        }
        contained.insert(info.m_name);

        if (auto add_res = writer.addEntryFromReader(reader, info); !add_res)
        {
            return add_res;
        }
    }
    return {};
}

Result<> compressFilesIntoWriter(Archive::ZipWriter& writer, const QString& dir,
                                 const QFileInfoList& files,
                                 std::shared_ptr<TransferProgress> progress)
{
    const QDir directory(dir);
    if (!directory.exists())
    {
        return Unexpected(u"Directory does not exist: "_s + dir);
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
        if (auto add_res = writer.addDiskFile(entry, relative_path); !add_res)
        {
            return add_res;
        }
        if (progress)
        {
            progress->addProgress(1, entry.size() > 0 ? entry.size() : 0);
        }
    }
    return {};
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

bool canOpenArchive(const QString& archive)
{
    if (isEmptyZipFile(archive))
    {
        return true;
    }
    Archive::Reader reader;
    return reader.open(archive, Archive::ReadMode::ZipOnly).hasValue();
}

Result<QStringList> listEntries(const QString& archive)
{
    if (isEmptyZipFile(archive))
    {
        return QStringList{};
    }

    Archive::Reader reader;
    if (auto res = reader.open(archive, Archive::ReadMode::ZipOnly); !res)
    {
        return Unexpected(std::move(res).error());
    }

    QStringList entries;
    while (true)
    {
        auto next_res = reader.nextEntry();
        if (!next_res)
        {
            return Unexpected(std::move(next_res).error());
        }
        if (!next_res.value())
        {
            break;
        }
        entries.append(next_res.value()->m_name);
        if (auto skip_res = reader.skipEntry(); !skip_res)
        {
            return Unexpected(std::move(skip_res).error());
        }
    }
    return entries;
}

Result<> compressDirFiles(const QString& archive, const QString& dir,
                          QFileInfoList files)
{
    return compressDirFiles(archive, dir, std::move(files), nullptr);
}

Result<> compressDirFiles(const QString& archive, const QString& dir,
                          QFileInfoList files,
                          std::shared_ptr<TransferProgress> progress)
{
    FS::ensureFilePathExists(archive);
    Archive::ZipWriter writer;
    if (auto open_res = writer.open(archive); !open_res)
    {
        QFile::remove(archive);
        return open_res;
    }

    if (auto write_res =
            compressFilesIntoWriter(writer, dir, files, std::move(progress));
        !write_res)
    {
        writer.abortAndFree();
        QFile::remove(archive);
        return write_res;
    }

    if (auto close_res = writer.close(); !close_res)
    {
        writer.abortAndFree();
        QFile::remove(archive);
        return close_res;
    }

    return {};
}

Result<> createModdedJar(const QString& source, const QString& target,
                         const std::vector<Mod::Ptr>& mods)
{
    Archive::ZipWriter writer;
    if (auto open_res = writer.open(target); !open_res)
    {
        QFile::remove(target);
        return Unexpected(
            u"Failed to open minecraft.jar for modding: "_s + open_res.error());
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
            if (auto merge_res =
                    mergeZipFiles(writer, mod->fileinfo(), added_files);
                !merge_res)
            {
                writer.abortAndFree();
                QFile::remove(target);
                return Unexpected(u"Failed to add %1 to the jar: %2"_s.arg(
                    mod->fileinfo().fileName(), merge_res.error()));
            }
        }
        else if (mod->type() == ResourceType::SINGLEFILE)
        {
            const auto file_info = mod->fileinfo();
            if (!added_files.contains(file_info.fileName()))
            {
                if (auto add_res =
                        writer.addDiskFile(file_info, file_info.fileName());
                    !add_res)
                {
                    writer.abortAndFree();
                    QFile::remove(target);
                    return Unexpected(u"Failed to add %1 to the jar: %2"_s.arg(
                        mod->fileinfo().fileName(), add_res.error()));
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
            auto found_res = collectFileListRecursively(what_to_zip);
            if (!found_res)
            {
                writer.abortAndFree();
                QFile::remove(target);
                return Unexpected(u"Failed to add %1 to the jar: %2"_s.arg(
                    mod->fileinfo().fileName(), found_res.error()));
            }
            const QFileInfoList& found = found_res.value();

            const QDir parent_dir(parent_dir_path);
            QFileInfoList files;
            QStringList relative_paths;
            for (const auto& entry : found)
            {
                const QString relative_path =
                    parent_dir.relativeFilePath(entry.absoluteFilePath());
                if (!added_files.contains(relative_path))
                {
                    files.append(entry);
                    relative_paths.append(relative_path);
                }
            }

            if (auto compress_res = compressFilesIntoWriter(
                    writer, parent_dir_path, files, nullptr);
                !compress_res)
            {
                writer.abortAndFree();
                QFile::remove(target);
                return Unexpected(u"Failed to add %1 to the jar: %2"_s.arg(
                    mod->fileinfo().fileName(), compress_res.error()));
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
            return Unexpected(
                u"Failed to add unknown mod type %1 to the jar."_s.arg(
                    mod->fileinfo().fileName()));
        }
    }

    if (auto merge_res =
            mergeZipFiles(writer, QFileInfo(source), added_files, &isNotMetaInf);
        !merge_res)
    {
        writer.abortAndFree();
        QFile::remove(target);
        return Unexpected(u"Failed to insert minecraft.jar contents: "_s +
                          merge_res.error());
    }

    if (auto close_res = writer.close(); !close_res)
    {
        writer.abortAndFree();
        QFile::remove(target);
        return Unexpected(u"Failed to finalize minecraft.jar: "_s +
                          close_res.error());
    }
    return {};
}

Result<QStringList> extractDir(const QString& archive, const QString& dir)
{
    return extractDir(archive, QString(), dir, nullptr);
}

Result<QStringList> extractDir(const QString& archive, const QString& dir,
                               std::shared_ptr<TransferProgress> progress)
{
    return extractDir(archive, QString(), dir, std::move(progress));
}

Result<QStringList> extractDir(const QString& archive, const QString& subdir,
                               const QString& dir)
{
    return extractDir(archive, subdir, dir, nullptr);
}

Result<> extractDirImpl(const QString& archive, const QString& subdir,
                        const QString& dir,
                        std::shared_ptr<TransferProgress> progress,
                        QStringList* extracted)
{
    if (isEmptyZipFile(archive))
    {
        return {};
    }

    qCDebug(lcFS) << "Extracting subdir" << subdir << "from" << archive << "to"
                  << dir;

    Archive::Reader reader;
    if (auto open_res = reader.open(archive, Archive::ReadMode::ZipOnly);
        !open_res)
    {
        return Unexpected(u"Could not open archive %1 for unzipping: %2"_s.arg(
            archive, open_res.error()));
    }

    bool own_byte_bar = false;
    const int64_t archive_file_size = QFileInfo(archive).size();
    if (progress && progress->bar_total.load(std::memory_order_relaxed) == 0 &&
        archive_file_size > 0)
    {
        progress->bar_is_bytes.store(true, std::memory_order_relaxed);
        progress->bar_total.store(archive_file_size, std::memory_order_relaxed);
        own_byte_bar = true;
    }

    const QString clean_subdir = normalizeSubdir(subdir);
    int64_t extracted_count = 0;

    while (true)
    {
        auto next_res = reader.nextEntry();
        if (!next_res)
        {
            if (extracted)
            {
                removeExtractedFiles(*extracted);
            }
            return Unexpected(u"Failed reading archive %1: %2"_s.arg(
                archive, next_res.error()));
        }
        if (!next_res.value())
        {
            break;
        }
        const Archive::EntryInfo& info = *next_res.value();

        if (!FS::isSafeRelativePath(info.m_name))
        {
            qCDebug(lcFS)
                << "extractDir: Skipping file that tries to place itself in "
                   "an absolute location or in a parent directory:"
                << info.m_name;
            if (auto skip_res = reader.skipEntry(); !skip_res)
            {
                if (extracted)
                {
                    removeExtractedFiles(*extracted);
                }
                return skip_res;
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
        else if (clean_name.size() > clean_subdir.size() &&
                 clean_name.startsWith(clean_subdir) &&
                 clean_name[clean_subdir.size()] == u'/')
        {
            name = clean_name.sliced(clean_subdir.size() + 1);
        }
        else
        {
            if (auto skip_res = reader.skipEntry(); !skip_res)
            {
                if (extracted)
                {
                    removeExtractedFiles(*extracted);
                }
                return skip_res;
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
            if (auto skip_res = reader.skipEntry(); !skip_res)
            {
                if (extracted)
                {
                    removeExtractedFiles(*extracted);
                }
                return skip_res;
            }
            continue;
        }

        // Symbolic and hard links inside ZIPs could point anywhere, and later
        // entries would be written through them.
        if (info.m_is_symlink || info.m_is_hardlink)
        {
            qCDebug(lcFS) << "extractDir: Skipping link" << original_name;
            if (auto skip_res = reader.skipEntry(); !skip_res)
            {
                if (extracted)
                {
                    removeExtractedFiles(*extracted);
                }
                return skip_res;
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
                if (extracted)
                {
                    removeExtractedFiles(*extracted);
                }
                return Unexpected(u"Failed to create directory "_s +
                                  absolute_file_path);
            }
            if (auto skip_res = reader.skipEntry(); !skip_res)
            {
                if (extracted)
                {
                    removeExtractedFiles(*extracted);
                }
                return skip_res;
            }
            if (extracted)
            {
                extracted->append(absolute_file_path);
            }
        }
        else
        {
            if (auto write_res = reader.extractEntryToFile(absolute_file_path,
                                                           progress.get());
                !write_res)
            {
                if (extracted)
                {
                    removeExtractedFiles(*extracted);
                }
                return Unexpected(u"Failed to extract %1 to %2: %3"_s.arg(
                    original_name, absolute_file_path, write_res.error()));
            }
            if (extracted)
            {
                extracted->append(absolute_file_path);
            }
            QFile::setPermissions(absolute_file_path,
                                  QFileDevice::Permission::ReadUser |
                                      QFileDevice::Permission::WriteUser |
                                      QFileDevice::Permission::ExeUser);
        }

        ++extracted_count;
        if (progress)
        {
            progress->done_items.fetch_add(1, std::memory_order_relaxed);
            if (own_byte_bar)
            {
                progress->bar_current.store(reader.compressedBytesRead(),
                                            std::memory_order_relaxed);
            }
        }
    }

    if (progress && own_byte_bar)
    {
        progress->bar_current.store(archive_file_size,
                                    std::memory_order_relaxed);
    }

    qCDebug(lcFS) << "Extracted" << extracted_count << "entries from" << archive
                  << "to" << dir;
    return {};
}

Result<QStringList> extractDir(const QString& archive, const QString& subdir,
                               const QString& dir,
                               std::shared_ptr<TransferProgress> progress)
{
    QStringList extracted;
    if (auto res =
            extractDirImpl(archive, subdir, dir, std::move(progress), &extracted);
        !res)
    {
        return Unexpected(std::move(res).error());
    }
    return extracted;
}

Result<> extractDirToStaging(const QString& archive, const QString& dir,
                             std::shared_ptr<TransferProgress> progress)
{
    return extractDirImpl(archive, QString(), dir, std::move(progress),
                          nullptr);
}

Result<> extractDirToStaging(const QString& archive, const QString& subdir,
                             const QString& dir,
                             std::shared_ptr<TransferProgress> progress)
{
    return extractDirImpl(archive, subdir, dir, std::move(progress), nullptr);
}

Result<> extractFile(const QString& archive, QStringView file,
                     const QString& target)
{
    Archive::Reader reader;
    if (auto open_res = reader.open(archive, Archive::ReadMode::ZipOnly);
        !open_res)
    {
        return Unexpected(u"Could not open archive %1 for unzipping: %2"_s.arg(
            archive, open_res.error()));
    }

    QString wanted_storage;
    QStringView wanted;
    if (file.contains(u'\\'))
    {
        wanted_storage = file.toString();
        wanted_storage.replace(u'\\', u'/');
        wanted = wanted_storage;
    }
    else
    {
        wanted = file;
    }
    while (wanted.startsWith(u'/'))
    {
        wanted = wanted.sliced(1);
    }

    while (true)
    {
        auto next_res = reader.nextEntry();
        if (!next_res)
        {
            return Unexpected(u"Failed reading archive %1: %2"_s.arg(
                archive, next_res.error()));
        }
        if (!next_res.value())
        {
            return Unexpected(u"Entry %1 was not found in archive %2"_s.arg(
                file.toString(), archive));
        }
        const Archive::EntryInfo& info = *next_res.value();

        QString candidate_storage;
        QStringView candidate;
        if (info.m_name.contains(u'\\'))
        {
            candidate_storage = info.m_name;
            candidate_storage.replace(u'\\', u'/');
            candidate = candidate_storage;
        }
        else
        {
            candidate = info.m_name;
        }
        while (candidate.startsWith(u'/'))
        {
            candidate = candidate.sliced(1);
        }
        if (candidate == wanted)
        {
            if (info.m_is_directory || info.m_is_symlink || info.m_is_hardlink)
            {
                return Unexpected(u"Archive entry %1 is not a regular file"_s.arg(
                    info.m_name));
            }
            if (auto write_res = reader.extractEntryToFile(target); !write_res)
            {
                return Unexpected(std::move(write_res).error());
            }
            return {};
        }
        if (auto skip_res = reader.skipEntry(); !skip_res)
        {
            return skip_res;
        }
    }
}

std::optional<QByteArray> readFile(const QString& archive, QStringView file)
{
    const QByteArray wanted = file.toUtf8();
    auto files = readFiles(archive, {QByteArrayView(wanted)});
    if (!files)
    {
        return std::nullopt;
    }
    auto it = files.value().find(wanted);
    if (it == files.value().end())
    {
        return std::nullopt;
    }
    return std::move(it.value());
}

Result<QHash<QByteArray, QByteArray>> readFiles(
    const QString& archive, std::initializer_list<QByteArrayView> files)
{
    Archive::Reader reader;
    if (auto open_res = reader.open(archive, Archive::ReadMode::ZipOnly);
        !open_res)
    {
        return Unexpected(std::move(open_res).error());
    }

    QHash<QByteArray, QByteArray> results;
    if (files.size() == 0)
    {
        return results;
    }

    qsizetype remaining = static_cast<qsizetype>(files.size());
    while (remaining > 0)
    {
        auto next_res = reader.nextEntry();
        if (!next_res)
        {
            return Unexpected(std::move(next_res).error());
        }
        if (!next_res.value())
        {
            break;
        }
        const Archive::EntryInfo& info = *next_res.value();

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
                    results.insert(key, std::move(data).value());
                    --remaining;
                }
                matched = true;
            }
            break;
        }

        if (!matched)
        {
            if (auto skip_res = reader.skipEntry(); !skip_res)
            {
                break;
            }
        }
    }

    return results;
}

Result<QFileInfoList> collectFileListRecursively(const QString& root,
                                                 const QString& subdir)
{
    const QDir root_directory(root);
    if (!root_directory.exists())
    {
        return Unexpected(u"Directory does not exist: "_s + root);
    }

    const QDir directory = subdir.isEmpty() ? root_directory : QDir(subdir);
    QFileInfoList files;
    QSet<QString> visited_canonical_dirs;
    if (!collectFileListRecursivelyImpl(directory, &files,
                                        visited_canonical_dirs))
    {
        return Unexpected(u"Failed to traverse directory: "_s +
                          directory.path());
    }
    return files;
}

}  // namespace MMCZip
