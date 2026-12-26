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
    auto name_res = Json::requireString(object, "name");
    if (!name_res)
    {
        return Unexpected(std::move(name_res).error());
    }
    mod.name = std::move(name_res).value();

    mod.version = Json::ensureString(object, "version", u""_s);

    auto md5_res = Json::requireString(object, "md5");
    if (!md5_res)
    {
        return Unexpected(std::move(md5_res).error());
    }
    mod.md5 = std::move(md5_res).value();

    auto url_res = Json::requireString(object, "url");
    if (!url_res)
    {
        return Unexpected(std::move(url_res).error());
    }
    mod.url = std::move(url_res).value();
    return {};
}

}  // namespace

Result<> loadPack(Pack& pack, const QJsonObject& object) noexcept
{
    auto recommended_res = Json::requireString(object, "recommended");
    if (!recommended_res)
    {
        return Unexpected(std::move(recommended_res).error());
    }
    pack.recommended = std::move(recommended_res).value();

    auto latest_res = Json::requireString(object, "latest");
    if (!latest_res)
    {
        return Unexpected(std::move(latest_res).error());
    }
    pack.latest = std::move(latest_res).value();

    auto builds_res = Json::requireArray(object, "builds");
    if (!builds_res)
    {
        return Unexpected(std::move(builds_res).error());
    }
    const auto builds = std::move(builds_res).value();
    for (const auto build_raw : builds)
    {
        auto build_res = Json::requireString(build_raw);
        if (!build_res)
        {
            return Unexpected(std::move(build_res).error());
        }
        pack.builds.append(std::move(build_res).value());
    }
    return {};
}

Result<> loadPackBuild(PackBuild& build, const QJsonObject& object) noexcept
{
    auto minecraft_res = Json::requireString(object, "minecraft");
    if (!minecraft_res)
    {
        return Unexpected(std::move(minecraft_res).error());
    }
    build.minecraft = std::move(minecraft_res).value();

    auto mods_res = Json::requireArray(object, "mods");
    if (!mods_res)
    {
        return Unexpected(std::move(mods_res).error());
    }
    const auto mods = std::move(mods_res).value();
    for (const auto mod_raw : mods)
    {
        auto mod_object_res = Json::requireObject(mod_raw);
        if (!mod_object_res)
        {
            return Unexpected(std::move(mod_object_res).error());
        }
        PackBuildMod mod;
        auto load_res = loadPackBuildMod(mod, mod_object_res.value());
        if (!load_res)
        {
            return Unexpected(std::move(load_res).error());
        }
        build.mods.append(mod);
    }
    return {};
}

}  // namespace TechnicSolder
