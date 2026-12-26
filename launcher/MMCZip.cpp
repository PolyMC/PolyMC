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
    QuaZip modZip(from.filePath());
    if (!modZip.open(QuaZip::mdUnzip))
    {
        qCCritical(lcFS) << "Failed to open" << from.filePath();
        return false;
    }

    QuaZipFile fileInsideMod(&modZip);
    QuaZipFile zipOutFile(into);
    for (bool more = modZip.goToFirstFile(); more; more = modZip.goToNextFile())
    {
        QString filename = modZip.getCurrentFileName();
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
        if (!modZip.getCurrentFileInfo(&info_in) ||
            !fileInsideMod.open(QIODevice::ReadOnly, &method, &level, true))
        {
            qCCritical(lcFS) << "Failed to open " << filename << " from "
                        << from.fileName();
            return false;
        }

        QuaZipNewInfo info_out(fileInsideMod.getActualFileName());
        info_out.uncompressedSize =
            static_cast<ulong>(info_in.uncompressedSize);

        if (!zipOutFile.open(QIODevice::WriteOnly, info_out, nullptr,
                             info_in.crc, method,
                             method == Z_DEFLATED ? level : 0, true))
        {
            qCCritical(lcFS) << "Failed to open " << filename << " in the jar";
            fileInsideMod.close();
            return false;
        }
        if (!JlCompress::copyData(fileInsideMod, zipOutFile))
        {
            zipOutFile.close();
            fileInsideMod.close();
            qCCritical(lcFS) << "Failed to copy data of " << filename
                        << " into the jar";
            return false;
        }
        zipOutFile.close();
        fileInsideMod.close();
    }
    return true;
}

bool MMCZip::compressDirFiles(QuaZip* zip, QString dir, QFileInfoList files)
{
    return compressDirFiles(zip, std::move(dir), std::move(files), nullptr);
}

bool MMCZip::compressDirFiles(QuaZip* zip, QString dir, QFileInfoList files,
                              std::shared_ptr<TransferProgress> progress)
{
    QDir directory(dir);
    if (!directory.exists())
    {
        return false;
    }

    if (progress)
    {
        int64_t total_bytes = 0;
        for (const auto& e : std::as_const(files))
        {
            if (e.size() > 0)
            {
                total_bytes += e.size();
            }
        }
        progress->total_items.store(files.size(), std::memory_order_relaxed);
        progress->total_bytes.store(total_bytes, std::memory_order_relaxed);
    }

    for (const auto& e : files)
    {
        auto filePath = directory.relativeFilePath(e.absoluteFilePath());
        if (!JlCompress::compressFile(zip, e.absoluteFilePath(), filePath))
        {
            return false;
        }
        if (progress)
        {
            progress->addProgress(1, e.size() > 0 ? e.size() : 0);
        }
    }

    return true;
}

bool MMCZip::compressDirFiles(QString fileCompressed, QString dir,
                              QFileInfoList files)
{
    return compressDirFiles(std::move(fileCompressed), std::move(dir),
                            std::move(files), nullptr);
}

