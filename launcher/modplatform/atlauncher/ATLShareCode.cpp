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

static void loadShareCodeMod(ShareCodeMod& mod, const QJsonObject& object)
{
    mod.selected = Json::requireBoolean(object, "selected");
    mod.name = Json::requireString(object, "name");
}

static void loadShareCode(ShareCode& code, const QJsonObject& object)
{
    code.pack = Json::requireString(object, "pack");
    code.version = Json::requireString(object, "version");

    const auto mods = Json::requireObject(object, "mods");
    const auto optional = Json::requireArray(mods, "optional");
    for (const auto mod_raw : optional)
    {
        const auto mod_object = Json::requireObject(mod_raw);
        ShareCodeMod mod;
        loadShareCodeMod(mod, mod_object);
        code.mods.append(mod);
    }
}

void loadShareCodeResponse(ShareCodeResponse& response, QJsonObject& object)
{
    response.error = Json::requireBoolean(object, "error");
    response.code = Json::requireInteger(object, "code");

    if (object.contains(u"message"_s) && !object.value(u"message"_s).isNull())
    {
        response.message = Json::requireString(object, "message");
    }

    if (!response.error)
    {
        const auto data_object = Json::requireObject(object, "data");
        loadShareCode(response.data, data_object);
    }
}

}  // namespace ATLauncher
