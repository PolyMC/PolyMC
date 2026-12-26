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
 */

#include "ModrinthPackIndex.h"
#include "ModrinthAPI.h"

#include "Json.h"

#include <QObject>
#include <QVector>

#include <algorithm>
#include <utility>

using namespace Qt::StringLiterals;

namespace
{

ModrinthAPI g_modrinth_index_api;
ModPlatform::ProviderCapabilities g_modrinth_index_provider_caps;

bool isNewerModrinthVersion(const ModPlatform::IndexedVersion& a,
                            const ModPlatform::IndexedVersion& b)
{
    // dates are in RFC 3339 format
    return a.date > b.date;
}

}  // namespace

void Modrinth::loadIndexedPack(ModPlatform::IndexedPack& pack,
                               const QJsonObject& obj,
                               ModAPI::ResourceType /*type*/,
                               const ModrinthAPI* api)
{
    const auto& source_api = api ? *api : g_modrinth_index_api;

    pack.addonId = Json::ensureString(obj, "project_id");
    if (pack.addonId.toString().isEmpty())
    {
        pack.addonId = Json::requireString(obj, "id");
    }

    pack.provider = ModPlatform::Provider::MODRINTH;
    pack.apiUrl = source_api.source().api_url;
    pack.name = Json::requireString(obj, "title");

    pack.slug = Json::ensureString(obj, "slug", u""_s);
    if (!pack.slug.isEmpty())
    {
        // FIXME(crueter): conditional
        pack.websiteUrl = source_api.websiteRoot() + u"/mod/"_s + pack.slug;
    }
    else
    {
        pack.websiteUrl = u""_s;
    }

    pack.description = Json::ensureString(obj, "description", u""_s);

    // Modrinth sends null for projects without an icon
    pack.logoUrl = Json::ensureString(obj, "icon_url", u""_s);
    pack.logoName = source_api.source().cacheName(pack.addonId.toString());

    ModPlatform::ModpackAuthor mod_author;
    mod_author.name =
        Json::ensureString(obj, "author", QObject::tr("No author(s)"));
    mod_author.url = source_api.getAuthorURL(mod_author.name);
    pack.authors.append(mod_author);

    // Modrinth can have more data than what's provided by the basic search :)
    pack.extraDataLoaded = false;
}

void Modrinth::loadExtraPackData(ModPlatform::IndexedPack& pack,
                                 const QJsonObject& obj)
{
    pack.extraData.issuesUrl = Json::ensureString(obj, "issues_url");
    if (pack.extraData.issuesUrl.endsWith(u'/'))
    {
        pack.extraData.issuesUrl.chop(1);
    }

    pack.extraData.sourceUrl = Json::ensureString(obj, "source_url");
    if (pack.extraData.sourceUrl.endsWith(u'/'))
    {
        pack.extraData.sourceUrl.chop(1);
    }

    pack.extraData.wikiUrl = Json::ensureString(obj, "wiki_url");
    if (pack.extraData.wikiUrl.endsWith(u'/'))
    {
        pack.extraData.wikiUrl.chop(1);
    }

    pack.extraData.discordUrl = Json::ensureString(obj, "discord_url");
    if (pack.extraData.discordUrl.endsWith(u'/'))
    {
        pack.extraData.discordUrl.chop(1);
    }

    const auto donate_entries = Json::ensureArray(obj, "donation_urls");
    for (const auto& entry : donate_entries)
    {
        const auto donate_obj = Json::requireObject(entry);

        ModPlatform::DonationData donate;

        donate.id = Json::ensureString(donate_obj, "id");
        donate.platform = Json::ensureString(donate_obj, "platform");
        donate.url = Json::ensureString(donate_obj, "url");

        pack.extraData.donate.append(donate);
    }

    pack.extraData.body = Json::ensureString(obj, "body");

    pack.extraDataLoaded = true;
}

void Modrinth::loadIndexedPackVersions(ModPlatform::IndexedPack& pack,
                                       const QJsonArray& arr,
                                       BaseInstance* /*inst*/)
{
    QVector<ModPlatform::IndexedVersion> unsorted_versions;

    for (const auto& version_value : arr)
    {
        const auto obj = version_value.toObject();
        const auto file = loadIndexedPackVersion(obj);

        if (file.fileId.isValid())
        {  // Heuristic to check if the returned value
           // is valid
            unsorted_versions.append(file);
        }
    }
    std::sort(unsorted_versions.begin(), unsorted_versions.end(),
              isNewerModrinthVersion);
    pack.versions = std::move(unsorted_versions);
    pack.versionsLoaded = true;
}

