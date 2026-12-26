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

static ModrinthAPI modrinthIndexApi;
static ModPlatform::ProviderCapabilities ModrinthIndexProviderCaps;

namespace
{

bool isNewerModrinthVersion(const ModPlatform::IndexedVersion& a,
                            const ModPlatform::IndexedVersion& b)
{
    // dates are in RFC 3339 format
    return a.date > b.date;
}

}  // namespace

void Modrinth::loadIndexedPack(ModPlatform::IndexedPack& pack, QJsonObject& obj,
                               ModAPI::ResourceType /*type*/,
                               const ModrinthAPI* api)
{
    const auto& source_api = api ? *api : modrinthIndexApi;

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

    ModPlatform::ModpackAuthor modAuthor;
    modAuthor.name =
        Json::ensureString(obj, "author", QObject::tr("No author(s)"));
    modAuthor.url = source_api.getAuthorURL(modAuthor.name);
    pack.authors.append(modAuthor);

    // Modrinth can have more data than what's provided by the basic search :)
    pack.extraDataLoaded = false;
}

void Modrinth::loadExtraPackData(ModPlatform::IndexedPack& pack,
                                 QJsonObject& obj)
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

    auto donate_arr = Json::ensureArray(obj, "donation_urls");
    for (auto d : std::as_const(donate_arr))
    {
        auto d_obj = Json::requireObject(d);

        ModPlatform::DonationData donate;

        donate.id = Json::ensureString(d_obj, "id");
        donate.platform = Json::ensureString(d_obj, "platform");
        donate.url = Json::ensureString(d_obj, "url");

        pack.extraData.donate.append(donate);
    }

    pack.extraData.body = Json::ensureString(obj, "body");

    pack.extraDataLoaded = true;
}

void Modrinth::loadIndexedPackVersions(ModPlatform::IndexedPack& pack,
                                       QJsonArray& arr,
                                       BaseInstance* /*inst*/)
{
    QVector<ModPlatform::IndexedVersion> unsortedVersions;

    for (auto versionIter : arr)
    {
        auto obj = versionIter.toObject();
        auto file = loadIndexedPackVersion(obj);

        if (file.fileId.isValid())
        {  // Heuristic to check if the returned value
           // is valid
            unsortedVersions.append(file);
        }
    }
    std::sort(unsortedVersions.begin(), unsortedVersions.end(),
              isNewerModrinthVersion);
    pack.versions = unsortedVersions;
    pack.versionsLoaded = true;
}

ModPlatform::IndexedVersion Modrinth::loadIndexedPackVersion(
    QJsonObject& obj, QString preferred_hash_type, QString preferred_file_name)
{
    ModPlatform::IndexedVersion file;

    file.addonId = Json::requireString(obj, "project_id");
    file.fileId = Json::requireString(obj, "id");
    file.date = Json::requireString(obj, "date_published");
    auto versionArray = Json::requireArray(obj, "game_versions");
    if (versionArray.empty())
    {
        return {};
    }
    for (auto mcVer : std::as_const(versionArray))
    {
        file.mcVersion.append(mcVer.toString());
    }
    auto loaders = Json::requireArray(obj, "loaders");
    for (auto loader : std::as_const(loaders))
    {
        file.loaders.append(loader.toString());
    }
    file.version = Json::requireString(obj, "name");
    file.version_number = Json::requireString(obj, "version_number");
    // Modrinth sends null for versions without a changelog
    file.changelog = Json::ensureString(obj, "changelog", u""_s);

    auto dependencies = Json::ensureArray(obj, "dependencies");
    for (const auto& value : std::as_const(dependencies))
    {
        auto dependency_obj = value.toObject();

        ModPlatform::Dependency dependency;
        auto type = Json::ensureString(dependency_obj, "dependency_type");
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
        auto external_name =
            Json::ensureString(dependency_obj, "external_name", u""_s);
        if (!external_name.isEmpty())
        {
            dependency.name = external_name;
        }
        dependency.url = Json::ensureString(dependency_obj, "external_url", u""_s);

        file.dependencies.append(dependency);
    }

    auto files = Json::requireArray(obj, "files");
    if (files.isEmpty())
    {
        return {};
    }
    int selected_index = -1;
    int primary_index = -1;
    bool matched_preferred = false;

    // Find correct file (needed in cases where one version may have multiple
    // files). Prefer an explicit preferred_file_name match, then the primary
    // file, defaulting to the last file if neither is found.
    for (int i = 0; i < files.count(); ++i)
    {
        auto parent = files[i].toObject();
        auto fileName = Json::requireString(parent, "filename");

        if (!preferred_file_name.isEmpty() &&
            fileName.contains(preferred_file_name))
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

    auto parent = files[selected_index].toObject();
    if (parent.contains(u"url"_s))
    {
        file.downloadUrl = Json::requireString(parent, "url");
        file.fileName = Json::requireString(parent, "filename");
        file.fileSize = Json::ensureInteger64(parent, "size", 0);
        file.is_preferred = matched_preferred ||
                            Json::requireBoolean(parent, "primary") ||
                            (files.count() == 1);
        auto hash_list = Json::requireObject(parent, "hashes");

        if (hash_list.contains(preferred_hash_type))
        {
            file.hash = Json::requireString(hash_list, preferred_hash_type);
            file.hash_type = preferred_hash_type;
        }
        else
        {
            auto hash_types = ModrinthIndexProviderCaps.hashType(
                ModPlatform::Provider::MODRINTH);
            for (auto& hash_type : hash_types)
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
