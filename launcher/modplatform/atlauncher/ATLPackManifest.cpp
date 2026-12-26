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

#include "Json.h"

using namespace Qt::StringLiterals;

static ATLauncher::DownloadType parseDownloadType(const QString& type)
{
    if (type == QLatin1String("server"))
    {
        return ATLauncher::DownloadType::Server;
    }
    else if (type == QLatin1String("browser"))
    {
        return ATLauncher::DownloadType::Browser;
    }
    else if (type == QLatin1String("direct"))
    {
        return ATLauncher::DownloadType::Direct;
    }

    return ATLauncher::DownloadType::Unknown;
}

static ATLauncher::ModType parseModType(const QString& type)
{
    // See https://wiki.atlauncher.com/mod_types
    if (type == QLatin1String("root"))
    {
        return ATLauncher::ModType::Root;
    }
    else if (type == QLatin1String("forge"))
    {
        return ATLauncher::ModType::Forge;
    }
    else if (type == QLatin1String("jar"))
    {
        return ATLauncher::ModType::Jar;
    }
    else if (type == QLatin1String("mods"))
    {
        return ATLauncher::ModType::Mods;
    }
    else if (type == QLatin1String("flan"))
    {
        return ATLauncher::ModType::Flan;
    }
    else if (type == QLatin1String("dependency") ||
             type == QLatin1String("depandency"))
    {
        return ATLauncher::ModType::Dependency;
    }
    else if (type == QLatin1String("ic2lib"))
    {
        return ATLauncher::ModType::Ic2Lib;
    }
    else if (type == QLatin1String("denlib"))
    {
        return ATLauncher::ModType::DenLib;
    }
    else if (type == QLatin1String("coremods"))
    {
        return ATLauncher::ModType::Coremods;
    }
    else if (type == QLatin1String("mcpc"))
    {
        return ATLauncher::ModType::MCPC;
    }
    else if (type == QLatin1String("plugins"))
    {
        return ATLauncher::ModType::Plugins;
    }
    else if (type == QLatin1String("extract"))
    {
        return ATLauncher::ModType::Extract;
    }
    else if (type == QLatin1String("decomp"))
    {
        return ATLauncher::ModType::Decomp;
    }
    else if (type == QLatin1String("texturepack"))
    {
        return ATLauncher::ModType::TexturePack;
    }
    else if (type == QLatin1String("resourcepack"))
    {
        return ATLauncher::ModType::ResourcePack;
    }
    else if (type == QLatin1String("shaderpack"))
    {
        return ATLauncher::ModType::ShaderPack;
    }
    else if (type == QLatin1String("texturepackextract"))
    {
        return ATLauncher::ModType::TexturePackExtract;
    }
    else if (type == QLatin1String("resourcepackextract"))
    {
        return ATLauncher::ModType::ResourcePackExtract;
    }
    else if (type == QLatin1String("millenaire"))
    {
        return ATLauncher::ModType::Millenaire;
    }

    return ATLauncher::ModType::Unknown;
}

static void loadVersionLoader(ATLauncher::VersionLoader& loader,
                              const QJsonObject& object)
{
    loader.type = Json::requireString(object, "type");
    loader.choose = Json::ensureBoolean(object, "choose", false);

    const auto metadata = Json::requireObject(object, "metadata");
    loader.latest = Json::ensureBoolean(metadata, "latest", false);
    loader.recommended = Json::ensureBoolean(metadata, "recommended", false);

    // Minecraft Forge, and NeoForge which describes its version the same way
    if (loader.type == "forge"_L1 || loader.type == "neoforge"_L1)
    {
        loader.version = Json::ensureString(metadata, "version", u""_s);
    }

    // Fabric Loader
    if (loader.type == "fabric"_L1)
    {
        loader.version = Json::ensureString(metadata, "loader", u""_s);
    }
}

static void loadVersionLibrary(ATLauncher::VersionLibrary& library,
                               const QJsonObject& object)
{
    library.url = Json::requireString(object, "url");
    library.file = Json::requireString(object, "file");
    library.md5 = Json::requireString(object, "md5");

    library.download_raw = Json::requireString(object, "download");
    library.download = parseDownloadType(library.download_raw);

    library.server = Json::ensureString(object, "server", u""_s);
}

