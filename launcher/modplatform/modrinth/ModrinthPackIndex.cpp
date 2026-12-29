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
    const auto& source_api = api ? *api : g_modrinth_index_api;

    pack.addonId = Json::ensureString(obj, "project_id");
    if (pack.addonId.toString().isEmpty())
    {
        auto id_res = Json::requireString(obj, "id");
        if (!id_res)
        {
            return Unexpected(std::move(id_res).error());
        }
        pack.addonId = std::move(id_res).value();
    }

    pack.provider = ModPlatform::Provider::MODRINTH;
    pack.apiUrl = source_api.source().api_url;

    auto title_res = Json::requireString(obj, "title");
    if (!title_res)
    {
        return Unexpected(std::move(title_res).error());
    }
    pack.name = std::move(title_res).value();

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
        auto donate_obj_res = Json::requireObject(entry);
        if (!donate_obj_res)
        {
            return Unexpected(std::move(donate_obj_res).error());
        }
        const auto donate_obj = std::move(donate_obj_res).value();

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
        auto file_res = loadIndexedPackVersion(obj);
        if (!file_res)
        {
            return Unexpected(std::move(file_res).error());
        }
        const auto file = std::move(file_res).value();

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

    auto project_id_res = Json::requireString(obj, "project_id");
    if (!project_id_res)
    {
        return Unexpected(std::move(project_id_res).error());
    }
    file.addonId = std::move(project_id_res).value();

    auto id_res = Json::requireString(obj, "id");
    if (!id_res)
    {
        return Unexpected(std::move(id_res).error());
    }
    file.fileId = std::move(id_res).value();

    auto date_res = Json::requireString(obj, "date_published");
    if (!date_res)
    {
        return Unexpected(std::move(date_res).error());
    }
    file.date = std::move(date_res).value();

    auto version_array_res = Json::requireArray(obj, "game_versions");
    if (!version_array_res)
    {
        return Unexpected(std::move(version_array_res).error());
    }
    const auto version_array = std::move(version_array_res).value();
    if (version_array.empty())
    {
        return ModPlatform::IndexedVersion{};
    }
    for (const auto& game_version : version_array)
    {
        file.mcVersion.append(game_version.toString());
    }

    auto loaders_res = Json::requireArray(obj, "loaders");
    if (!loaders_res)
    {
        return Unexpected(std::move(loaders_res).error());
    }
    const auto loaders = std::move(loaders_res).value();
    for (const auto& loader : loaders)
    {
        file.loaders.append(loader.toString());
    }

    auto name_res = Json::requireString(obj, "name");
    if (!name_res)
    {
        return Unexpected(std::move(name_res).error());
    }
    file.version = std::move(name_res).value();

    auto version_number_res = Json::requireString(obj, "version_number");
    if (!version_number_res)
    {
        return Unexpected(std::move(version_number_res).error());
    }
    file.version_number = std::move(version_number_res).value();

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

    auto files_res = Json::requireArray(obj, "files");
    if (!files_res)
    {
        return Unexpected(std::move(files_res).error());
    }
    const auto files = std::move(files_res).value();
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
        auto entry_name_res = Json::requireString(parent, "filename");
        if (!entry_name_res)
        {
            return Unexpected(std::move(entry_name_res).error());
        }

        if (!filename.isEmpty() && entry_name_res.value().contains(filename))
        {
            selected_index = i;
            matched_preferred = true;
            break;
        }

        if (primary_index < 0)
        {
            auto primary_res = Json::requireBoolean(parent, "primary");
            if (!primary_res)
            {
                return Unexpected(std::move(primary_res).error());
            }
            if (primary_res.value())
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
        auto url_res = Json::requireString(parent, "url");
        if (!url_res)
        {
            return Unexpected(std::move(url_res).error());
        }
        file.downloadUrl = std::move(url_res).value();

        auto file_name_res = Json::requireString(parent, "filename");
        if (!file_name_res)
        {
            return Unexpected(std::move(file_name_res).error());
        }
        file.fileName = std::move(file_name_res).value();

        file.fileSize = Json::ensureInteger64(parent, "size", 0);

        bool is_primary = false;
        if (!matched_preferred)
        {
            auto primary_res = Json::requireBoolean(parent, "primary");
            if (!primary_res)
            {
                return Unexpected(std::move(primary_res).error());
            }
            is_primary = primary_res.value();
        }
        file.is_preferred =
            matched_preferred || is_primary || (files.count() == 1);

        auto hash_list_res = Json::requireObject(parent, "hashes");
        if (!hash_list_res)
        {
            return Unexpected(std::move(hash_list_res).error());
        }
        const auto hash_list = std::move(hash_list_res).value();

        if (hash_list.contains(algorithm))
        {
            auto hash_res = Json::requireString(hash_list, algorithm);
            if (!hash_res)
            {
                return Unexpected(std::move(hash_res).error());
            }
            file.hash = std::move(hash_res).value();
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
                    auto hash_res = Json::requireString(hash_list, hash_type);
                    if (!hash_res)
                    {
                        return Unexpected(std::move(hash_res).error());
                    }
                    file.hash = std::move(hash_res).value();
                    file.hash_type = hash_type;
                    break;
                }
            }
        }

        return file;
    }

    return ModPlatform::IndexedVersion{};
}
