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

#include "ATLShareCode.h"

#include "Json.h"

using namespace Qt::StringLiterals;

namespace ATLauncher
{

static Result<> loadShareCodeMod(ShareCodeMod& mod, const QJsonObject& object)
{
    auto selected_res = Json::requireBoolean(object, "selected");
    if (!selected_res)
    {
        return std::unexpected(std::move(selected_res).error());
    }
    mod.selected = *selected_res;

    auto name_res = Json::requireString(object, "name");
    if (!name_res)
    {
        return std::unexpected(std::move(name_res).error());
    }
    mod.name = *std::move(name_res);
    return {};
}

static Result<> loadShareCode(ShareCode& code, const QJsonObject& object)
{
    auto pack_res = Json::requireString(object, "pack");
    if (!pack_res)
    {
        return std::unexpected(std::move(pack_res).error());
    }
    code.pack = *std::move(pack_res);

    auto version_res = Json::requireString(object, "version");
    if (!version_res)
    {
        return std::unexpected(std::move(version_res).error());
    }
    code.version = *std::move(version_res);

    auto mods_res = Json::requireObject(object, "mods");
    if (!mods_res)
    {
        return std::unexpected(std::move(mods_res).error());
    }
    auto optional_res = Json::requireArray(*mods_res, "optional");
    if (!optional_res)
    {
        return std::unexpected(std::move(optional_res).error());
    }
    const auto optional = *std::move(optional_res);
    for (const auto mod_raw : optional)
    {
        auto mod_object_res = Json::requireObject(mod_raw);
        if (!mod_object_res)
        {
            return std::unexpected(std::move(mod_object_res).error());
        }
        ShareCodeMod mod;
        auto load_res = loadShareCodeMod(mod, *mod_object_res);
        if (!load_res)
        {
            return std::unexpected(std::move(load_res).error());
        }
        code.mods.append(mod);
    }
    return {};
}

Result<> loadShareCodeResponse(ShareCodeResponse& response,
                               const QJsonObject& object) noexcept
{
    auto error_res = Json::requireBoolean(object, "error");
    if (!error_res)
    {
        return std::unexpected(std::move(error_res).error());
    }
    response.error = *error_res;

    auto code_res = Json::requireInteger(object, "code");
    if (!code_res)
    {
        return std::unexpected(std::move(code_res).error());
    }
    response.code = *code_res;

    if (object.contains(u"message"_s) && !object.value(u"message"_s).isNull())
    {
        auto message_res = Json::requireString(object, "message");
        if (!message_res)
        {
            return std::unexpected(std::move(message_res).error());
        }
        response.message = *std::move(message_res);
    }

    if (!response.error)
    {
        auto data_object_res = Json::requireObject(object, "data");
        if (!data_object_res)
        {
            return std::unexpected(std::move(data_object_res).error());
        }
        auto load_res = loadShareCode(response.data, *data_object_res);
        if (!load_res)
        {
            return std::unexpected(std::move(load_res).error());
        }
    }
    return {};
}

}  // namespace ATLauncher
