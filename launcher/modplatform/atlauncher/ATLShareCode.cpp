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
    ShareCodeMod mod;
    PTRY_ASSIGN(mod.selected, Json::requireBoolean(object, "selected"));
    PTRY_ASSIGN(mod.name, Json::requireString(object, "name"));
    return mod;
}

[[nodiscard]] Result<ShareCode> parseShareCodeData(const QJsonObject& object)
{
    ShareCode code;
    PTRY_ASSIGN(code.pack, Json::requireString(object, "pack"));
    PTRY_ASSIGN(code.version, Json::requireString(object, "version"));
    PTRY_VAR(const auto mods, Json::requireObject(object, "mods"));
    PTRY_VAR(const auto optional, Json::requireArray(mods, "optional"));
    for (const auto mod_raw : optional)
    {
        PTRY_VAR(const auto mod_object, Json::requireObject(mod_raw));
        PTRY_VAR(auto mod, parseShareCodeMod(mod_object));
        code.mods.append(std::move(mod));
    }
    return code;
}

}  // namespace

Result<ShareCode> loadShareCode(const QJsonObject& object) noexcept
{
    PTRY_VAR(const auto is_error, Json::requireBoolean(object, "error"));
    PTRY_VAR(const auto code, Json::requireInteger(object, "code"));

    QString message;
    if (object.contains("message"_L1) && !object.value("message"_L1).isNull())
    {
        PTRY_ASSIGN(message, Json::requireString(object, "message"));
    }

    if (is_error)
    {
        return Unexpected(
            message.isEmpty()
                ? u"ATLauncher API returned an error (code %1)."_s.arg(code)
                : std::move(message));
    }

    PTRY_VAR(const auto data_object, Json::requireObject(object, "data"));
    return parseShareCodeData(data_object);
}

}  // namespace ATLauncher
