// SPDX-License-Identifier: GPL-3.0-only
/*
 *  PolyMC - Minecraft Launcher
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

#include "ContentUtils.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonParseError>

#include <array>
#include <utility>

#include "Json.h"
#include "Version.h"
#include "minecraft/Component.h"
#include "minecraft/MinecraftInstance.h"
#include "minecraft/PackProfile.h"
#include "minecraft/mod/Mod.h"
#include "minecraft/mod/Resource.h"
#include "minecraft/mod/ResourceFolderModel.h"
#include "modplatform/flame/FlameAPI.h"
#include "modplatform/flame/FlameModIndex.h"
#include "modplatform/modrinth/ModrinthAPI.h"
#include "modplatform/modrinth/ModrinthPackIndex.h"
#include "modplatform/modrinth/ModrinthSource.h"

using namespace Qt::StringLiterals;

namespace ModPlatform
{

namespace
{

bool matchesMcVersion(Provider provider, const IndexedVersion& version,
                      QStringView mc_version)
{
    if (mc_version.isEmpty())
    {
        return true;
    }
    const QString raw = mc_version.toString();
    if (version.mcVersion.contains(raw))
    {
        return true;
    }
    if (provider == Provider::MODRINTH)
    {
        const QString mapped = ModrinthAPI::mapMCVersion(Version(raw));
        if (mapped != raw && version.mcVersion.contains(mapped))
        {
            return true;
        }
    }
    return false;
}

bool matchesLoaders(Provider provider, ResourceType type,
                    const IndexedVersion& version, ModLoaderTypes loaders)
{
    if (provider == Provider::MODRINTH && type == DataPack)
    {
        if (version.loaders.isEmpty())
        {
            return true;
        }
        return version.loaders.contains("datapack"_L1, Qt::CaseInsensitive) ||
               version.loaders.contains("minecraft"_L1, Qt::CaseInsensitive);
    }

    if (type != Mod || loaders == Unspecified)
    {
        return true;
    }

    if (provider == Provider::FLAME)
    {
        return FlameAPI::supportsLoaders(version, loaders);
    }

    const auto loader_strings = ModrinthAPI::getModLoaderStrings(loaders);
    if (loader_strings.isEmpty())
    {
        return true;
    }
    for (const auto& remote_loader : version.loaders)
    {
        if (loader_strings.contains(remote_loader))
        {
            return true;
        }
    }
    return false;
}

bool matchesModrinthProjectType(QStringView actual_type, ResourceType expected)
{
    if (actual_type.isEmpty())
    {
        return true;
    }
    const QString expected_type = ModrinthAPI::getProjectType(expected);
    if (actual_type.compare(expected_type, Qt::CaseInsensitive) == 0)
    {
        return true;
    }
    // Modrinth allows projects of type "mod" to also publish datapack versions
    if (expected == DataPack &&
        actual_type.compare("mod"_L1, Qt::CaseInsensitive) == 0)
    {
        return true;
    }
    return false;
}

QString resourceTypeDisplayName(ResourceType type)
{
    switch (type)
    {
        case Mod:
            return u"mod"_s;
        case ResourcePack:
            return u"resource pack"_s;
        case ShaderPack:
            return u"shader pack"_s;
        case DataPack:
            return u"data pack"_s;
    }
    return u"content"_s;
}

Result<QJsonDocument> parseJsonDocument(const QByteArray& response) noexcept
{
    QJsonParseError parse_error{};
    const QJsonDocument doc = QJsonDocument::fromJson(response, &parse_error);
    if (parse_error.error != QJsonParseError::NoError)
    {
        return Unexpected(u"Invalid JSON response: %1"_s.arg(
            parse_error.errorString()));
    }
    return doc;
}

Result<QJsonObject> parseJsonObject(const QByteArray& response) noexcept
{
    auto doc_res = parseJsonDocument(response);
    if (!doc_res)
    {
        return Unexpected(std::move(doc_res).error());
    }
    return Json::requireObject(doc_res.value());
}

PackProfile* loadedPackProfile(MinecraftInstance* instance)
{
    auto* profile = instance ? instance->getPackProfile() : nullptr;
    if (profile)
    {
        (void)profile->ensureLoaded();
    }
    return profile;
}

ResourceLookupResult makeResourceMatchResult(const QList<int>& rows,
                                             ResourceFolderModel& model,
                                             QStringView query)
{
    ResourceLookupResult res;
    if (rows.size() == 1)
    {
        res.row = rows.first();
        res.resource = model.at(res.row);
        return res;
    }
    res.error_kind = LookupError::Ambiguous;
    for (const int row : rows)
    {
        res.matches.append(model.at(row)->fileinfo().fileName());
    }
    res.error = u"Ambiguous match for '%1': %2"_s.arg(
        query.toString(), res.matches.join(u", "_s));
    return res;
}

}  // namespace

QString instanceMcVersion(MinecraftInstance* instance)
{
    const auto* profile = loadedPackProfile(instance);
    if (!profile)
    {
        return {};
    }
    QString version = profile->getComponentVersion(u"net.minecraft"_s);
    if (version.isEmpty())
    {
        if (const Component* mc = profile->getComponent(u"net.minecraft"_s))
        {
            version = mc->m_version;
        }
    }
    return version;
}

ModLoaderTypes instanceModLoaders(MinecraftInstance* instance)
{
    const auto* profile = loadedPackProfile(instance);
    return profile ? profile->getModLoaders() : Unspecified;
}

ModLoaderTypes filterSupportedLoaders(ModLoaderTypes loaders,
                                      const ModAPI& api)
{
    ModLoaderTypes supported = Unspecified;
    for (const auto loader : ModAPI::allModLoaders())
    {
        if (loaders.testFlag(loader) && api.supportsModLoader(loader))
        {
            supported |= loader;
        }
    }
    return supported;
}

std::optional<ModLoaderType> parseModLoader(QStringView name) noexcept
{
    const QStringView trimmed = name.trimmed();
    if (trimmed.isEmpty())
    {
        return std::nullopt;
    }
    for (const auto loader : ModAPI::allModLoaders())
    {
        if (trimmed.compare(ModAPI::getModLoaderString(loader),
                            Qt::CaseInsensitive) == 0)
        {
            return loader;
        }
    }
    return std::nullopt;
}

std::optional<Provider> parseProvider(QStringView name) noexcept
{
    const QStringView trimmed = name.trimmed();
    if (trimmed.compare("modrinth"_L1, Qt::CaseInsensitive) == 0)
    {
        return Provider::MODRINTH;
    }
    if (trimmed.compare("curseforge"_L1, Qt::CaseInsensitive) == 0 ||
        trimmed.compare("flame"_L1, Qt::CaseInsensitive) == 0 ||
        trimmed.compare("cf"_L1, Qt::CaseInsensitive) == 0)
    {
        return Provider::FLAME;
    }
    return std::nullopt;
}

bool isNumericId(QStringView text) noexcept
{
    const QStringView trimmed = text.trimmed();
    if (trimmed.isEmpty())
    {
        return false;
    }
    for (const QChar ch : trimmed)
    {
        if (ch < u'0' || ch > u'9')
        {
            return false;
        }
    }
    return true;
}

QString projectDedupKey(const IndexedPack& pack)
{
    return u"%1:%2:%3"_s.arg(
        QString::number(static_cast<int>(pack.provider)),
        Modrinth::normalizeApiUrl(pack.apiUrl), pack.addonId.toString());
}

bool isVersionCompatible(Provider provider, ResourceType type,
                         const IndexedVersion& version, QStringView mc_version,
                         ModLoaderTypes loaders)
{
    if (provider == Provider::FLAME && version.downloadUrl.isEmpty())
    {
        return false;
    }
    if (!matchesMcVersion(provider, version, mc_version))
    {
        return false;
    }
    return matchesLoaders(provider, type, version, loaders);
}

VersionMatchResult selectBestVersion(const IndexedPack& pack, ResourceType type,
                                     QStringView mc_version,
                                     ModLoaderTypes loaders,
                                     QStringView requested_version,
                                     ReleaseTypes release_types)
{
    VersionMatchResult result;
    const QStringView trimmed_req = requested_version.trimmed();

    if (!trimmed_req.isEmpty())
    {
        QList<const IndexedVersion*> id_matches;
        QList<const IndexedVersion*> label_matches;
        for (const auto& candidate : pack.versions)
        {
            if (candidate.fileId.toString().compare(trimmed_req,
                                                    Qt::CaseInsensitive) == 0)
            {
                id_matches.append(&candidate);
            }
            else if ((!candidate.version_number.isEmpty() &&
                      candidate.version_number.compare(
                          trimmed_req, Qt::CaseInsensitive) == 0) ||
                     candidate.version.compare(trimmed_req,
                                               Qt::CaseInsensitive) == 0)
            {
                label_matches.append(&candidate);
            }
        }

        QList<const IndexedVersion*> matches =
            !id_matches.isEmpty() ? id_matches : label_matches;
        if (matches.size() > 1)
        {
            QList<const IndexedVersion*> compatible;
            for (const auto* candidate : std::as_const(matches))
            {
                if (matchesMcVersion(pack.provider, *candidate, mc_version) &&
                    matchesLoaders(pack.provider, type, *candidate, loaders))
                {
                    compatible.append(candidate);
                }
            }
            if (!compatible.isEmpty())
            {
                matches = compatible;
            }
        }

        if (matches.isEmpty())
        {
            result.error = u"Version '%1' was not found for '%2'."_s.arg(
                trimmed_req.toString(), pack.name);
            return result;
        }
        if (matches.size() > 1)
        {
            result.ambiguous = true;
            result.error =
                u"Version '%1' matches multiple files for '%2'; specify a "
                "file/version ID instead."_s.arg(trimmed_req.toString(),
                                                 pack.name);
            return result;
        }

        const IndexedVersion& chosen = *matches.first();
        if (chosen.downloadUrl.isEmpty())
        {
            result.blocked_by_author = true;
            result.blocked_file_id = chosen.fileId.toString();
            result.error =
                u"The author has disabled downloads from third-party "
                "launchers."_s;
            return result;
        }
        result.version = chosen;
        return result;
    }

    for (const auto& candidate : pack.versions)
    {
        if (release_types && !release_types.testFlag(candidate.version_type))
        {
            continue;
        }
        if (!matchesMcVersion(pack.provider, candidate, mc_version) ||
            !matchesLoaders(pack.provider, type, candidate, loaders))
        {
            continue;
        }
        if (candidate.downloadUrl.isEmpty())
        {
            if (!result.blocked_by_author)
            {
                result.blocked_by_author = true;
                result.blocked_file_id = candidate.fileId.toString();
            }
            continue;
        }
        result.version = candidate;
        return result;
    }

    if (result.blocked_by_author)
    {
        result.error =
            u"The author has disabled downloads from third-party launchers."_s;
        return result;
    }

    if (!mc_version.isEmpty())
    {
        result.error = u"No compatible version found for '%1' (Minecraft %2)."_s
                           .arg(pack.name, mc_version.toString());
    }
    else
    {
        result.error = u"No compatible version found for '%1'."_s.arg(pack.name);
    }
    return result;
}

Result<QList<IndexedPack>> parseSearchResponse(Provider provider,
                                               const QByteArray& response,
                                               ResourceType type,
                                               const ModrinthAPI* api) noexcept
{
    auto obj_res = parseJsonObject(response);
    if (!obj_res)
    {
        return Unexpected(std::move(obj_res).error());
    }

    const QJsonArray items =
        provider == Provider::MODRINTH
            ? Json::ensureArray(obj_res.value(), "hits")
            : Json::ensureArray(obj_res.value(), "data");

    QList<IndexedPack> packs;
    packs.reserve(items.size());
    for (const auto& entry : items)
    {
        if (!entry.isObject())
        {
            continue;
        }
        QJsonObject pack_obj = entry.toObject();
        IndexedPack pack;
        const Result<> load_res =
            provider == Provider::MODRINTH
                ? Modrinth::loadIndexedPack(pack, pack_obj, type, api)
                : FlameMod::loadIndexedPack(pack, pack_obj);
        if (load_res)
        {
            packs.append(std::move(pack));
        }
    }
    return packs;
}

Result<IndexedPack> parseProjectResponse(Provider provider,
                                         const QByteArray& response,
                                         ResourceType type,
                                         const ModrinthAPI* api) noexcept
{
    auto obj_res = parseJsonObject(response);
    if (!obj_res)
    {
        return Unexpected(std::move(obj_res).error());
    }

    IndexedPack pack;
    if (provider == Provider::MODRINTH)
    {
        const QJsonObject& obj = obj_res.value();
        const QString actual_type = Json::ensureString(obj, "project_type");
        if (!matchesModrinthProjectType(actual_type, type))
        {
            return Unexpected(
                u"Project is a '%1', not a %2."_s.arg(
                    actual_type, resourceTypeDisplayName(type)));
        }
        if (auto load_res = Modrinth::loadIndexedPack(pack, obj, type, api);
            !load_res)
        {
            return Unexpected(std::move(load_res).error());
        }
        return pack;
    }

    auto data_res = Json::requireObject(obj_res.value(), "data");
    if (!data_res)
    {
        return Unexpected(std::move(data_res).error());
    }
    QJsonObject data_obj = std::move(data_res).value();
    const int class_id = Json::ensureInteger(data_obj, "classId", 0);
    if (class_id != 0 && class_id != FlameAPI::getClassId(type))
    {
        return Unexpected(u"Project classId %1 does not match %2."_s.arg(
            QString::number(class_id), resourceTypeDisplayName(type)));
    }
    if (auto load_res = FlameMod::loadIndexedPack(pack, data_obj); !load_res)
    {
        return Unexpected(std::move(load_res).error());
    }
    return pack;
}

Result<IndexedPack> parseFlameSlugResponse(const QByteArray& response,
                                           QStringView slug, ResourceType type,
                                           bool* not_found) noexcept
{
    if (not_found)
    {
        *not_found = false;
    }
    auto packs_res = parseSearchResponse(Provider::FLAME, response, type);
    if (!packs_res)
    {
        return Unexpected(std::move(packs_res).error());
    }

    QList<IndexedPack> matches;
    for (auto& pack : packs_res.value())
    {
        if (pack.slug.compare(slug, Qt::CaseInsensitive) == 0)
        {
            matches.append(std::move(pack));
        }
    }

    if (matches.isEmpty())
    {
        if (not_found)
        {
            *not_found = true;
        }
        return Unexpected(
            u"CurseForge project '%1' was not found."_s.arg(slug.toString()));
    }
    if (matches.size() > 1)
    {
        QStringList ids;
        for (const auto& match : std::as_const(matches))
        {
            ids.append(match.addonId.toString());
        }
        return Unexpected(
            u"CurseForge slug '%1' matched multiple projects (%2); specify a "
            "numeric project ID."_s.arg(slug.toString(), ids.join(u", "_s)));
    }
    return std::move(matches.first());
}

Result<> parseVersionsResponse(Provider provider, const QByteArray& response,
                               IndexedPack& pack,
                               MinecraftInstance* instance) noexcept
{
    if (provider == Provider::MODRINTH)
    {
        auto doc_res = parseJsonDocument(response);
        if (!doc_res)
        {
            return Unexpected(std::move(doc_res).error());
        }
        auto arr_res = Json::requireArray(doc_res.value());
        if (!arr_res)
        {
            return Unexpected(std::move(arr_res).error());
        }
        return Modrinth::loadIndexedPackVersions(pack, arr_res.value(),
                                                 instance);
    }

    auto obj_res = parseJsonObject(response);
    if (!obj_res)
    {
        return Unexpected(std::move(obj_res).error());
    }
    auto arr_res = Json::requireArray(obj_res.value(), "data");
    if (!arr_res)
    {
        return Unexpected(std::move(arr_res).error());
    }
    QJsonArray arr = std::move(arr_res).value();
    return FlameMod::loadIndexedPackVersions(pack, arr, instance);
}

ResourceLookupResult findResource(ResourceFolderModel& model, QStringView query)
{
    ResourceLookupResult res;
    const QStringView trimmed = query.trimmed();
    if (trimmed.isEmpty())
    {
        res.error = u"Empty content identifier."_s;
        return res;
    }

    const QString raw = trimmed.toString();
    const QString stripped_query = Resource::stripDisabledSuffix(raw);

    // Priority order: exact filename, base filename, slug, project/mod ID, name
    std::array<QList<int>, 5> buckets;
    for (int i = 0; i < model.rowCount(); ++i)
    {
        const Resource* item = model.at(i);
        if (!item || item->status() == ModStatus::NotInstalled)
        {
            continue;
        }
        const QString file_name = item->fileinfo().fileName();
        if (file_name == raw)
        {
            buckets[0].append(i);
        }
        else if (Resource::stripDisabledSuffix(file_name) == stripped_query)
        {
            buckets[1].append(i);
        }

        bool matched_id = false;
        if (const auto metadata = item->metadata())
        {
            if (!metadata->slug.isEmpty() &&
                metadata->slug.compare(trimmed, Qt::CaseInsensitive) == 0)
            {
                buckets[2].append(i);
            }
            const QString project_id = metadata->project_id.toString();
            if (!project_id.isEmpty() &&
                project_id.compare(trimmed, Qt::CaseInsensitive) == 0)
            {
                buckets[3].append(i);
                matched_id = true;
            }
        }
        if (!matched_id)
        {
            if (const auto* mod = qobject_cast<const ::Mod*>(item))
            {
                const QString& mod_id = mod->details().mod_id;
                if (!mod_id.isEmpty() &&
                    mod_id.compare(trimmed, Qt::CaseInsensitive) == 0)
                {
                    buckets[3].append(i);
                }
            }
        }
        if (item->name().compare(trimmed, Qt::CaseInsensitive) == 0)
        {
            buckets[4].append(i);
        }
    }

    for (const auto& rows : buckets)
    {
        if (!rows.isEmpty())
        {
            return makeResourceMatchResult(rows, model, trimmed);
        }
    }

    res.error_kind = LookupError::NotFound;
    res.error = u"Content '%1' was not found."_s.arg(raw);
    return res;
}

WorldLookupResult findWorld(const QList<World>& worlds, QStringView query)
{
    WorldLookupResult res;
    const QStringView trimmed = query.trimmed();
    if (trimmed.isEmpty())
    {
        res.error = u"Empty world name."_s;
        return res;
    }

    // 1. Exact folder name match (folder names are unique within saves/)
    for (const auto& world : worlds)
    {
        if (world.folderName() == trimmed)
        {
            res.world = world;
            return res;
        }
    }

    // 2. Display name match (case-insensitive); multiple matches are ambiguous
    QList<const World*> name_matches;
    for (const auto& world : worlds)
    {
        if (world.name().compare(trimmed, Qt::CaseInsensitive) == 0)
        {
            name_matches.append(&world);
        }
    }
    if (name_matches.size() == 1)
    {
        res.world = *name_matches.first();
        return res;
    }
    if (name_matches.size() > 1)
    {
        res.error_kind = LookupError::Ambiguous;
        for (const auto* match : std::as_const(name_matches))
        {
            res.matches.append(match->folderName());
        }
        res.error = u"Ambiguous world name '%1'; specify folder name (%2)."_s
                        .arg(trimmed.toString(), res.matches.join(u", "_s));
        return res;
    }

    res.error_kind = LookupError::NotFound;
    res.error = u"World '%1' was not found."_s.arg(trimmed.toString());
    return res;
}

}  // namespace ModPlatform