ModPlatform::IndexedVersion Modrinth::loadIndexedPackVersion(
    const QJsonObject& obj, const QString& algorithm, const QString& filename)
{
    ModPlatform::IndexedVersion file;

    file.addonId = Json::requireString(obj, "project_id");
    file.fileId = Json::requireString(obj, "id");
    file.date = Json::requireString(obj, "date_published");
    const auto version_array = Json::requireArray(obj, "game_versions");
    if (version_array.empty())
    {
        return {};
    }
    for (const auto& game_version : version_array)
    {
        file.mcVersion.append(game_version.toString());
    }
    const auto loaders = Json::requireArray(obj, "loaders");
    for (const auto& loader : loaders)
    {
        file.loaders.append(loader.toString());
    }
    file.version = Json::requireString(obj, "name");
    file.version_number = Json::requireString(obj, "version_number");
    // Modrinth sends null for versions without a changelog
    file.changelog = Json::ensureString(obj, "changelog", u""_s);

    const auto dependencies = Json::ensureArray(obj, "dependencies");
    for (const auto& value : dependencies)
    {
        const auto dependency_obj = value.toObject();

        ModPlatform::Dependency dependency;
        const auto type = Json::ensureString(dependency_obj, "dependency_type");
        if (type == "required"_L1)
        {
            dependency.type = ModPlatform::DependencyType::Required;
        }
        else if (type == "optional"_L1)
        {
            dependency.type = ModPlatform::DependencyType::Optional;
        }
        else if (type == "incompatible"_L1)
        {
            dependency.type = ModPlatform::DependencyType::Incompatible;
        }
        else if (type == "embedded"_L1)
        {
            dependency.type = ModPlatform::DependencyType::Embedded;
        }

        // Modrinth sends null for the fields it doesn't use
        dependency.addonId =
            Json::ensureString(dependency_obj, "project_id", u""_s);
        dependency.version =
            Json::ensureString(dependency_obj, "version_id", u""_s);
        dependency.name = Json::ensureString(dependency_obj, "file_name", u""_s);

        // 67minecraft's dependencies on projects on other platforms
        dependency.external_source =
            Json::ensureString(dependency_obj, "external_source", u""_s);
        dependency.external_id =
            dependency_obj.value(u"external_id"_s).toVariant().toString();
        dependency.external_version =
            dependency_obj.value(u"external_version_id"_s).toVariant().toString();
        const auto external_name =
            Json::ensureString(dependency_obj, "external_name", u""_s);
        if (!external_name.isEmpty())
        {
            dependency.name = external_name;
        }
        dependency.url = Json::ensureString(dependency_obj, "external_url", u""_s);

        file.dependencies.append(dependency);
    }

    const auto files = Json::requireArray(obj, "files");
    if (files.isEmpty())
    {
        return {};
    }
    int selected_index = -1;
    int primary_index = -1;
    bool matched_preferred = false;

    // Find correct file (needed in cases where one version may have multiple
    // files). Prefer an explicit filename match, then the primary file,
    // defaulting to the last file if neither is found.
    for (int i = 0; i < files.count(); ++i)
    {
        const auto parent = files[i].toObject();
        const auto entry_name = Json::requireString(parent, "filename");

        if (!filename.isEmpty() && entry_name.contains(filename))
        {
            selected_index = i;
            matched_preferred = true;
            break;
        }

        if (primary_index < 0 && Json::requireBoolean(parent, "primary"))
        {
            primary_index = i;
        }
    }

    if (selected_index < 0)
    {
        selected_index =
            (primary_index >= 0) ? primary_index : (files.count() - 1);
    }

    const auto parent = files[selected_index].toObject();
    if (parent.contains(u"url"_s))
    {
        file.downloadUrl = Json::requireString(parent, "url");
        file.fileName = Json::requireString(parent, "filename");
        file.fileSize = Json::ensureInteger64(parent, "size", 0);
        file.is_preferred = matched_preferred ||
                            Json::requireBoolean(parent, "primary") ||
                            (files.count() == 1);
        const auto hash_list = Json::requireObject(parent, "hashes");

        if (hash_list.contains(algorithm))
        {
            file.hash = Json::requireString(hash_list, algorithm);
            file.hash_type = algorithm;
        }
        else
        {
            const auto hash_types = g_modrinth_index_provider_caps.hashType(
                ModPlatform::Provider::MODRINTH);
            for (const auto& hash_type : hash_types)
            {
                if (hash_list.contains(hash_type))
                {
                    file.hash = Json::requireString(hash_list, hash_type);
                    file.hash_type = hash_type;
                    break;
                }
            }
        }

        return file;
    }

    return {};
}
