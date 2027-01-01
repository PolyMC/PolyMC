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

#include "ModrinthPackManifest.h"
#include "Json.h"

#include "modplatform/modrinth/ModrinthAPI.h"

#include <QString>

#include <algorithm>
#include <utility>

using namespace Qt::StringLiterals;

namespace Modrinth
{

namespace
{

const ModrinthAPI& defaultModrinthManifestApi()
{
    static const ModrinthAPI instance;
    return instance;
}

bool isNewerVersion(const ModpackVersion& a, const ModpackVersion& b)
{
    // dates are in RFC 3339 format
    return a.date > b.date;
}

}  // namespace

Result<> loadIndexedPack(Modpack& pack, const QJsonObject& obj,
                         const ModrinthAPI* api) noexcept
{
    const auto& source_api = api ? *api : defaultModrinthManifestApi();

    pack.id = Json::ensureString(obj, "project_id");
    // Search results call it project_id, projects themselves id
    if (pack.id.isEmpty())
    {
        PTRY_ASSIGN(pack.id, Json::requireString(obj, "id"));
    }
    PTRY_ASSIGN(pack.name, Json::requireString(obj, "title"));

    pack.description = Json::ensureString(obj, "description");
    const auto author_name = Json::ensureString(obj, "author");
    pack.m_author = {author_name, QUrl(source_api.getAuthorURL(author_name))};
    // Official Modrinth keeps its modrinth_<slug> names
    pack.iconName = u"%1_%2"_s.arg(source_api.source().key(),
                                   Json::ensureString(obj, "slug"));
    pack.iconUrl = QUrl(Json::ensureString(obj, "icon_url"));
    return {};
}

Result<> loadIndexedInfo(Modpack& pack, const QJsonObject& obj,
                         const ModrinthAPI* api) noexcept
{
    const auto& source_api = api ? *api : defaultModrinthManifestApi();

    pack.extra.body = Json::ensureString(obj, "body");
    pack.extra.projectUrl =
        u"%1/modpack/%2"_s
            .arg(source_api.websiteRoot(), Json::ensureString(obj, "slug"));

    pack.extra.issuesUrl = Json::ensureString(obj, "issues_url");
    if (pack.extra.issuesUrl.endsWith(u'/'))
    {
        pack.extra.issuesUrl.chop(1);
    }

    pack.extra.sourceUrl = Json::ensureString(obj, "source_url");
    if (pack.extra.sourceUrl.endsWith(u'/'))
    {
        pack.extra.sourceUrl.chop(1);
    }

    pack.extra.wikiUrl = Json::ensureString(obj, "wiki_url");
    if (pack.extra.wikiUrl.endsWith(u'/'))
    {
        pack.extra.wikiUrl.chop(1);
    }

    pack.extra.discordUrl = Json::ensureString(obj, "discord_url");
    if (pack.extra.discordUrl.endsWith(u'/'))
    {
        pack.extra.discordUrl.chop(1);
    }

    const auto donate_entries = Json::ensureArray(obj, "donation_urls");
    for (const auto& entry : donate_entries)
    {
        PTRY_VAR(const auto donate_obj, Json::requireObject(entry));

        DonationData donate;

        donate.id = Json::ensureString(donate_obj, "id");
        donate.platform = Json::ensureString(donate_obj, "platform");
        donate.url = Json::ensureString(donate_obj, "url");

        pack.extra.donate.append(donate);
    }

    pack.extraInfoLoaded = true;
    return {};
}

Result<> loadIndexedVersions(Modpack& pack, const QJsonDocument& doc) noexcept
{
    QVector<ModpackVersion> unsorted_versions;
    PTRY_VAR(const auto arr, Json::requireArray(doc));

    for (const auto& version_value : arr)
    {
        PTRY_VAR(const auto obj, Json::requireObject(version_value));
        PTRY_VAR(const auto file, loadIndexedVersion(obj));

        if (!file.id.isEmpty())
        {  // Heuristic to check if the returned value is
           // valid
            unsorted_versions.append(file);
        }
    }
    std::sort(unsorted_versions.begin(), unsorted_versions.end(),
              isNewerVersion);

    pack.versions.swap(unsorted_versions);

    pack.versionsLoaded = true;
    return {};
}

bool validateDownloadUrl(const QUrl& url) noexcept
{
    if (!url.isValid() ||
        url.scheme().compare("https"_L1, Qt::CaseInsensitive) != 0)
    {
        return false;
    }

    // Hosts must match exactly; subdomains of whitelisted domains are not
    // allowed.
    const QString host = url.host();
    return host.compare("cdn.modrinth.com"_L1, Qt::CaseInsensitive) == 0 ||
           host.compare("github.com"_L1, Qt::CaseInsensitive) == 0 ||
           host.compare("raw.githubusercontent.com"_L1, Qt::CaseInsensitive) ==
               0 ||
           host.compare("gitlab.com"_L1, Qt::CaseInsensitive) == 0;
}

bool isModrinthCdnUrl(const QUrl& url) noexcept
{
    return validateDownloadUrl(url) &&
           url.host().compare("cdn.modrinth.com"_L1, Qt::CaseInsensitive) == 0;
}

Result<ModpackVersion> loadIndexedVersion(const QJsonObject& obj) noexcept
{
    ModpackVersion file;
    PTRY_ASSIGN(file.name, Json::requireString(obj, "name"));
    PTRY_ASSIGN(file.version, Json::requireString(obj, "version_number"));
    PTRY_ASSIGN(file.id, Json::requireString(obj, "id"));
    PTRY_ASSIGN(file.project_id, Json::requireString(obj, "project_id"));
    PTRY_ASSIGN(file.date, Json::requireString(obj, "date_published"));
    file.release_type = ModPlatform::releaseTypeFromString(
        Json::ensureString(obj, "version_type"));
    PTRY_VAR(const auto files, Json::requireArray(obj, "files"));

    for (const auto& file_value : files)
    {
        PTRY_VAR(const auto parent, Json::requireObject(file_value));
        const auto is_primary = Json::ensureBoolean(parent, "primary", false);
        if (!is_primary)
        {
            const auto filename = Json::ensureString(parent, "filename");
            // Checking suffix here is fine because it's the response from
            // Modrinth, so one would assume it will always be in English.
            if (!filename.endsWith("mrpack"_L1) && !filename.endsWith("zip"_L1))
            {
                continue;
            }
        }

        PTRY_ASSIGN(file.download_url, Json::requireString(parent, "url"));
        if (is_primary)
        {
            break;
        }
    }

    if (file.download_url.isEmpty())
    {
        return ModpackVersion{};
    }

    return file;
}

}  // namespace Modrinth
