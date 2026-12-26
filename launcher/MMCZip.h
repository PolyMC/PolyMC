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

#pragma once

#include <QString>
#include <QStringList>
#include <QByteArray>
#include <QByteArrayView>
#include <QHash>
#include <QList>
#include <QFileInfo>
#include <QSet>
#include "minecraft/mod/Mod.h"
#include <initializer_list>

#include <quazip/quazip.h>
#include <memory>
#include <optional>
#include <vector>
#include <utility>

struct TransferProgress;

namespace MMCZip
{
using FilterFunction = bool (*)(const QString&);

/**
 * Merge two zip files, using a filter function
 */
bool mergeZipFiles(QuaZip* into, QFileInfo from, QSet<QString>& contained,
                   FilterFunction filter = nullptr);

/**
 * Compress directory, by providing a list of files to compress
 * \param zip target archive
 * \param dir directory that will be compressed (to compress with relative
 * paths)
 * \param files list of files to compress
 * \return true for success or false for failure
 */
bool compressDirFiles(QuaZip* zip, const QString& dir, QFileInfoList files);
bool compressDirFiles(QuaZip* zip, const QString& dir, QFileInfoList files,
                      std::shared_ptr<TransferProgress> progress);

/**
 * Compress directory, by providing a list of files to compress
 * \param archive target archive file
 * \param dir directory that will be compressed (to compress with relative
 * paths)
 * \param files list of files to compress
 * \return true for success or false for failure
 */
bool compressDirFiles(const QString& archive, const QString& dir,
                      QFileInfoList files);
bool compressDirFiles(const QString& archive, const QString& dir,
                      QFileInfoList files,
                      std::shared_ptr<TransferProgress> progress);

/**
 * take a source jar, add mods to it, resulting in target jar
 */
bool createModdedJar(const QString& source, const QString& target,
                     const std::vector<Mod::Ptr>& mods);

/**
 * Breath-first find a single file in archive by a list of file names (not path)
 *
 * \return pair of {file parent directory, file name}
 */
std::pair<QString, QString> findFolderOfFileInZip(
    QuaZip* zip, QSet<const QString> what, const QString& root = QStringLiteral(""));

/**
 * Find a multiple files of the same name in archive by file name
 * If a file is found in a path, no deeper paths are searched
 *
 * \return true if anything was found
 */
bool findFilesInZip(QuaZip* zip, const QString& what, QStringList& result,
                    const QString& root = QString());

/**
 * Extract a subdirectory from an archive
 */
std::optional<QStringList> extractSubDir(QuaZip* zip, const QString& subdir,
                                         const QString& target);
std::optional<QStringList> extractSubDir(
    QuaZip* zip, const QString& subdir, const QString& target,
    std::shared_ptr<TransferProgress> progress);

bool extractRelFile(QuaZip* zip, const QString& file, const QString& target);

/**
 * Extract a whole archive.
 *
 * \param archive The name of the archive.
 * \param dir The directory to extract to, the current directory if left empty.
 * \return The list of the full paths of the files extracted, empty on failure.
 */
std::optional<QStringList> extractDir(const QString& archive,
                                      const QString& dir);
std::optional<QStringList> extractDir(
    const QString& archive, const QString& dir,
    std::shared_ptr<TransferProgress> progress);

/**
 * Extract a subdirectory from an archive
 *
 * \param archive The name of the archive.
 * \param subdir The directory within the archive to extract
 * \param dir The directory to extract to, the current directory if left empty.
 * \return The list of the full paths of the files extracted, empty on failure.
 */
std::optional<QStringList> extractDir(const QString& archive,
                                      const QString& subdir,
                                      const QString& dir);
std::optional<QStringList> extractDir(
    const QString& archive, const QString& subdir, const QString& dir,
    std::shared_ptr<TransferProgress> progress);

/**
 * Extract a single file from an archive to a target path
 *
 * \param archive The name of the archive.
 * \param file The file within the archive to extract
 * \param target The target file path to extract to.
 * \return true for success or false for failure
 */
bool extractFile(const QString& archive, const QString& file,
                 const QString& target);

std::optional<QByteArray> readFile(QuaZip* zip, const QString& file);
QHash<QByteArray, QByteArray> readFiles(
    QuaZip* zip, std::initializer_list<QByteArrayView> files);

void initTextCodecs();

/**
 * Populate a QFileInfoList with a directory tree recursively.
 * \param root directory to start off
 * \param subdir subdirectory, should be empty for first invocation
 * \param files resulting list of QFileInfo
 * \return true for success or false for failure
 */
bool collectFileListRecursively(const QString& root, const QString& subdir,
                                QFileInfoList* files);
}  // namespace MMCZip
