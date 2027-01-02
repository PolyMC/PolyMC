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
#include <QCryptographicHash>
#include <QJsonObject>
#include <QMap>
#include <QString>
#include <QUrl>
#include <QVector>

#include <pmc/Result.h>

namespace Flame
{
struct File
{
    [[nodiscard]] Result<> parseFromObject(const QJsonObject& object,
                                           bool strict = true) noexcept;

    int projectId = 0;
    int fileId = 0;
    // NOTE: the opposite to 'optional'. This is at the time of writing unused.
    bool required = true;
    QString hash;
    QCryptographicHash::Algorithm hashAlgorithm = QCryptographicHash::Sha1;
    // NOTE: only set on blocked files ! Empty otherwise.
    QString websiteUrl;

    // our
    bool resolved = false;
    bool classResolved = false;
    QString fileName;
    QUrl url;
    qint64 fileLength = 0;
    QString targetFolder = QStringLiteral("mods");
    enum class Type
    {
        Unknown,
        Folder,
        Ctoc,
        SingleFile,
        Cmod2,
        Modpack,
        Mod
    } type = Type::Mod;
};

void applyClassId(Flame::File& file, int class_id) noexcept;

struct Modloader
{
    QString id;
    bool primary = false;
};

struct Minecraft
{
    QString version;
    QString libraries;
    QVector<Flame::Modloader> modLoaders;
};

struct Manifest
{
    QString manifestType;
    int manifestVersion = 0;
    Flame::Minecraft minecraft;
    QString name;
    QString version;
    QString author;
    // File id -> File
    QMap<int, Flame::File> files;
    QString overrides;

    bool is_loaded = false;
};

[[nodiscard]] Result<> loadManifest(Flame::Manifest& manifest,
                                    const QString& path) noexcept;
[[nodiscard]] Result<> applyFilesMetadata(
    Flame::Manifest& manifest, const QByteArray& data, bool strict = true,
    QStringList* blocked_hashes = nullptr) noexcept;
[[nodiscard]] Result<> applyProjectsMetadata(Flame::Manifest& manifest,
                                             const QByteArray& data) noexcept;
}  // namespace Flame

Q_DECLARE_TYPEINFO(Flame::File, Q_RELOCATABLE_TYPE);
Q_DECLARE_TYPEINFO(Flame::Modloader, Q_RELOCATABLE_TYPE);
Q_DECLARE_TYPEINFO(Flame::Minecraft, Q_RELOCATABLE_TYPE);
