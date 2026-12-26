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
 *
 * This file incorporates work covered by the following copyright and
 * permission notice:
 *
 *      Copyright 2020-2021 Jamie Mansfield <jmansfield@cadixdev.org>
 *      Copyright 2021 Petr Mrazek <peterix@gmail.com>
 *
 *      Licensed under the Apache License, Version 2.0 (the "License");
 *      you may not use this file except in compliance with the License.
 *      You may obtain a copy of the License at
 *
 *          http://www.apache.org/licenses/LICENSE-2.0
 *
 *      Unless required by applicable law or agreed to in writing, software
 *      distributed under the License is distributed on an "AS IS" BASIS,
 *      WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
 *      See the License for the specific language governing permissions and
 *      limitations under the License.
 */

#include "ATLPackManifest.h"

#include <utility>

#include "Json.h"

using namespace Qt::StringLiterals;

static ATLauncher::DownloadType parseDownloadType(const QString& rawType)
{
    if (rawType == QLatin1String("server"))
    {
        return ATLauncher::DownloadType::Server;
    }
    else if (rawType == QLatin1String("browser"))
    {
        return ATLauncher::DownloadType::Browser;
    }
    else if (rawType == QLatin1String("direct"))
    {
        return ATLauncher::DownloadType::Direct;
    }

    return ATLauncher::DownloadType::Unknown;
}

static ATLauncher::ModType parseModType(const QString& rawType)
{
    // See https://wiki.atlauncher.com/mod_types
    if (rawType == QLatin1String("root"))
    {
        return ATLauncher::ModType::Root;
    }
    else if (rawType == QLatin1String("forge"))
    {
        return ATLauncher::ModType::Forge;
    }
    else if (rawType == QLatin1String("jar"))
    {
        return ATLauncher::ModType::Jar;
    }
    else if (rawType == QLatin1String("mods"))
    {
        return ATLauncher::ModType::Mods;
    }
    else if (rawType == QLatin1String("flan"))
    {
        return ATLauncher::ModType::Flan;
    }
    else if (rawType == QLatin1String("dependency") ||
             rawType == QLatin1String("depandency"))
    {
        return ATLauncher::ModType::Dependency;
    }
    else if (rawType == QLatin1String("ic2lib"))
    {
        return ATLauncher::ModType::Ic2Lib;
    }
    else if (rawType == QLatin1String("denlib"))
    {
        return ATLauncher::ModType::DenLib;
    }
    else if (rawType == QLatin1String("coremods"))
    {
        return ATLauncher::ModType::Coremods;
    }
    else if (rawType == QLatin1String("mcpc"))
    {
        return ATLauncher::ModType::MCPC;
    }
    else if (rawType == QLatin1String("plugins"))
    {
        return ATLauncher::ModType::Plugins;
    }
    else if (rawType == QLatin1String("extract"))
    {
        return ATLauncher::ModType::Extract;
    }
    else if (rawType == QLatin1String("decomp"))
    {
        return ATLauncher::ModType::Decomp;
    }
    else if (rawType == QLatin1String("texturepack"))
    {
        return ATLauncher::ModType::TexturePack;
    }
    else if (rawType == QLatin1String("resourcepack"))
    {
        return ATLauncher::ModType::ResourcePack;
    }
    else if (rawType == QLatin1String("shaderpack"))
    {
        return ATLauncher::ModType::ShaderPack;
    }
    else if (rawType == QLatin1String("texturepackextract"))
    {
        return ATLauncher::ModType::TexturePackExtract;
    }
    else if (rawType == QLatin1String("resourcepackextract"))
    {
        return ATLauncher::ModType::ResourcePackExtract;
    }
    else if (rawType == QLatin1String("millenaire"))
    {
        return ATLauncher::ModType::Millenaire;
    }

    return ATLauncher::ModType::Unknown;
}

static void loadVersionLoader(ATLauncher::VersionLoader& p, QJsonObject& obj)
{
    p.type = Json::requireString(obj, "type");
    p.choose = Json::ensureBoolean(obj, "choose", false);

    auto metadata = Json::requireObject(obj, "metadata");
    p.latest = Json::ensureBoolean(metadata, "latest", false);
    p.recommended = Json::ensureBoolean(metadata, "recommended", false);

    // Minecraft Forge, and NeoForge which describes its version the same way
    if (p.type == "forge"_L1 || p.type == "neoforge"_L1)
    {
        p.version = Json::ensureString(metadata, "version", u""_s);
    }

    // Fabric Loader
    if (p.type == "fabric"_L1)
    {
        p.version = Json::ensureString(metadata, "loader", u""_s);
    }
}

