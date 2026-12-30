// SPDX-License-Identifier: GPL-3.0-only
/*
 *  PolyMC - Minecraft Launcher
 *  Copyright (c) 2022 Jamie Mansfield <jmansfield@cadixdev.org>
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

#include "SolderPackManifest.h"

#include "Json.h"

using namespace Qt::StringLiterals;

namespace TechnicSolder
{

namespace
{

Result<> loadPackBuildMod(PackBuildMod& mod, const QJsonObject& object)
{
    PTRY_ASSIGN(mod.name, Json::requireString(object, "name"));
    mod.version = Json::ensureString(object, "version", u""_s);
    PTRY_ASSIGN(mod.md5, Json::requireString(object, "md5"));
    PTRY_ASSIGN(mod.url, Json::requireString(object, "url"));
    return {};
}

}  // namespace

Result<> loadPack(Pack& pack, const QJsonObject& object) noexcept
{
    PTRY_ASSIGN(pack.recommended, Json::requireString(object, "recommended"));
    PTRY_ASSIGN(pack.latest, Json::requireString(object, "latest"));
    PTRY_VAR(const auto builds, Json::requireArray(object, "builds"));
    for (const auto build_raw : builds)
    {
        PTRY_VAR(auto build, Json::requireString(build_raw));
        pack.builds.append(std::move(build));
    }
    return {};
}

Result<> loadPackBuild(PackBuild& build, const QJsonObject& object) noexcept
{
    PTRY_ASSIGN(build.minecraft, Json::requireString(object, "minecraft"));
    PTRY_VAR(const auto mods, Json::requireArray(object, "mods"));
    for (const auto mod_raw : mods)
    {
        PTRY_VAR(const auto mod_object, Json::requireObject(mod_raw));
        PackBuildMod mod;
        PTRY(loadPackBuildMod(mod, mod_object));
        build.mods.append(mod);
    }
    return {};
}

}  // namespace TechnicSolder
