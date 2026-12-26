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

#include <quazip/quazip.h>
#include "Logging.h"
#include <quazip/quazipdir.h>
#include <quazip/quazipfile.h>
#include <quazip/quazipfileinfo.h>
#include <quazip/quazipnewinfo.h>
#include <quazip/JlCompress.h>
#include <zlib.h>
#include "MMCZip.h"
#include "FileSystem.h"
#include "minecraft/mod/Resource.h"
#include "tasks/TransferProgress.h"

#include <QDebug>
#include <QDir>
#include <QFile>
#include <QFileDevice>
#include <QIODevice>
#include <deque>

using namespace Qt::StringLiterals;

// ours
bool MMCZip::mergeZipFiles(QuaZip* into, QFileInfo from,
                           QSet<QString>& contained, FilterFunction filter)
{
    QuaZip mod_zip(from.filePath());
    if (!mod_zip.open(QuaZip::mdUnzip))
    {
        qCCritical(lcFS) << "Failed to open" << from.filePath();
        return false;
    }

    QuaZipFile file_inside_mod(&mod_zip);
    QuaZipFile output_file(into);
    for (bool more = mod_zip.goToFirstFile(); more;
         more = mod_zip.goToNextFile())
    {
        const QString filename = mod_zip.getCurrentFileName();
        if (filter && !filter(filename))
        {
            qCDebug(lcFS) << "Skipping file " << filename << " from "
                          << from.fileName() << " - filtered";
            continue;
        }
        if (contained.contains(filename))
        {
            qCDebug(lcFS) << "Skipping already contained file " << filename
                          << " from " << from.fileName();
            continue;
        }
        contained.insert(filename);

        QuaZipFileInfo64 info_in;
        int method = 0;
        int level = 0;
        if (!mod_zip.getCurrentFileInfo(&info_in) ||
            !file_inside_mod.open(QIODevice::ReadOnly, &method, &level, true))
        {
            qCCritical(lcFS) << "Failed to open " << filename << " from "
                             << from.fileName();
            return false;
        }

        QuaZipNewInfo info_out(file_inside_mod.getActualFileName());
        info_out.uncompressedSize =
            static_cast<ulong>(info_in.uncompressedSize);

        if (!output_file.open(QIODevice::WriteOnly, info_out, nullptr,
                              info_in.crc, method,
                              method == Z_DEFLATED ? level : 0, true))
        {
            qCCritical(lcFS) << "Failed to open " << filename << " in the jar";
            file_inside_mod.close();
            return false;
        }
        if (!JlCompress::copyData(file_inside_mod, output_file))
        {
            output_file.close();
            file_inside_mod.close();
            qCCritical(lcFS) << "Failed to copy data of " << filename
                             << " into the jar";
            return false;
        }
        output_file.close();
        file_inside_mod.close();
    }
    return true;
}

bool MMCZip::compressDirFiles(QuaZip* zip, const QString& dir,
                              QFileInfoList files)
{
    return compressDirFiles(zip, dir, std::move(files), nullptr);
}