static void loadVersionLibrary(ATLauncher::VersionLibrary& p, QJsonObject& obj)
{
    p.url = Json::requireString(obj, "url");
    p.file = Json::requireString(obj, "file");
    p.md5 = Json::requireString(obj, "md5");

    p.download_raw = Json::requireString(obj, "download");
    p.download = parseDownloadType(p.download_raw);

    p.server = Json::ensureString(obj, "server", u""_s);
}

static void loadVersionConfigs(ATLauncher::VersionConfigs& p, QJsonObject& obj)
{
    p.filesize = Json::requireInteger(obj, "filesize");
    p.sha1 = Json::requireString(obj, "sha1");
}

static void loadVersionMod(ATLauncher::VersionMod& p, QJsonObject& obj)
{
    p.name = Json::requireString(obj, "name");
    p.version = Json::requireString(obj, "version");
    p.url = Json::requireString(obj, "url");
    p.file = Json::requireString(obj, "file");
    p.md5 = Json::ensureString(obj, "md5", u""_s);
    p.filesize = Json::ensureInteger64(obj, "filesize", 0);

    p.download_raw = Json::requireString(obj, "download");
    p.download = parseDownloadType(p.download_raw);

    p.type_raw = Json::requireString(obj, "type");
    p.type = parseModType(p.type_raw);

    // This contributes to the Minecraft Forge detection, where we rely on
    // mod.type being "Forge" when the mod represents Forge. As there is little
    // difference between "Jar" and "Forge, some packs regretfully use "Jar".
    // This will correct the type to "Forge" in these cases (as best it can).
    if (p.name == u"Minecraft Forge"_s &&
        p.type == ATLauncher::ModType::Jar)
    {
        p.type_raw = u"forge"_s;
        p.type = ATLauncher::ModType::Forge;
    }

    if (obj.contains(u"extractTo"_s))
    {
        p.extractTo_raw = Json::requireString(obj, "extractTo");
        p.extractTo = parseModType(p.extractTo_raw);
        p.extractFolder =
            Json::ensureString(obj, "extractFolder", u""_s).replace(u"%s%"_s, u"/"_s);
    }

    if (obj.contains(u"decompType"_s))
    {
        p.decompType_raw = Json::requireString(obj, "decompType");
        p.decompType = parseModType(p.decompType_raw);
        p.decompFile = Json::requireString(obj, "decompFile");
    }

    p.description = Json::ensureString(obj, "description", u""_s);
    p.optional = Json::ensureBoolean(obj, "optional", false);
    p.recommended = Json::ensureBoolean(obj, "recommended", false);
    p.selected = Json::ensureBoolean(obj, "selected", false);
    p.hidden = Json::ensureBoolean(obj, "hidden", false);
    p.library = Json::ensureBoolean(obj, "library", false);
    p.group = Json::ensureString(obj, "group", u""_s);
    if (obj.contains(u"depends"_s))
    {
        auto dependsArr = Json::requireArray(obj, "depends");
        for (const auto depends : std::as_const(dependsArr))
        {
            p.depends.append(Json::requireString(depends));
        }
    }
    p.colour = Json::ensureString(obj, "colour", u""_s);
    p.warning = Json::ensureString(obj, "warning", u""_s);

    p.client = Json::ensureBoolean(obj, "client", false);

    // computed
    p.effectively_hidden = p.hidden || p.library;
}

static void loadVersionMessages(ATLauncher::VersionMessages& m,
                                QJsonObject& obj)
{
    m.install = Json::ensureString(obj, "install", u""_s);
    m.update = Json::ensureString(obj, "update", u""_s);
}

static void loadVersionMainClass(ATLauncher::PackVersionMainClass& m,
                                 QJsonObject& obj)
{
    m.mainClass = Json::ensureString(obj, "mainClass", u""_s);
    m.depends = Json::ensureString(obj, "depends", u""_s);
}

static void loadVersionExtraArguments(ATLauncher::PackVersionExtraArguments& a,
                                      QJsonObject& obj)
{
    a.arguments = Json::ensureString(obj, "arguments", u""_s);
    a.depends = Json::ensureString(obj, "depends", u""_s);
}

static void loadVersionKeep(ATLauncher::VersionKeep& k, QJsonObject& obj)
{
    k.base = Json::requireString(obj, "base");
    k.target = Json::requireString(obj, "target");
}