static void loadVersionConfigs(ATLauncher::VersionConfigs& configs,
                               const QJsonObject& object)
{
    configs.filesize = Json::requireInteger(object, "filesize");
    configs.sha1 = Json::requireString(object, "sha1");
}

static void loadVersionMod(ATLauncher::VersionMod& mod,
                           const QJsonObject& object)
{
    mod.name = Json::requireString(object, "name");
    mod.version = Json::requireString(object, "version");
    mod.url = Json::requireString(object, "url");
    mod.file = Json::requireString(object, "file");
    mod.md5 = Json::ensureString(object, "md5", u""_s);
    mod.filesize = Json::ensureInteger64(object, "filesize", 0);

    mod.download_raw = Json::requireString(object, "download");
    mod.download = parseDownloadType(mod.download_raw);

    mod.type_raw = Json::requireString(object, "type");
    mod.type = parseModType(mod.type_raw);

    // This contributes to the Minecraft Forge detection, where we rely on
    // mod.type being "Forge" when the mod represents Forge. As there is little
    // difference between "Jar" and "Forge, some packs regretfully use "Jar".
    // This will correct the type to "Forge" in these cases (as best it can).
    if (mod.name == u"Minecraft Forge"_s &&
        mod.type == ATLauncher::ModType::Jar)
    {
        mod.type_raw = u"forge"_s;
        mod.type = ATLauncher::ModType::Forge;
    }

    if (object.contains(u"extractTo"_s))
    {
        mod.extractTo_raw = Json::requireString(object, "extractTo");
        mod.extractTo = parseModType(mod.extractTo_raw);
        mod.extractFolder =
            Json::ensureString(object, "extractFolder", u""_s)
                .replace(u"%s%"_s, u"/"_s);
    }

    if (object.contains(u"decompType"_s))
    {
        mod.decompType_raw = Json::requireString(object, "decompType");
        mod.decompType = parseModType(mod.decompType_raw);
        mod.decompFile = Json::requireString(object, "decompFile");
    }

    mod.description = Json::ensureString(object, "description", u""_s);
    mod.optional = Json::ensureBoolean(object, "optional", false);
    mod.recommended = Json::ensureBoolean(object, "recommended", false);
    mod.selected = Json::ensureBoolean(object, "selected", false);
    mod.hidden = Json::ensureBoolean(object, "hidden", false);
    mod.library = Json::ensureBoolean(object, "library", false);
    mod.group = Json::ensureString(object, "group", u""_s);
    if (object.contains(u"depends"_s))
    {
        const auto depends_array = Json::requireArray(object, "depends");
        for (const auto dependency : depends_array)
        {
            mod.depends.append(Json::requireString(dependency));
        }
    }
    mod.colour = Json::ensureString(object, "colour", u""_s);
    mod.warning = Json::ensureString(object, "warning", u""_s);

    mod.client = Json::ensureBoolean(object, "client", false);

    // computed
    mod.effectively_hidden = mod.hidden || mod.library;
}

static void loadVersionMessages(ATLauncher::VersionMessages& messages,
                                const QJsonObject& object)
{
    messages.install = Json::ensureString(object, "install", u""_s);
    messages.update = Json::ensureString(object, "update", u""_s);
}

static void loadVersionMainClass(ATLauncher::PackVersionMainClass& main,
                                 const QJsonObject& object)
{
    main.mainClass = Json::ensureString(object, "mainClass", u""_s);
    main.depends = Json::ensureString(object, "depends", u""_s);
}

static void loadVersionExtraArguments(
    ATLauncher::PackVersionExtraArguments& arguments,
    const QJsonObject& object)
{
    arguments.arguments = Json::ensureString(object, "arguments", u""_s);
    arguments.depends = Json::ensureString(object, "depends", u""_s);
}

static void loadVersionKeep(ATLauncher::VersionKeep& keep,
                            const QJsonObject& object)
{
    keep.base = Json::requireString(object, "base");
    keep.target = Json::requireString(object, "target");
}

