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

#pragma once

#include <QByteArray>
#include <QList>
#include <QString>
#include <QStringList>
#include <QStringView>

#include <optional>

#include "Result.h"
#include "minecraft/World.h"
#include "modplatform/ModAPI.h"
#include "modplatform/ModIndex.h"
#include "modplatform/ModTypes.h"

class MinecraftInstance;
class ModrinthAPI;
class Resource;
class ResourceFolderModel;

namespace ModPlatform
{

enum class LookupError
{
    NotFound,
    Ambiguous,
};

struct VersionMatchResult
{
    std::optional<IndexedVersion> version;
    bool blocked_by_author = false;
    QString blocked_file_id;
    bool ambiguous = false;
    QString error;
};

struct ResourceLookupResult
{
    int row = -1;
    Resource* resource = nullptr;
    LookupError error_kind = LookupError::NotFound;
    QString error;
    QStringList matches;
};

struct WorldLookupResult
{
    std::optional<World> world;
    LookupError error_kind = LookupError::NotFound;
    QString error;
    QStringList matches;
};

[[nodiscard]] QString instanceMcVersion(MinecraftInstance* instance);
[[nodiscard]] ModLoaderTypes instanceModLoaders(MinecraftInstance* instance);
[[nodiscard]] ModLoaderTypes filterSupportedLoaders(ModLoaderTypes loaders,
                                                    const ModAPI& api);

[[nodiscard]] std::optional<ModLoaderType> parseModLoader(
    QStringView name) noexcept;
[[nodiscard]] std::optional<Provider> parseProvider(QStringView name) noexcept;
[[nodiscard]] bool isNumericId(QStringView text) noexcept;
[[nodiscard]] QString projectDedupKey(const IndexedPack& pack);

[[nodiscard]] bool isVersionCompatible(Provider provider, ResourceType type,
                                       const IndexedVersion& version,
                                       QStringView mc_version,
                                       ModLoaderTypes loaders);

[[nodiscard]] VersionMatchResult selectBestVersion(
    const IndexedPack& pack, ResourceType type, QStringView mc_version,
    ModLoaderTypes loaders, QStringView requested_version = {},
    ReleaseTypes release_types = {});

[[nodiscard]] Result<QList<IndexedPack>> parseSearchResponse(
    Provider provider, const QByteArray& response, ResourceType type,
    const ModrinthAPI* api = nullptr) noexcept;

[[nodiscard]] Result<IndexedPack> parseProjectResponse(
    Provider provider, const QByteArray& response, ResourceType type,
    const ModrinthAPI* api = nullptr) noexcept;

[[nodiscard]] Result<IndexedPack> parseFlameSlugResponse(
    const QByteArray& response, QStringView slug, ResourceType type,
    bool* not_found = nullptr) noexcept;

[[nodiscard]] Result<> parseVersionsResponse(
    Provider provider, const QByteArray& response, IndexedPack& pack,
    MinecraftInstance* instance = nullptr) noexcept;

[[nodiscard]] ResourceLookupResult findResource(ResourceFolderModel& model,
                                                QStringView query);

[[nodiscard]] WorldLookupResult findWorld(const QList<World>& worlds,
                                          QStringView query);

}  // namespace ModPlatform