static void loadVersionKeeps(ATLauncher::VersionKeeps& k, QJsonObject& obj)
{
    if (obj.contains(u"files"_s))
    {
        auto files = Json::requireArray(obj, "files");
        for (const auto keepRaw : std::as_const(files))
        {
            auto keepObj = Json::requireObject(keepRaw);
            ATLauncher::VersionKeep keep;
            loadVersionKeep(keep, keepObj);
            k.files.append(keep);
        }
    }

    if (obj.contains(u"folders"_s))
    {
        auto folders = Json::requireArray(obj, "folders");
        for (const auto keepRaw : std::as_const(folders))
        {
            auto keepObj = Json::requireObject(keepRaw);
            ATLauncher::VersionKeep keep;
            loadVersionKeep(keep, keepObj);
            k.folders.append(keep);
        }
    }
}

static void loadVersionDelete(ATLauncher::VersionDelete& d, QJsonObject& obj)
{
    d.base = Json::requireString(obj, "base");
    d.target = Json::requireString(obj, "target");
}

static void loadVersionDeletes(ATLauncher::VersionDeletes& d, QJsonObject& obj)
{
    if (obj.contains(u"files"_s))
    {
        auto files = Json::requireArray(obj, "files");
        for (const auto deleteRaw : std::as_const(files))
        {
            auto deleteObj = Json::requireObject(deleteRaw);
            ATLauncher::VersionDelete versionDelete;
            loadVersionDelete(versionDelete, deleteObj);
            d.files.append(versionDelete);
        }
    }

    if (obj.contains(u"folders"_s))
    {
        auto folders = Json::requireArray(obj, "folders");
        for (const auto deleteRaw : std::as_const(folders))
        {
            auto deleteObj = Json::requireObject(deleteRaw);
            ATLauncher::VersionDelete versionDelete;
            loadVersionDelete(versionDelete, deleteObj);
            d.folders.append(versionDelete);
        }
    }
}

void ATLauncher::loadVersion(PackVersion& v, QJsonObject& obj)
{
    v.version = Json::requireString(obj, "version");
    v.minecraft = Json::requireString(obj, "minecraft");
    v.noConfigs = Json::ensureBoolean(obj, "noConfigs", false);

    if (obj.contains(u"mainClass"_s))
    {
        auto main = Json::requireObject(obj, "mainClass");
        loadVersionMainClass(v.mainClass, main);
    }

    if (obj.contains(u"extraArguments"_s))
    {
        auto arguments = Json::requireObject(obj, "extraArguments");
        loadVersionExtraArguments(v.extraArguments, arguments);
    }

    if (obj.contains(u"loader"_s))
    {
        auto loader = Json::requireObject(obj, "loader");
        loadVersionLoader(v.loader, loader);
    }

    if (obj.contains(u"libraries"_s))
    {
        auto libraries = Json::requireArray(obj, "libraries");
        for (const auto libraryRaw : std::as_const(libraries))
        {
            auto libraryObj = Json::requireObject(libraryRaw);
            ATLauncher::VersionLibrary target;
            loadVersionLibrary(target, libraryObj);
            v.libraries.append(target);
        }
    }

    if (obj.contains(u"mods"_s))
    {
        auto mods = Json::requireArray(obj, "mods");
        for (const auto modRaw : std::as_const(mods))
        {
            auto modObj = Json::requireObject(modRaw);
            ATLauncher::VersionMod mod;
            loadVersionMod(mod, modObj);
            v.mods.append(mod);
        }
    }

    if (obj.contains(u"configs"_s))
    {
        auto configsObj = Json::requireObject(obj, "configs");
        loadVersionConfigs(v.configs, configsObj);
    }

    auto colourObj = Json::ensureObject(obj, "colours");
    for (const auto& key : colourObj.keys())
    {
        v.colours[key] = Json::requireString(colourObj.value(key), u"colour"_s);
    }

    auto warningsObj = Json::ensureObject(obj, "warnings");
    for (const auto& key : warningsObj.keys())
    {
        v.warnings[key] =
            Json::requireString(warningsObj.value(key), u"warning"_s);
    }

    auto messages = Json::ensureObject(obj, "messages");
    loadVersionMessages(v.messages, messages);

    auto keeps = Json::ensureObject(obj, "keeps");
    loadVersionKeeps(v.keeps, keeps);

    auto deletes = Json::ensureObject(obj, "deletes");
    loadVersionDeletes(v.deletes, deletes);
}
