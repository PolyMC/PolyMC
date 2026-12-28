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

#include "PathMatcher.h"
#include "Result.h"

#include <QByteArray>
#include <QByteArrayView>
#include <QDir>
#include <QFileDevice>
#include <QFileInfo>
#include <QString>
#include <QStringView>

struct TransferProgress;
#include <QUrl>

#include <atomic>
#include <memory>
#include <optional>
#include <utility>

namespace FS
{

/**
 * write data to a file safely
 */
[[nodiscard]] Result<> write(const QString& filename,
                             QByteArrayView data) noexcept;

/**
 * Atomically write data to a file without throwing. Creates parent directories
 * if needed and optionally sets file permissions before committing.
 */
bool writeFile(const QString& filename, QByteArrayView data,
               std::optional<QFileDevice::Permissions> permissions =
                   std::nullopt) noexcept;

/**
 * read data from a file safely
 */
[[nodiscard]] Result<QByteArray> read(const QString& filename) noexcept;

/**
 * Update the last changed timestamp of an existing file
 */
bool updateTimestamp(const QString& filename) noexcept;

/**
 * Creates all the folders in a path for the specified path
 * last segment of the path is treated as a file name and is ignored!
 */
bool ensureFilePathExists(const QString& path) noexcept;

/**
 * Creates all the folders in a path for the specified path
 * last segment of the path is treated as a folder name and is created!
 */
bool ensureFolderPathExists(const QFileInfo& path) noexcept;

/**
 * Creates all the folders in a path for the specified path
 * last segment of the path is treated as a folder name and is created!
 */
bool ensureFolderPathExists(const QString& path) noexcept;

class copy
{
public:
    copy(const QString& src, const QString& dst)
    {
        m_src.setPath(src);
        m_dst.setPath(dst);
    }
    copy& followSymlinks(const bool follow) noexcept
    {
        m_followSymlinks = follow;
        return *this;
    }
    copy& overwrite(const bool overwrite) noexcept
    {
        m_overwrite = overwrite;
        return *this;
    }
    copy& blacklist(PathMatcher filter) noexcept
    {
        m_blacklist = std::move(filter);
        return *this;
    }
    copy& progress(std::shared_ptr<TransferProgress> tracker) noexcept
    {
        m_progress = std::move(tracker);
        return *this;
    }
    bool run() noexcept
    {
        return run(QString());
    }

private:
    bool run(const QString& offset) noexcept;

private:
    bool m_followSymlinks = true;
    bool m_overwrite = false;
    PathMatcher m_blacklist;
    std::shared_ptr<TransferProgress> m_progress;
    QDir m_src;
    QDir m_dst;
};

/**
 * Atomically replace destination file `to` with `from` on the same filesystem.
 */
bool replaceFile(const QString& from, const QString& to) noexcept;

/**
 * Move a file or directory from `from` to non-existent `to`.
 * Retries transient locking errors on Windows and falls back to copy + delete
 * if renaming fails (e.g. across filesystems).
 */
bool move(const QString& from, const QString& to) noexcept;

/**
 * Compute the total size in bytes of regular files inside `path` without
 * following symlinks. Stops early and returns 0 if `cancelled` becomes true.
 */
qint64 directorySize(const QString& path,
                     const std::atomic_bool* cancelled = nullptr) noexcept;

/**
 * Delete a folder recursively
 */
bool deletePath(const QString& path) noexcept;

/**
 * Trash a folder / file
 */
bool trash(const QString& path, QString* trashed = nullptr) noexcept;

QString pathCombine(const QString& path1, const QString& path2) noexcept;
QString pathCombine(const QString& path1, const QString& path2,
                    const QString& path3) noexcept;
QString pathCombine(const QString& path1, const QString& path2,
                    const QString& path3, const QString& path4) noexcept;

/**
 * Check that a relative path has no parent directory references, so it can't
 * climb out of whatever folder it gets combined with. Segments made only of
 * dots count as such a reference, since Windows ignores their trailing dots and
 * spaces.
 */
bool isSafeRelativePath(QStringView path) noexcept;

/**
 * Validate `path` as a safe relative path, normalize separators to '/', and
 * strip empty and '.' segments. Returns an empty string if `path` is unsafe
 * or contains no path segments.
 */
[[nodiscard]] QString cleanRelativePath(QStringView path) noexcept;

/**
 * Check that a string is a single safe file or directory name (no path
 * separators, drive/ADS colons, control characters, dot-only names, or Windows
 * reserved device names).
 */
bool isSafeFileName(QStringView name) noexcept;

/**
 * Check whether target resolves inside base, canonicalizing the deepest
 * existing ancestor of both paths so symlinks and junctions cannot escape base.
 */
bool isPathInside(const QString& base, const QString& target,
                  bool allow = false) noexcept;

/**
 * Validate relative as a safe relative path, join it onto base, and verify
 * that the canonical resolved path stays inside base. Returns std::nullopt if
 * validation or containment fails.
 */
std::optional<QString> resolvePathInside(const QString& base,
                                         QStringView relative,
                                         bool allow = false) noexcept;

/**
 * Convert a URL into a safe relative cache path under a metacache base folder.
 */
QString urlToSafeCachePath(const QUrl& url,
                           QStringView fallback = u"file") noexcept;

/**
 * Resolve an executable
 *
 * Will resolve:
 *   single executable (by name)
 *   relative path
 *   absolute path
 *
 * @return absolute path to executable or null string
 */
QString resolveExecutable(QString path) noexcept;

/**
 * Normalize path
 *
 * Any paths inside the current directory will be normalized to relative paths
 * (to current) Other paths will be made absolute
 *
 * Returns false if the path logic somehow filed (and normalizedPath in invalid)
 */
QString normalizePath(const QString& path) noexcept;

QString removeInvalidFilenameChars(QStringView string,
                                   QChar replacement = u'-') noexcept;

QString dirNameFromString(
    QStringView string,
    const QString& directory = QStringLiteral(".")) noexcept;

/// Checks if the a given Path contains "!"
bool checkProblemticPathJava(const QDir& folder) noexcept;

// Get the Directory representing the User's Desktop
QString getDesktopDir() noexcept;

// Overrides one folder with the contents of another, preserving items exclusive
// to the first folder Equivalent to doing QDir::rename, but allowing for
// overrides
bool mergeFolders(const QString& destination, const QString& source) noexcept;
}  // namespace FS