static void loadVersionKeeps(ATLauncher::VersionKeeps& keeps,
                             const QJsonObject& object)
{
    if (object.contains(u"files"_s))
    {
        const auto files = Json::requireArray(object, "files");
        for (const auto keep_raw : files)
        {
            const auto keep_object = Json::requireObject(keep_raw);
            ATLauncher::VersionKeep keep;
            loadVersionKeep(keep, keep_object);
            keeps.files.append(keep);
        }
    }

    if (object.contains(u"folders"_s))
    {
        const auto folders = Json::requireArray(object, "folders");
        for (const auto keep_raw : folders)
        {
            const auto keep_object = Json::requireObject(keep_raw);
            ATLauncher::VersionKeep keep;
            loadVersionKeep(keep, keep_object);
            keeps.folders.append(keep);
        }
    }
}

static void loadVersionDelete(ATLauncher::VersionDelete& deletion,
                              const QJsonObject& object)
{
    deletion.base = Json::requireString(object, "base");
    deletion.target = Json::requireString(object, "target");
}

static void loadVersionDeletes(ATLauncher::VersionDeletes& deletes,
                               const QJsonObject& object)
{
    if (object.contains(u"files"_s))
    {
        const auto files = Json::requireArray(object, "files");
        for (const auto delete_raw : files)
        {
            const auto delete_object = Json::requireObject(delete_raw);
            ATLauncher::VersionDelete version_delete;
            loadVersionDelete(version_delete, delete_object);
            deletes.files.append(version_delete);
        }
    }

    if (object.contains(u"folders"_s))
    {
        const auto folders = Json::requireArray(object, "folders");
        for (const auto delete_raw : folders)
        {
            const auto delete_object = Json::requireObject(delete_raw);
            ATLauncher::VersionDelete version_delete;
            loadVersionDelete(version_delete, delete_object);
            deletes.folders.append(version_delete);
        }
    }
}

void ATLauncher::loadVersion(PackVersion& version, QJsonObject& object)
{
    version.version = Json::requireString(object, "version");
    version.minecraft = Json::requireString(object, "minecraft");
    version.noConfigs = Json::ensureBoolean(object, "noConfigs", false);

    if (object.contains(u"mainClass"_s))
    {
        const auto main = Json::requireObject(object, "mainClass");
        loadVersionMainClass(version.mainClass, main);
    }

    if (object.contains(u"extraArguments"_s))
    {
        const auto arguments = Json::requireObject(object, "extraArguments");
        loadVersionExtraArguments(version.extraArguments, arguments);
    }

    if (object.contains(u"loader"_s))
    {
        const auto loader = Json::requireObject(object, "loader");
        loadVersionLoader(version.loader, loader);
    }

    if (object.contains(u"libraries"_s))
    {
        const auto libraries = Json::requireArray(object, "libraries");
        for (const auto library_raw : libraries)
        {
            const auto library_object = Json::requireObject(library_raw);
            ATLauncher::VersionLibrary library;
            loadVersionLibrary(library, library_object);
            version.libraries.append(library);
        }
    }

    if (object.contains(u"mods"_s))
    {
        const auto mods = Json::requireArray(object, "mods");
        for (const auto mod_raw : mods)
        {
            const auto mod_object = Json::requireObject(mod_raw);
            ATLauncher::VersionMod mod;
            loadVersionMod(mod, mod_object);
            version.mods.append(mod);
        }
    }

    if (object.contains(u"configs"_s))
    {
        const auto configs_object = Json::requireObject(object, "configs");
        loadVersionConfigs(version.configs, configs_object);
    }

    const auto colour_object = Json::ensureObject(object, "colours");
    const auto colour_keys = colour_object.keys();
    for (const auto& key : colour_keys)
    {
        version.colours[key] =
            Json::requireString(colour_object.value(key), u"colour"_s);
    }

    const auto warnings_object = Json::ensureObject(object, "warnings");
    const auto warning_keys = warnings_object.keys();
    for (const auto& key : warning_keys)
    {
        version.warnings[key] =
            Json::requireString(warnings_object.value(key), u"warning"_s);
    }

    const auto messages = Json::ensureObject(object, "messages");
    loadVersionMessages(version.messages, messages);

    const auto keeps = Json::ensureObject(object, "keeps");
    loadVersionKeeps(version.keeps, keeps);

    const auto deletes = Json::ensureObject(object, "deletes");
    loadVersionDeletes(version.deletes, deletes);
}
