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

#include "modplatform/ModIndex.h"
#include "modplatform/ModAPI.h"

#include "BaseInstance.h"
#include "QObjectPtr.h"
#include "Result.h"
#include <QJsonArray>
#include <QJsonObject>
#include <QNetworkAccessManager>
#include <QString>

class ModrinthAPI;

namespace Modrinth
{

// api is the source the pack came from, official Modrinth if null
[[nodiscard]] Result<> loadIndexedPack(ModPlatform::IndexedPack& pack,
                                       const QJsonObject& obj,
                                       ModAPI::ResourceType type = ModAPI::Mod,
                                       const ModrinthAPI* api = nullptr);
[[nodiscard]] Result<> loadExtraPackData(ModPlatform::IndexedPack& pack,
                                         const QJsonObject& obj);
[[nodiscard]] Result<> loadIndexedPackVersions(ModPlatform::IndexedPack& pack,
                                               const QJsonArray& arr,
                                               BaseInstance* inst);

[[nodiscard]] Result<ModPlatform::IndexedVersion> loadIndexedPackVersion(
    const QJsonObject& obj,
    const QString& algorithm = QStringLiteral("sha512"),
    const QString& filename = QStringLiteral(""));

}  // namespace Modrinth
