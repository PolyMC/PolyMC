// SPDX-License-Identifier: GPL-3.0-only
/*
 *  PolyMC - Minecraft Launcher
 *  Copyright (c) 2022 flowln <flowlnlnln@gmail.com>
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
 *      Copyright 2022 kb1000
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
#include <QJsonDocument>
#include <QJsonObject>
#include <QList>
#include <QQueue>
#include <QString>
#include <QUrl>
#include <QVector>

#include "Result.h"
#include "modplatform/ModTypes.h"

class MinecraftInstance;

class ModrinthAPI;

namespace Modrinth
{

struct File
{
    QString path;

    QCryptographicHash::Algorithm hashAlgorithm;
    QByteArray hash;
    QQueue<QUrl> downloads;
    qint64 fileSize = 0;
};

struct DonationData
{
    QString id;
    QString platform;
    QString url;
};

struct ModpackExtra
{
    QString body;

    QString projectUrl;

    QString issuesUrl;
    QString sourceUrl;
    QString wikiUrl;
    QString discordUrl;

    QList<DonationData> donate;
};

struct ModpackVersion
{
    QString name;
    QString version;

    QString id;
    QString project_id;

    QString date;

    QString download_url;
    ModPlatform::ReleaseType release_type = ModPlatform::ReleaseType::Unknown;
};

struct Author
{
    QString m_name;
    QUrl m_url;
};

struct Modpack
{
    QString id;

    QString name;
    QString description;
    Author m_author;
    QString iconName;
    QUrl iconUrl;

    bool versionsLoaded = false;
    bool extraInfoLoaded = false;

    ModpackExtra extra;
    QVector<ModpackVersion> versions;
};

// The API is the source the pack came from, official Modrinth if null
[[nodiscard]] Result<> loadIndexedPack(
    Modpack& pack, const QJsonObject& obj,
    const ModrinthAPI* api = nullptr) noexcept;
[[nodiscard]] Result<> loadIndexedInfo(
    Modpack& pack, const QJsonObject& obj,
    const ModrinthAPI* api = nullptr) noexcept;
[[nodiscard]] Result<> loadIndexedVersions(Modpack& pack,
                                           const QJsonDocument& doc) noexcept;
[[nodiscard]] Result<ModpackVersion> loadIndexedVersion(
    const QJsonObject& obj) noexcept;

// Whether the URL is HTTPS and on one of the domains Modrinth allows in .mrpack
// downloads:
// https://support.modrinth.com/en/articles/8802351-modrinth-modpack-format-mrpack
bool validateDownloadUrl(const QUrl& url) noexcept;
// Whether the URL is served directly by Modrinth's own CDN.
bool isModrinthCdnUrl(const QUrl& url) noexcept;

}  // namespace Modrinth

Q_DECLARE_TYPEINFO(Modrinth::DonationData, Q_RELOCATABLE_TYPE);
Q_DECLARE_TYPEINFO(Modrinth::ModpackExtra, Q_RELOCATABLE_TYPE);
Q_DECLARE_TYPEINFO(Modrinth::ModpackVersion, Q_RELOCATABLE_TYPE);
Q_DECLARE_TYPEINFO(Modrinth::Modpack, Q_RELOCATABLE_TYPE);