bool MMCZip::compressDirFiles(QuaZip* zip, const QString& dir,
                              QFileInfoList files,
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
        for (const auto& entry : std::as_const(files))
        {
            if (entry.size() > 0)
            {
                total_bytes += entry.size();
            }
        }
        progress->total_items.store(files.size(), std::memory_order_relaxed);
        progress->total_bytes.store(total_bytes, std::memory_order_relaxed);
    }

    for (const auto& entry : std::as_const(files))
    {
        const QString relative_path =
            directory.relativeFilePath(entry.absoluteFilePath());
        if (!JlCompress::compressFile(zip, entry.absoluteFilePath(),
                                      relative_path))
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

bool MMCZip::compressDirFiles(const QString& archive, const QString& dir,
                              QFileInfoList files)
{
    return compressDirFiles(archive, dir, std::move(files), nullptr);
}

bool MMCZip::compressDirFiles(const QString& archive, const QString& dir,
                              QFileInfoList files,
                              std::shared_ptr<TransferProgress> progress)
{
    QuaZip zip(archive);
    FS::ensureFilePathExists(archive);
    if (!zip.open(QuaZip::mdCreate))
    {
        QFile::remove(archive);
        return false;
    }

    const bool result =
        compressDirFiles(&zip, dir, std::move(files), std::move(progress));

    zip.close();
    if (!result || zip.getZipError() != 0)
    {
        QFile::remove(archive);
        return false;
    }

    return true;
}

// ours
namespace
{
bool isNotMetaInf(const QString& key)
{
    return !key.contains(u"META-INF"_s);
}
}  // namespace

bool MMCZip::createModdedJar(const QString& source, const QString& target,
                             const std::vector<Mod::Ptr>& mods)
{
    QuaZip output_zip(target);
    if (!output_zip.open(QuaZip::mdCreate))
    {
        QFile::remove(target);
        qCCritical(lcFS) << "Failed to open the minecraft.jar for modding";
        return false;
    }
    // Files already added to the jar.
    // These files will be skipped.
    QSet<QString> added_files;

    // Modify the jar
    // This needs to be done in reverse-order to ensure we respect the loading
    // order of components
    for (auto it = mods.crbegin(); it != mods.crend(); ++it)
    {
        const auto* mod = it->get();
        // do not merge disabled mods.
        if (!mod->enabled())
        {
            continue;
        }
        if (mod->type() == ResourceType::ZIPFILE)
        {
            if (!mergeZipFiles(&output_zip, mod->fileinfo(), added_files))
            {
                output_zip.close();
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
                if (!JlCompress::compressFile(&output_zip,
                                              file_info.absoluteFilePath(),
                                              file_info.fileName()))
                {
                    output_zip.close();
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
            MMCZip::collectFileListRecursively(what_to_zip, QString(), &found);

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

            if (!MMCZip::compressDirFiles(&output_zip, parent_dir_path, files))
            {
                output_zip.close();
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
            // Make sure we do not continue launching when something is missing
            // or undefined...
            output_zip.close();
            QFile::remove(target);
            qCCritical(lcFS) << "Failed to add unknown mod type"
                             << mod->fileinfo().fileName() << "to the jar.";
            return false;
        }
    }

    if (!mergeZipFiles(&output_zip, QFileInfo(source), added_files,
                       &isNotMetaInf))
    {
        output_zip.close();
        QFile::remove(target);
        qCCritical(lcFS) << "Failed to insert minecraft.jar contents.";
        return false;
    }

    // Recompress the jar
    output_zip.close();
    if (output_zip.getZipError() != 0)
    {
        QFile::remove(target);
        qCCritical(lcFS) << "Failed to finalize minecraft.jar!";
        return false;
    }
    return true;
}

// ours
std::pair<QString, QString> MMCZip::findFolderOfFileInZip(
    QuaZip* zip, QSet<const QString> what, const QString& root)
{
    std::deque<QString> paths_to_traverse;
    paths_to_traverse.push_back(root);
    while (!paths_to_traverse.empty())
    {
        const QString current_path = paths_to_traverse.front();
        paths_to_traverse.pop_front();
        const QuaZipDir root_dir(zip, current_path);

        for (const auto& file_name : root_dir.entryList(QDir::Files))
        {
            if (what.contains(file_name))
            {
                return {current_path, file_name};
            }
        }
        for (const auto& file_name : root_dir.entryList(QDir::Dirs))
        {
            paths_to_traverse.push_back(root_dir.path() + file_name);
        }
    }
    return {QString(), QString()};
}

// ours
bool MMCZip::findFilesInZip(QuaZip* zip, const QString& what,
                            QStringList& result, const QString& root)
{
    const QuaZipDir root_dir(zip, root);
    for (const auto& file_name : root_dir.entryList(QDir::Files))
    {
        if (file_name == what)
        {
            result.append(root);
            return true;
        }
    }
    for (const auto& file_name : root_dir.entryList(QDir::Dirs))
    {
        findFilesInZip(zip, what, result, root + file_name);
    }
    return !result.isEmpty();
}

// ours
std::optional<QStringList> MMCZip::extractSubDir(QuaZip* zip,
                                                 const QString& subdir,
                                                 const QString& target)
{
    return extractSubDir(zip, subdir, target, nullptr);
}

std::optional<QStringList> MMCZip::extractSubDir(
    QuaZip* zip, const QString& subdir, const QString& target,
    std::shared_ptr<TransferProgress> progress)
{
    QStringList extracted;

    qCDebug(lcFS) << "Extracting subdir" << subdir << "from" << zip->getZipName()
                  << "to" << target;
    const auto entry_count = zip->getEntriesCount();
    if (entry_count < 0)
    {
        qCWarning(lcFS) << "Failed to enumerate files in archive";
        return std::nullopt;
    }
    else if (entry_count == 0)
    {
        qCDebug(lcFS) << "Extracting empty archives seems odd...";
        return extracted;
    }
    else if (!zip->goToFirstFile())
    {
        qCWarning(lcFS) << "Failed to seek to first file in zip";
        return std::nullopt;
    }

    if (progress)
    {
        progress->total_items.fetch_add(entry_count, std::memory_order_relaxed);
    }

    QString clean_subdir = QDir::cleanPath(subdir);
    if (clean_subdir == "."_L1 || clean_subdir == "/"_L1)
    {
        clean_subdir.clear();
    }
    while (clean_subdir.startsWith(u'/'))
    {
        clean_subdir.remove(0, 1);
    }
    while (clean_subdir.endsWith(u'/'))
    {
        clean_subdir.chop(1);
    }

    do
    {
        const QString raw_name = zip->getCurrentFileName();
        if (!FS::isSafeRelativePath(raw_name))
        {
            qCDebug(lcFS)
                << "extractSubDir: Skipping file that tries to place itself in "
                   "an absolute location or in a parent directory.";
            if (progress)
            {
                progress->addProgress(1, 0);
            }
            continue;
        }
        QString normalized_raw = raw_name;
        normalized_raw.replace(u'\\', u'/');
        const bool is_dir_entry = normalized_raw.endsWith(u'/');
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
            if (progress)
            {
                progress->addProgress(1, 0);
            }
            continue;
        }

        if (is_dir_entry && !name.isEmpty() && !name.endsWith(u'/'))
        {
            name.append(u'/');
        }
        const QString original_name = name;

        // Verify the resolved canonical path stays inside target even if
        // subdirectories already exist as symlinks.
        const auto resolved = FS::resolvePathInside(
            target, name, is_dir_entry || name.isEmpty());
        if (!resolved)
        {
            qCDebug(lcFS) << "extractSubDir: Skipping file that tries to place "
                             "itself outside of the target directory:"
                          << original_name;
            if (progress)
            {
                progress->addProgress(1, 0);
            }
            continue;
        }

        // Symbolic links could point anywhere, and later entries would be
        // written through them
        QuaZipFileInfo64 info;
        if (!zip->getCurrentFileInfo(&info))
        {
            qCWarning(lcFS) << "extractSubDir: Failed to get file info for"
                            << original_name;
            JlCompress::removeFile(extracted);
            return std::nullopt;
        }
        if (info.isSymbolicLink())
        {
            qCDebug(lcFS) << "extractSubDir: Skipping symbolic link"
                          << original_name;
            if (progress)
            {
                progress->addProgress(1, 0);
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
        }
        else
        {
            FS::ensureFilePathExists(absolute_file_path);
        }

        if (!JlCompress::extractFile(zip, u""_s, absolute_file_path))
        {
            qCWarning(lcFS) << "Failed to extract file" << original_name
                            << "to" << absolute_file_path;
            JlCompress::removeFile(extracted);
            return std::nullopt;
        }

        extracted.append(absolute_file_path);
        QFile::setPermissions(absolute_file_path,
                              QFileDevice::Permission::ReadUser |
                                  QFileDevice::Permission::WriteUser |
                                  QFileDevice::Permission::ExeUser);

        if (progress)
        {
            const int64_t bytes =
                is_dir_entry ? 0 : static_cast<int64_t>(info.uncompressedSize);
            progress->addProgress(1, bytes);
        }

        qCDebug(lcFS) << "Extracted file" << original_name << "to"
                      << absolute_file_path;
    } while (zip->goToNextFile());
    return extracted;
}

// ours
bool MMCZip::extractRelFile(QuaZip* zip, const QString& file,
                            const QString& target)
{
    return JlCompress::extractFile(zip, file, target);
}

// ours
std::optional<QStringList> MMCZip::extractDir(const QString& archive,
                                              const QString& dir)
{
    return extractDir(archive, dir, std::shared_ptr<TransferProgress>{});
}

std::optional<QStringList> MMCZip::extractDir(
    const QString& archive, const QString& dir,
    std::shared_ptr<TransferProgress> progress)
{
    QuaZip zip(archive);
    if (!zip.open(QuaZip::mdUnzip))
    {
        // check if this is a minimum size empty zip file...
        const QFileInfo file_info(archive);
        if (file_info.size() == 22)
        {
            return QStringList();
        }
        qCWarning(lcFS) << "Could not open archive for unzipping:" << archive
                        << "Error:" << zip.getZipError();
        return std::nullopt;
    }
    return MMCZip::extractSubDir(&zip, u""_s, dir, std::move(progress));
}

// ours
std::optional<QStringList> MMCZip::extractDir(const QString& archive,
                                              const QString& subdir,
                                              const QString& dir)
{
    return extractDir(archive, subdir, dir, nullptr);
}

std::optional<QStringList> MMCZip::extractDir(
    const QString& archive, const QString& subdir, const QString& dir,
    std::shared_ptr<TransferProgress> progress)
{
    QuaZip zip(archive);
    if (!zip.open(QuaZip::mdUnzip))
    {
        // check if this is a minimum size empty zip file...
        const QFileInfo file_info(archive);
        if (file_info.size() == 22)
        {
            return QStringList();
        }
        qCWarning(lcFS) << "Could not open archive for unzipping:" << archive
                        << "Error:" << zip.getZipError();
        return std::nullopt;
    }
    return MMCZip::extractSubDir(&zip, subdir, dir, std::move(progress));
}

// ours
bool MMCZip::extractFile(const QString& archive, const QString& file,
                         const QString& target)
{
    QuaZip zip(archive);
    if (!zip.open(QuaZip::mdUnzip))
    {
        qCWarning(lcFS) << "Could not open archive for unzipping:" << archive
                        << "Error:" << zip.getZipError();
        return false;
    }
    return MMCZip::extractRelFile(&zip, file, target);
}

namespace
{
bool collectFileListRecursivelyImpl(const QDir& directory, QFileInfoList* files,
                                    QSet<QString>& visited)
{
    if (!directory.exists())
    {
        return false;  // shouldn't ever happen
    }

    const QString canonical_path = directory.canonicalPath();
    if (canonical_path.isEmpty() || visited.contains(canonical_path))
    {
        return true;
    }
    visited.insert(canonical_path);

    // recurse directories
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

    // collect files
    entries = directory.entryInfoList(QDir::Files | QDir::Hidden);
    for (const auto& entry : std::as_const(entries))
    {
        files->append(
            entry);  // we want the original paths for MMCZip::compressDirFiles
    }
    return true;
}
}  // namespace

bool MMCZip::collectFileListRecursively(const QString& root,
                                        const QString& subdir,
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

void MMCZip::initTextCodecs()
{
    QuaZip zip;
}

namespace
{
std::optional<QByteArray> readCurrentZipFile(unzFile unz)
{
    if (unzOpenCurrentFile(unz) != UNZ_OK)
    {
        return std::nullopt;
    }

    QByteArray data;
    char buffer[16384];
    int bytes_read = 0;
    while ((bytes_read = unzReadCurrentFile(unz, buffer, sizeof(buffer))) > 0)
    {
        data.append(buffer, bytes_read);
    }

    if (unzCloseCurrentFile(unz) != UNZ_OK || bytes_read < 0)
    {
        return std::nullopt;
    }
    return data;
}
}  // namespace

std::optional<QByteArray> MMCZip::readFile(QuaZip* zip, const QString& file)
{
    if (!zip)
    {
        return std::nullopt;
    }

    unzFile unz = zip->getUnzFile();
    if (!unz || unzLocateFile(unz, file.toUtf8().constData(), 1) != UNZ_OK)
    {
        return std::nullopt;
    }

    return readCurrentZipFile(unz);
}

QHash<QByteArray, QByteArray> MMCZip::readFiles(
    QuaZip* zip, std::initializer_list<QByteArrayView> files)
{
    QHash<QByteArray, QByteArray> results;
    unzFile unz = zip ? zip->getUnzFile() : nullptr;
    if (!unz || files.size() == 0)
    {
        return results;
    }

    qsizetype max_length = 0;
    for (const QByteArrayView name : files)
    {
        if (name.size() > max_length)
        {
            max_length = name.size();
        }
    }

    QByteArray name_buffer(max_length + 1, '\0');
    qsizetype remaining = static_cast<qsizetype>(files.size());

    for (int err = unzGoToFirstFile(unz); err == UNZ_OK && remaining > 0;
         err = unzGoToNextFile(unz))
    {
        unz_file_info64 info;
        if (unzGetCurrentFileInfo64(unz, &info, name_buffer.data(),
                                    static_cast<uLong>(name_buffer.size()),
                                    nullptr, 0, nullptr, 0) != UNZ_OK)
        {
            continue;
        }
        if (static_cast<qsizetype>(info.size_filename) > max_length)
        {
            continue;
        }

        const QByteArrayView entry_name(
            name_buffer.constData(), static_cast<qsizetype>(info.size_filename));
        for (const QByteArrayView target : files)
        {
            if (entry_name != target)
            {
                continue;
            }
            const QByteArray key = target.toByteArray();
            if (!results.contains(key))
            {
                if (auto data = readCurrentZipFile(unz))
                {
                    results.insert(key, std::move(*data));
                    --remaining;
                }
            }
            break;
        }
    }

    return results;
}
