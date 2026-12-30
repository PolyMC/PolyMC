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
 *      Copyright 2020-2021 Jamie Mansfield <jmansfield@cadixdev.org>
 *      Copyright 2020 Petr Mrazek <peterix@gmail.com>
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
#include <QVector>
#include <QJsonObject>

#include <cstdint>

#include <pmc/Result.h>

namespace FTB
{

struct Specs
{
    int64_t id = 0;
    int minimum = 0;
    int recommended = 0;
};

struct Tag
{
    int64_t id = 0;
    QString name;
};

struct Art
{
    int64_t id = 0;
    QString url;
    QString type;
    int width = 0;
    int height = 0;
    bool compressed = false;
    QString sha1;
    int64_t updated = 0;
};

struct Author
{
    int64_t id = 0;
    QString name;
    QString type;
    QString website;
    int64_t updated = 0;
};

struct VersionInfo
{
    int64_t id = 0;
    QString name;
    QString type;
    int64_t updated = 0;
    Specs specs;
};

struct Modpack
{
    int64_t id = 0;
    QString name;
    QString synopsis;
    QString description;
    QString type;
    bool featured = false;
    int64_t installs = 0;
    int64_t plays = 0;
    int64_t updated = 0;
    QVector<Art> art;
    QVector<Author> authors;
    QVector<VersionInfo> versions;
    QVector<Tag> tags;
};

struct VersionTarget
{
    int64_t id = 0;
    QString type;
    QString name;
    QString version;
    int64_t updated = 0;
};

struct VersionFileCurseForge
{
    int project_id = 0;
    int file_id = 0;
};

struct VersionFile
{
    int64_t id = 0;
    QString type;
    QString path;
    QString name;
    QString version;
    QString url;
    QString sha1;
    int64_t size = 0;
    bool clientOnly = false;
    bool serverOnly = false;
    bool optional = false;
    int64_t updated = 0;
    VersionFileCurseForge curseforge;
};

struct Version
{
    int64_t id = 0;
    int64_t parent = 0;
    QString name;
    QString type;
    int64_t installs = 0;
    int64_t plays = 0;
    int64_t updated = 0;
    Specs specs;
    QVector<VersionTarget> targets;
    QVector<VersionFile> files;
};

struct VersionChangelog
{
    QString content;
    int64_t updated = 0;
};

[[nodiscard]] Result<> loadModpack(Modpack& modpack,
                                   const QJsonObject& object) noexcept;

[[nodiscard]] Result<> loadVersion(Version& version,
                                   const QJsonObject& object) noexcept;
}  // namespace FTB

Q_DECLARE_TYPEINFO(FTB::Specs, Q_RELOCATABLE_TYPE);
Q_DECLARE_TYPEINFO(FTB::Tag, Q_RELOCATABLE_TYPE);
Q_DECLARE_TYPEINFO(FTB::Art, Q_RELOCATABLE_TYPE);
Q_DECLARE_TYPEINFO(FTB::Author, Q_RELOCATABLE_TYPE);
Q_DECLARE_TYPEINFO(FTB::VersionInfo, Q_RELOCATABLE_TYPE);
Q_DECLARE_TYPEINFO(FTB::Modpack, Q_RELOCATABLE_TYPE);
Q_DECLARE_TYPEINFO(FTB::VersionTarget, Q_RELOCATABLE_TYPE);
Q_DECLARE_TYPEINFO(FTB::VersionFileCurseForge, Q_RELOCATABLE_TYPE);
Q_DECLARE_TYPEINFO(FTB::VersionFile, Q_RELOCATABLE_TYPE);
Q_DECLARE_TYPEINFO(FTB::Version, Q_RELOCATABLE_TYPE);
Q_DECLARE_TYPEINFO(FTB::VersionChangelog, Q_RELOCATABLE_TYPE);
