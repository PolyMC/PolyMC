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

#include <QByteArray>
#include <QByteArrayView>
#include <QFileInfo>
#include <QHash>
#include <QList>
#include <QSet>
#include <QString>
#include <QStringList>
#include <QStringView>
#include <initializer_list>
#include <memory>
#include <optional>
#include <utility>
#include <vector>

#include "Result.h"
#include "minecraft/mod/Mod.h"

struct TransferProgress;

namespace MMCZip
{
using FilterFunction = bool (*)(const QString&);

/**
 * Check whether an archive can be opened for reading as a ZIP.
 */
bool canOpenArchive(const QString& archive);

/**
 * List all entry paths contained in a ZIP archive.
 */
Result<QStringList> listEntries(const QString& archive);

/**
 * Breadth-first find a single file in a list of archive entry paths by file
 * name (not full path).
 *
 * \return pair of {file parent directory (with trailing '/' if non-empty),
 *         matched file name}, or empty strings if not found.
 */
std::pair<QString, QString> findFolderOfFileInEntries(
    const QStringList& entries, const QSet<QString>& targets);

/**
 * Compress directory, by providing a list of files to compress.
 */
bool compressDirFiles(const QString& archive, const QString& dir,
                      QFileInfoList files);
bool compressDirFiles(const QString& archive, const QString& dir,
                      QFileInfoList files,
                      std::shared_ptr<TransferProgress> progress);

/**
 * Take a source jar, add mods to it, resulting in target jar.
 */
bool createModdedJar(const QString& source, const QString& target,
                     const std::vector<Mod::Ptr>& mods);

/**
 * Extract a whole archive.
 */
std::optional<QStringList> extractDir(const QString& archive,
                                      const QString& dir);
std::optional<QStringList> extractDir(
    const QString& archive, const QString& dir,
    std::shared_ptr<TransferProgress> progress);

/**
 * Extract a subdirectory from an archive.
 */
std::optional<QStringList> extractDir(const QString& archive,
                                      const QString& subdir,
                                      const QString& dir);
std::optional<QStringList> extractDir(
    const QString& archive, const QString& subdir, const QString& dir,
    std::shared_ptr<TransferProgress> progress);

/**
 * Extract a whole archive or subdirectory into a dedicated staging directory
 * without retaining a per-file rollback list in memory. Callers are expected
 * to remove the staging directory on failure.
 */
bool extractDirToStaging(const QString& archive, const QString& dir,
                         std::shared_ptr<TransferProgress> progress = nullptr);
bool extractDirToStaging(const QString& archive, const QString& subdir,
                         const QString& dir,
                         std::shared_ptr<TransferProgress> progress = nullptr);

/**
 * Extract a single file from an archive to a target path.
 */
bool extractFile(const QString& archive, QStringView file,
                 const QString& target);

/**
 * Read a single named file from a ZIP archive into memory.
 */
std::optional<QByteArray> readFile(const QString& archive, QStringView file);

/**
 * Read multiple named files from a ZIP archive in a single pass.
 * Returns an unexpected error only if the archive itself fails to open.
 */
Result<QHash<QByteArray, QByteArray>> readFiles(
    const QString& archive, std::initializer_list<QByteArrayView> files);

/**
 * Populate a QFileInfoList with a directory tree recursively.
 */
bool collectFileListRecursively(const QString& root, const QString& subdir,
                                QFileInfoList* files);
}  // namespace MMCZip
