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

void loadPackBuildMod(PackBuildMod& mod, const QJsonObject& object)
{
    mod.name = Json::requireString(object, "name");
    mod.version = Json::ensureString(object, "version", u""_s);
    mod.md5 = Json::requireString(object, "md5");
    mod.url = Json::requireString(object, "url");
}

}  // namespace

void loadPack(Pack& pack, const QJsonObject& object)
{
    pack.recommended = Json::requireString(object, "recommended");
    pack.latest = Json::requireString(object, "latest");

    const auto builds = Json::requireArray(object, "builds");
    for (const auto build_raw : builds)
    {
        pack.builds.append(Json::requireString(build_raw));
    }
}

void loadPackBuild(PackBuild& build, const QJsonObject& object)
{
    build.minecraft = Json::requireString(object, "minecraft");

    const auto mods = Json::requireArray(object, "mods");
    for (const auto mod_raw : mods)
    {
        const auto mod_object = Json::requireObject(mod_raw);
        PackBuildMod mod;
        loadPackBuildMod(mod, mod_object);
        build.mods.append(mod);
    }
}

}  // namespace TechnicSolder
