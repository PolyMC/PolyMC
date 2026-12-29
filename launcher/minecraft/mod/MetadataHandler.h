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

#pragma once

#include <QDir>
#include <QString>
#include <QVariant>
#include <optional>

#include "Result.h"
#include "modplatform/ModIndex.h"
#include "modplatform/packwiz/Packwiz.h"

/* Abstraction file for easily changing the way metadata is stored / handled */
namespace Metadata
{
using ModStruct = Packwiz::V1::Mod;

[[nodiscard]] inline Result<ModStruct> create(
    const QDir& dir, const ModPlatform::IndexedPack& pack,
    const ModPlatform::IndexedVersion& version)
{
    return Packwiz::V1::createModFormat(dir, pack, version);
}

[[nodiscard]] inline Result<> update(const QDir& dir, const ModStruct& mod)
{
    return Packwiz::V1::updateModIndex(dir, mod);
}

[[nodiscard]] inline Result<> remove(const QDir& dir, const QString& slug)
{
    return Packwiz::V1::deleteModIndex(dir, slug);
}

[[nodiscard]] inline Result<ModStruct> get(const QDir& dir, const QString& slug)
{
    return Packwiz::V1::getIndexForMod(dir, slug);
}

[[nodiscard]] inline Result<std::optional<ModStruct>> get(const QDir& dir,
                                                          const QVariant& id)
{
    return Packwiz::V1::getIndexForMod(dir, id);
}
}  // namespace Metadata