bool MMCZip::compressDirFiles(QString fileCompressed, QString dir,
                              QFileInfoList files,
                              std::shared_ptr<TransferProgress> progress)
{
    QuaZip zip(fileCompressed);
    FS::ensureFilePathExists(fileCompressed);
    if (!zip.open(QuaZip::mdCreate))
    {
        QFile::remove(fileCompressed);
        return false;
    }

    auto result = compressDirFiles(&zip, dir, files, std::move(progress));

    zip.close();
    if (!result || zip.getZipError() != 0)
    {
        QFile::remove(fileCompressed);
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

bool MMCZip::createModdedJar(QString sourceJarPath, QString targetJarPath,
                             const std::vector<Mod::Ptr>& mods)
{
    QuaZip zipOut(targetJarPath);
    if (!zipOut.open(QuaZip::mdCreate))
    {
        QFile::remove(targetJarPath);
        qCCritical(lcFS) << "Failed to open the minecraft.jar for modding";
        return false;
    }
    // Files already added to the jar.
    // These files will be skipped.
    QSet<QString> addedFiles;

    // Modify the jar
    // This needs to be done in reverse-order to ensure we respect the loading
    // order of components
    for (auto i = mods.crbegin(); i != mods.crend(); i++)
    {
        const auto* mod = i->get();
        // do not merge disabled mods.
        if (!mod->enabled())
        {
            continue;
        }
        if (mod->type() == ResourceType::ZIPFILE)
        {
            if (!mergeZipFiles(&zipOut, mod->fileinfo(), addedFiles))
            {
                zipOut.close();
                QFile::remove(targetJarPath);
                qCCritical(lcFS) << "Failed to add" << mod->fileinfo().fileName()
                            << "to the jar.";
                return false;
            }
        }
        else if (mod->type() == ResourceType::SINGLEFILE)
        {
            auto filename = mod->fileinfo();
            if (!addedFiles.contains(filename.fileName()))
            {
                if (!JlCompress::compressFile(&zipOut,
                                              filename.absoluteFilePath(),
                                              filename.fileName()))
                {
                    zipOut.close();
                    QFile::remove(targetJarPath);
                    qCCritical(lcFS) << "Failed to add" << mod->fileinfo().fileName()
                                << "to the jar.";
                    return false;
                }
                addedFiles.insert(filename.fileName());
            }
        }
        else if (mod->type() == ResourceType::FOLDER)
        {
            auto filename = mod->fileinfo();
            QString what_to_zip = filename.absoluteFilePath();
            QDir dir(what_to_zip);
            dir.cdUp();
            QString parent_dir = dir.absolutePath();
            auto found = QFileInfoList();
            MMCZip::collectFileListRecursively(what_to_zip, QString(), &found);

            QDir parentDir(parent_dir);
            auto files = QFileInfoList();
            QStringList relPaths;
            for (const auto& e : std::as_const(found))
            {
                const QString relPath =
                    parentDir.relativeFilePath(e.absoluteFilePath());
                if (!addedFiles.contains(relPath))
                {
                    files.append(e);
                    relPaths.append(relPath);
                }
            }

            if (!MMCZip::compressDirFiles(&zipOut, parent_dir, files))
            {
                zipOut.close();
                QFile::remove(targetJarPath);
                qCCritical(lcFS) << "Failed to add" << mod->fileinfo().fileName()
                            << "to the jar.";
                return false;
            }
            for (const auto& relPath : std::as_const(relPaths))
            {
                addedFiles.insert(relPath);
            }
            qCDebug(lcFS) << "Adding folder " << filename.fileName() << " from "
                     << filename.absoluteFilePath();
        }
        else
        {
            // Make sure we do not continue launching when something is missing
            // or undefined...
            zipOut.close();
            QFile::remove(targetJarPath);
            qCCritical(lcFS) << "Failed to add unknown mod type"
                        << mod->fileinfo().fileName() << "to the jar.";
            return false;
        }
    }

    if (!mergeZipFiles(&zipOut, QFileInfo(sourceJarPath), addedFiles,
                       &isNotMetaInf))
    {
        zipOut.close();
        QFile::remove(targetJarPath);
        qCCritical(lcFS) << "Failed to insert minecraft.jar contents.";
        return false;
    }

    // Recompress the jar
    zipOut.close();
    if (zipOut.getZipError() != 0)
    {
        QFile::remove(targetJarPath);
        qCCritical(lcFS) << "Failed to finalize minecraft.jar!";
        return false;
    }
    return true;
}

// ours
std::pair<QString, QString> MMCZip::findFolderOfFileInZip(
    QuaZip* zip, QSet<const QString> what, const QString& root)
{
    std::deque<QString> pathsToTraverse;
    pathsToTraverse.push_back(root);
    while (!pathsToTraverse.empty())
    {
        QString currentPath = pathsToTraverse.front();
        pathsToTraverse.pop_front();
        QuaZipDir rootDir(zip, currentPath);

        for (auto fileName : rootDir.entryList(QDir::Files))
        {
            if (what.contains(fileName))
            {
                return {currentPath, fileName};
            }
        }
        for (const auto& fileName : rootDir.entryList(QDir::Dirs))
        {
            pathsToTraverse.push_back(rootDir.path() + fileName);
        }
    }
    return {QString(), QString()};
}

// ours
bool MMCZip::findFilesInZip(QuaZip* zip, const QString& what,
                            QStringList& result, const QString& root)
{
    QuaZipDir rootDir(zip, root);
    for (const auto& fileName : rootDir.entryList(QDir::Files))
    {
        if (fileName == what)
        {
            result.append(root);
            return true;
        }
    }
    for (const auto& fileName : rootDir.entryList(QDir::Dirs))
    {
        findFilesInZip(zip, what, result, root + fileName);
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
    auto numEntries = zip->getEntriesCount();
    if (numEntries < 0)
    {
        qCWarning(lcFS) << "Failed to enumerate files in archive";
        return std::nullopt;
    }
    else if (numEntries == 0)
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
        progress->total_items.fetch_add(numEntries, std::memory_order_relaxed);
    }

    QString cleanSubdir = QDir::cleanPath(subdir);
    if (cleanSubdir == "."_L1 || cleanSubdir == "/"_L1)
    {
        cleanSubdir.clear();
    }
    while (cleanSubdir.startsWith(u'/'))
    {
        cleanSubdir.remove(0, 1);
    }
    while (cleanSubdir.endsWith(u'/'))
    {
        cleanSubdir.chop(1);
    }

    do
    {
        const QString rawName = zip->getCurrentFileName();
        if (!FS::isSafeRelativePath(rawName))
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
        QString normalizedRaw = rawName;
        normalizedRaw.replace(u'\\', u'/');
        const bool isDirEntry = normalizedRaw.endsWith(u'/');
        const QString cleanName = QDir::cleanPath(normalizedRaw);

        QString name;
        if (cleanSubdir.isEmpty())
        {
            name = (cleanName == "."_L1) ? QString() : cleanName;
        }
        else if (cleanName == cleanSubdir)
        {
            name.clear();
        }
        else if (cleanName.startsWith(cleanSubdir + u'/'))
        {
            name = cleanName.mid(cleanSubdir.size() + 1);
        }
        else
        {
            if (progress)
            {
                progress->addProgress(1, 0);
            }
            continue;
        }

        if (isDirEntry && !name.isEmpty() && !name.endsWith(u'/'))
        {
            name.append(u'/');
        }
        auto original_name = name;

        // Verify the resolved canonical path stays inside target even if
        // subdirectories already exist as symlinks.
        const auto resolved =
            FS::resolvePathInside(target, name, isDirEntry || name.isEmpty());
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

        QString absFilePath = *resolved;
        if (isDirEntry || name.isEmpty())
        {
            if (!absFilePath.endsWith(u'/'))
            {
                absFilePath.append(u'/');
            }
        }
        else
        {
            FS::ensureFilePathExists(absFilePath);
        }

        if (!JlCompress::extractFile(zip, u""_s, absFilePath))
        {
            qCWarning(lcFS) << "Failed to extract file" << original_name << "to"
                       << absFilePath;
            JlCompress::removeFile(extracted);
            return std::nullopt;
        }

        extracted.append(absFilePath);
        QFile::setPermissions(absFilePath,
                              QFileDevice::Permission::ReadUser |
                                  QFileDevice::Permission::WriteUser |
                                  QFileDevice::Permission::ExeUser);

        if (progress)
        {
            const int64_t bytes =
                isDirEntry ? 0 : static_cast<int64_t>(info.uncompressedSize);
            progress->addProgress(1, bytes);
        }

        qCDebug(lcFS) << "Extracted file" << original_name << "to" << absFilePath;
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
std::optional<QStringList> MMCZip::extractDir(QString fileCompressed,
                                              QString dir)
{
    return extractDir(std::move(fileCompressed), std::move(dir),
                      std::shared_ptr<TransferProgress>{});
}

std::optional<QStringList> MMCZip::extractDir(
    QString fileCompressed, QString dir,
    std::shared_ptr<TransferProgress> progress)
{
    QuaZip zip(fileCompressed);
    if (!zip.open(QuaZip::mdUnzip))
    {
        // check if this is a minimum size empty zip file...
        QFileInfo fileInfo(fileCompressed);
        if (fileInfo.size() == 22)
        {
            return QStringList();
        }
        qCWarning(lcFS) << "Could not open archive for unzipping:" << fileCompressed
                   << "Error:" << zip.getZipError();
        return std::nullopt;
    }
    return MMCZip::extractSubDir(&zip, u""_s, dir, std::move(progress));
}

// ours
std::optional<QStringList> MMCZip::extractDir(QString fileCompressed,
                                              QString subdir, QString dir)
{
    return extractDir(std::move(fileCompressed), std::move(subdir),
                      std::move(dir), nullptr);
}

std::optional<QStringList> MMCZip::extractDir(
    QString fileCompressed, QString subdir, QString dir,
    std::shared_ptr<TransferProgress> progress)
{
    QuaZip zip(fileCompressed);
    if (!zip.open(QuaZip::mdUnzip))
    {
        // check if this is a minimum size empty zip file...
        QFileInfo fileInfo(fileCompressed);
        if (fileInfo.size() == 22)
        {
            return QStringList();
        }
        qCWarning(lcFS) << "Could not open archive for unzipping:" << fileCompressed
                   << "Error:" << zip.getZipError();
        return std::nullopt;
    }
    return MMCZip::extractSubDir(&zip, subdir, dir, std::move(progress));
}

// ours
bool MMCZip::extractFile(QString fileCompressed, QString file, QString target)
{
    QuaZip zip(fileCompressed);
    if (!zip.open(QuaZip::mdUnzip))
    {
        qCWarning(lcFS) << "Could not open archive for unzipping:" << fileCompressed
                   << "Error:" << zip.getZipError();
        return false;
    }
    return MMCZip::extractRelFile(&zip, file, target);
}

namespace
{
bool collectFileListRecursivelyImpl(const QDir& directory, QFileInfoList* files,
                                    QSet<QString>& visitedCanonicalDirs)
{
    if (!directory.exists())
    {
        return false;  // shouldn't ever happen
    }

    const QString canonicalPath = directory.canonicalPath();
    if (canonicalPath.isEmpty() || visitedCanonicalDirs.contains(canonicalPath))
    {
        return true;
    }
    visitedCanonicalDirs.insert(canonicalPath);

    // recurse directories
    QFileInfoList entries = directory.entryInfoList(
        QDir::AllDirs | QDir::NoDotAndDotDot | QDir::Hidden);
    for (const auto& e : std::as_const(entries))
    {
        if (!collectFileListRecursivelyImpl(QDir(e.filePath()), files,
                                            visitedCanonicalDirs))
        {
            return false;
        }
    }

    // collect files
    entries = directory.entryInfoList(QDir::Files | QDir::Hidden);
    for (const auto& e : std::as_const(entries))
    {
        files->append(
            e);  // we want the original paths for MMCZip::compressDirFiles
    }
    return true;
}
}  // namespace

bool MMCZip::collectFileListRecursively(const QString& rootDir,
                                        const QString& subDir,
                                        QFileInfoList* files)
{
    QDir rootDirectory(rootDir);
    if (!rootDirectory.exists())
    {
        return false;
    }

    QDir directory;
    if (subDir.isEmpty())
    {
        directory = rootDirectory;
    }
    else
    {
        directory = QDir(subDir);
    }

    QSet<QString> visitedCanonicalDirs;
    return collectFileListRecursivelyImpl(directory, files,
                                          visitedCanonicalDirs);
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
    int read;
    while ((read = unzReadCurrentFile(unz, buffer, sizeof(buffer))) > 0)
    {
        data.append(buffer, read);
    }

    if (unzCloseCurrentFile(unz) != UNZ_OK || read < 0)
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

    qsizetype maxLen = 0;
    for (QByteArrayView name : files)
    {
        if (name.size() > maxLen)
        {
            maxLen = name.size();
        }
    }

    QByteArray nameBuf(maxLen + 1, '\0');
    qsizetype remaining = static_cast<qsizetype>(files.size());

    for (int err = unzGoToFirstFile(unz); err == UNZ_OK && remaining > 0;
         err = unzGoToNextFile(unz))
    {
        unz_file_info64 info;
        if (unzGetCurrentFileInfo64(unz, &info, nameBuf.data(),
                                    static_cast<uLong>(nameBuf.size()), nullptr,
                                    0, nullptr, 0) != UNZ_OK)
        {
            continue;
        }
        if (static_cast<qsizetype>(info.size_filename) > maxLen)
        {
            continue;
        }

        const QByteArrayView entryName(
            nameBuf.constData(), static_cast<qsizetype>(info.size_filename));
        for (QByteArrayView target : files)
        {
            if (entryName != target)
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
