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

namespace
{

[[nodiscard]] Result<ShareCodeMod> parseShareCodeMod(const QJsonObject& object)
{
    auto selected_res = Json::requireBoolean(object, "selected");
    if (!selected_res)
    {
        return Unexpected(std::move(selected_res).error());
    }

    auto name_res = Json::requireString(object, "name");
    if (!name_res)
    {
        return Unexpected(std::move(name_res).error());
    }

    ShareCodeMod mod;
    mod.selected = selected_res.value();
    mod.name = std::move(name_res).value();
    return mod;
}

[[nodiscard]] Result<ShareCode> parseShareCodeData(const QJsonObject& object)
{
    ShareCode code;

    auto pack_res = Json::requireString(object, "pack");
    if (!pack_res)
    {
        return Unexpected(std::move(pack_res).error());
    }
    code.pack = std::move(pack_res).value();

    auto version_res = Json::requireString(object, "version");
    if (!version_res)
    {
        return Unexpected(std::move(version_res).error());
    }
    code.version = std::move(version_res).value();

    auto mods_res = Json::requireObject(object, "mods");
    if (!mods_res)
    {
        return Unexpected(std::move(mods_res).error());
    }
    auto optional_res = Json::requireArray(mods_res.value(), "optional");
    if (!optional_res)
    {
        return Unexpected(std::move(optional_res).error());
    }
    const auto optional = std::move(optional_res).value();
    for (const auto mod_raw : optional)
    {
        auto mod_object_res = Json::requireObject(mod_raw);
        if (!mod_object_res)
        {
            return Unexpected(std::move(mod_object_res).error());
        }
        auto mod_res = parseShareCodeMod(mod_object_res.value());
        if (!mod_res)
        {
            return Unexpected(std::move(mod_res).error());
        }
        code.mods.append(std::move(mod_res).value());
    }
    return code;
}

}  // namespace

Result<ShareCode> loadShareCode(const QJsonObject& object) noexcept
{
    auto error_res = Json::requireBoolean(object, "error");
    if (!error_res)
    {
        return Unexpected(std::move(error_res).error());
    }

    auto code_res = Json::requireInteger(object, "code");
    if (!code_res)
    {
        return Unexpected(std::move(code_res).error());
    }

    QString message;
    if (object.contains("message"_L1) && !object.value("message"_L1).isNull())
    {
        auto message_res = Json::requireString(object, "message");
        if (!message_res)
        {
            return Unexpected(std::move(message_res).error());
        }
        message = std::move(message_res).value();
    }

    if (error_res.value())
    {
        return Unexpected(
            message.isEmpty()
                ? u"ATLauncher API returned an error (code %1)."_s.arg(
                      code_res.value())
                : std::move(message));
    }

    auto data_object_res = Json::requireObject(object, "data");
    if (!data_object_res)
    {
        return Unexpected(std::move(data_object_res).error());
    }
    return parseShareCodeData(data_object_res.value());
}

}  // namespace ATLauncher
