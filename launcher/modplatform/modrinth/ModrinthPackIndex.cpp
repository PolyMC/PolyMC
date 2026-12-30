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

const ModrinthAPI& defaultModrinthIndexApi()
{
    static const ModrinthAPI instance;
    return instance;
}

bool isNewerModrinthVersion(const ModPlatform::IndexedVersion& a,
                            const ModPlatform::IndexedVersion& b)
{
    // dates are in RFC 3339 format
    return a.date > b.date;
}

}  // namespace

Result<> Modrinth::loadIndexedPack(ModPlatform::IndexedPack& pack,
                                   const QJsonObject& obj,
                                   ModAPI::ResourceType type,
                                   const ModrinthAPI* api) noexcept
{
    const auto& source_api = api ? *api : defaultModrinthIndexApi();

    pack.addonId = Json::ensureString(obj, "project_id");
    if (pack.addonId.toString().isEmpty())
    {
        PTRY_ASSIGN(pack.addonId, Json::requireString(obj, "id"));
    }

    pack.provider = ModPlatform::Provider::MODRINTH;
    pack.apiUrl = source_api.source().api_url;

    PTRY_ASSIGN(pack.name, Json::requireString(obj, "title"));

    pack.slug = Json::ensureString(obj, "slug", u""_s);
    if (!pack.slug.isEmpty())
    {
        pack.websiteUrl = source_api.websiteRoot() + u'/' +
                          ModrinthAPI::getProjectType(type) + u'/' + pack.slug;
    }
    else
    {
        pack.websiteUrl = u""_s;
    }

    pack.description = Json::ensureString(obj, "description", u""_s);

    // Modrinth sends null for projects without an icon
    pack.logoUrl = Json::ensureString(obj, "icon_url", u""_s);
    pack.logoName = source_api.source().cacheName(pack.addonId.toString());

    const QString author_name = Json::ensureString(obj, "author");
    if (!author_name.isEmpty())
    {
        ModPlatform::ModpackAuthor mod_author;
        mod_author.name = author_name;
        mod_author.url = source_api.getAuthorURL(author_name);
        pack.authors.append(mod_author);
    }

    // Modrinth can have more data than what's provided by the basic search :)
    pack.extraDataLoaded = false;
    return {};
}

Result<> Modrinth::loadExtraPackData(ModPlatform::IndexedPack& pack,
                                     const QJsonObject& obj) noexcept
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
        PTRY_VAR(const auto donate_obj, Json::requireObject(entry));

        ModPlatform::DonationData donate;

        donate.id = Json::ensureString(donate_obj, "id");
        donate.platform = Json::ensureString(donate_obj, "platform");
        donate.url = Json::ensureString(donate_obj, "url");

        pack.extraData.donate.append(donate);
    }

    pack.extraData.body = Json::ensureString(obj, "body");

    pack.extraDataLoaded = true;
    return {};
}

Result<> Modrinth::loadIndexedPackVersions(
    ModPlatform::IndexedPack& pack, const QJsonArray& arr,
    MinecraftInstance* /*inst*/) noexcept
{
    QVector<ModPlatform::IndexedVersion> unsorted_versions;

    for (const auto& version_value : arr)
    {
        const auto obj = version_value.toObject();
        PTRY_VAR(const auto file, loadIndexedPackVersion(obj));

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
    return {};
}

Result<ModPlatform::IndexedVersion> Modrinth::loadIndexedPackVersion(
    const QJsonObject& obj, const QString& algorithm,
    const QString& filename) noexcept
{
    ModPlatform::IndexedVersion file;

    PTRY_ASSIGN(file.addonId, Json::requireString(obj, "project_id"));
    PTRY_ASSIGN(file.fileId, Json::requireString(obj, "id"));
    PTRY_ASSIGN(file.date, Json::requireString(obj, "date_published"));

    PTRY_VAR(const auto version_array,
             Json::requireArray(obj, "game_versions"));
    if (version_array.empty())
    {
        return ModPlatform::IndexedVersion{};
    }
    for (const auto& game_version : version_array)
    {
        file.mcVersion.append(game_version.toString());
    }

    PTRY_VAR(const auto loaders, Json::requireArray(obj, "loaders"));
    for (const auto& loader : loaders)
    {
        file.loaders.append(loader.toString());
    }

    PTRY_ASSIGN(file.version, Json::requireString(obj, "name"));
    PTRY_ASSIGN(file.version_number, Json::requireString(obj, "version_number"));

    file.version_type = ModPlatform::releaseTypeFromString(
        Json::ensureString(obj, "version_type"));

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
            dependency_obj.value("external_id"_L1).toVariant().toString();
        dependency.external_version = dependency_obj.value("external_version_id"_L1)
                                          .toVariant()
                                          .toString();
        const auto external_name =
            Json::ensureString(dependency_obj, "external_name", u""_s);
        if (!external_name.isEmpty())
        {
            dependency.name = external_name;
        }
        dependency.url = Json::ensureString(dependency_obj, "external_url", u""_s);

        file.dependencies.append(dependency);
    }

    PTRY_VAR(const auto files, Json::requireArray(obj, "files"));
    if (files.isEmpty())
    {
        return ModPlatform::IndexedVersion{};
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
        PTRY_VAR(const auto entry_name, Json::requireString(parent, "filename"));

        if (!filename.isEmpty() && entry_name.contains(filename))
        {
            selected_index = i;
            matched_preferred = true;
            break;
        }

        if (primary_index < 0)
        {
            PTRY_VAR(const auto primary, Json::requireBoolean(parent, "primary"));
            if (primary)
            {
                primary_index = i;
            }
        }
    }

    if (selected_index < 0)
    {
        selected_index =
            (primary_index >= 0) ? primary_index : (files.count() - 1);
    }

    const auto parent = files[selected_index].toObject();
    if (parent.contains("url"_L1))
    {
        PTRY_ASSIGN(file.downloadUrl, Json::requireString(parent, "url"));
        PTRY_ASSIGN(file.fileName, Json::requireString(parent, "filename"));
        file.fileSize = Json::ensureInteger64(parent, "size", 0);

        bool is_primary = false;
        if (!matched_preferred)
        {
            PTRY_ASSIGN(is_primary, Json::requireBoolean(parent, "primary"));
        }
        file.is_preferred =
            matched_preferred || is_primary || (files.count() == 1);

        PTRY_VAR(const auto hash_list, Json::requireObject(parent, "hashes"));

        if (hash_list.contains(algorithm))
        {
            PTRY_ASSIGN(file.hash, Json::requireString(hash_list, algorithm));
            file.hash_type = algorithm;
        }
        else
        {
            const auto hash_types = ModPlatform::ProviderCapabilities::hashType(
                ModPlatform::Provider::MODRINTH);
            for (const auto& hash_type : hash_types)
            {
                if (hash_list.contains(hash_type))
                {
                    PTRY_ASSIGN(file.hash,
                                Json::requireString(hash_list, hash_type));
                    file.hash_type = hash_type;
                    break;
                }
            }
        }

        return file;
    }

    return ModPlatform::IndexedVersion{};
}
