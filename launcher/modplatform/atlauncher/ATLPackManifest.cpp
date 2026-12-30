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

#include <array>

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
    struct ModTypeEntry
    {
        QLatin1StringView name;
        ATLauncher::ModType value;
    };
    static constexpr std::array<ModTypeEntry, 20> k_mod_types = {{
        {"root"_L1, ATLauncher::ModType::Root},
        {"forge"_L1, ATLauncher::ModType::Forge},
        {"jar"_L1, ATLauncher::ModType::Jar},
        {"mods"_L1, ATLauncher::ModType::Mods},
        {"flan"_L1, ATLauncher::ModType::Flan},
        {"dependency"_L1, ATLauncher::ModType::Dependency},
        {"depandency"_L1, ATLauncher::ModType::Dependency},
        {"ic2lib"_L1, ATLauncher::ModType::Ic2Lib},
        {"denlib"_L1, ATLauncher::ModType::DenLib},
        {"coremods"_L1, ATLauncher::ModType::Coremods},
        {"mcpc"_L1, ATLauncher::ModType::MCPC},
        {"plugins"_L1, ATLauncher::ModType::Plugins},
        {"extract"_L1, ATLauncher::ModType::Extract},
        {"decomp"_L1, ATLauncher::ModType::Decomp},
        {"texturepack"_L1, ATLauncher::ModType::TexturePack},
        {"resourcepack"_L1, ATLauncher::ModType::ResourcePack},
        {"shaderpack"_L1, ATLauncher::ModType::ShaderPack},
        {"texturepackextract"_L1, ATLauncher::ModType::TexturePackExtract},
        {"resourcepackextract"_L1, ATLauncher::ModType::ResourcePackExtract},
        {"millenaire"_L1, ATLauncher::ModType::Millenaire},
    }};
    for (const auto& entry : k_mod_types)
    {
        if (type == entry.name)
        {
            return entry.value;
        }
    }
    return ATLauncher::ModType::Unknown;
}

static Result<> loadVersionLoader(ATLauncher::VersionLoader& loader,
                                  const QJsonObject& object)
{
    PTRY_ASSIGN(loader.type, Json::requireString(object, "type"));
    loader.choose = Json::ensureBoolean(object, "choose", false);

    PTRY_VAR(const auto metadata, Json::requireObject(object, "metadata"));
    loader.latest = Json::ensureBoolean(metadata, "latest", false);
    loader.recommended = Json::ensureBoolean(metadata, "recommended", false);

    // Minecraft Forge, and NeoForge which describes its version the same way
    if (loader.type == "forge"_L1 || loader.type == "neoforge"_L1)
    {
        loader.version = Json::ensureString(metadata, "version", u""_s);
    }

    // Fabric and Quilt Loader
    if (loader.type == "fabric"_L1 || loader.type == "quilt"_L1)
    {
        loader.version = Json::ensureString(metadata, "loader", u""_s);
    }
    return {};
}

static Result<> loadVersionLibrary(ATLauncher::VersionLibrary& library,
                                   const QJsonObject& object)
{
    PTRY_ASSIGN(library.url, Json::requireString(object, "url"));
    PTRY_ASSIGN(library.file, Json::requireString(object, "file"));
    PTRY_ASSIGN(library.md5, Json::requireString(object, "md5"));
    PTRY_ASSIGN(library.download_raw, Json::requireString(object, "download"));
    library.download = parseDownloadType(library.download_raw);
    library.server = Json::ensureString(object, "server", u""_s);
    return {};
}

static Result<> loadVersionConfigs(ATLauncher::VersionConfigs& configs,
                                   const QJsonObject& object)
{
    PTRY_ASSIGN(configs.filesize, Json::requireInteger(object, "filesize"));
    PTRY_ASSIGN(configs.sha1, Json::requireString(object, "sha1"));
    return {};
}

static Result<> loadVersionMod(ATLauncher::VersionMod& mod,
                               const QJsonObject& object)
{
    PTRY_ASSIGN(mod.name, Json::requireString(object, "name"));
    PTRY_ASSIGN(mod.version, Json::requireString(object, "version"));
    PTRY_ASSIGN(mod.url, Json::requireString(object, "url"));
    PTRY_ASSIGN(mod.file, Json::requireString(object, "file"));
    mod.md5 = Json::ensureString(object, "md5", u""_s);
    mod.filesize = Json::ensureInteger64(object, "filesize", 0);
    PTRY_ASSIGN(mod.download_raw, Json::requireString(object, "download"));
    mod.download = parseDownloadType(mod.download_raw);
    PTRY_ASSIGN(mod.type_raw, Json::requireString(object, "type"));
    mod.type = parseModType(mod.type_raw);

    // This contributes to the Minecraft Forge detection, where we rely on
    // mod.type being "Forge" when the mod represents Forge. As there is little
    // difference between "Jar" and "Forge, some packs regretfully use "Jar".
    // This will correct the type to "Forge" in these cases (as best it can).
    if (mod.name == "Minecraft Forge"_L1 &&
        mod.type == ATLauncher::ModType::Jar)
    {
        mod.type_raw = u"forge"_s;
        mod.type = ATLauncher::ModType::Forge;
    }

    if (object.contains("extractTo"_L1))
    {
        PTRY_ASSIGN(mod.extractTo_raw,
                    Json::requireString(object, "extractTo"));
        mod.extractTo = parseModType(mod.extractTo_raw);
        mod.extractFolder = Json::ensureString(object, "extractFolder")
                                .replace("%s%"_L1, "/"_L1);
    }

    if (object.contains("decompType"_L1))
    {
        PTRY_ASSIGN(mod.decompType_raw,
                    Json::requireString(object, "decompType"));
        mod.decompType = parseModType(mod.decompType_raw);
        PTRY_ASSIGN(mod.decompFile, Json::requireString(object, "decompFile"));
    }

    mod.description = Json::ensureString(object, "description", u""_s);
    mod.optional = Json::ensureBoolean(object, "optional", false);
    mod.recommended = Json::ensureBoolean(object, "recommended", false);
    mod.selected = Json::ensureBoolean(object, "selected", false);
    mod.hidden = Json::ensureBoolean(object, "hidden", false);
    mod.library = Json::ensureBoolean(object, "library", false);
    mod.group = Json::ensureString(object, "group", u""_s);
    if (object.contains("depends"_L1))
    {
        PTRY_VAR(const auto depends_array,
                 Json::requireArray(object, "depends"));
        for (const auto dependency : depends_array)
        {
            PTRY_VAR(auto dep, Json::requireString(dependency));
            mod.depends.append(std::move(dep));
        }
    }
    mod.colour = Json::ensureString(object, "colour", u""_s);
    mod.warning = Json::ensureString(object, "warning", u""_s);

    mod.client = Json::ensureBoolean(object, "client", false);

    // computed
    mod.effectively_hidden = mod.hidden || mod.library;
    return {};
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

static Result<> loadVersionPathRuleArray(QVector<ATLauncher::VersionKeep>& out,
                                         const QJsonObject& object,
                                         QLatin1StringView key)
{
    if (!object.contains(key))
    {
        return {};
    }
    PTRY_VAR(const auto items, Json::requireArray(object, key));
    for (const auto item_raw : items)
    {
        PTRY_VAR(const auto item_obj, Json::requireObject(item_raw));
        PTRY_VAR(auto base, Json::requireString(item_obj, "base"));
        PTRY_VAR(auto target, Json::requireString(item_obj, "target"));
        out.append(ATLauncher::VersionKeep{std::move(base), std::move(target)});
    }
    return {};
}

static Result<> loadVersionPathRules(ATLauncher::VersionKeeps& rules,
                                     const QJsonObject& object)
{
    PTRY(loadVersionPathRuleArray(rules.files, object, "files"_L1));
    return loadVersionPathRuleArray(rules.folders, object, "folders"_L1);
}

Result<> ATLauncher::loadVersion(PackVersion& version,
                                 const QJsonObject& object) noexcept
{
    PTRY_ASSIGN(version.version, Json::requireString(object, "version"));
    PTRY_ASSIGN(version.minecraft, Json::requireString(object, "minecraft"));
    version.noConfigs = Json::ensureBoolean(object, "noConfigs", false);

    if (object.contains("mainClass"_L1))
    {
        PTRY_VAR(const auto main_obj, Json::requireObject(object, "mainClass"));
        loadVersionMainClass(version.mainClass, main_obj);
    }

    if (object.contains("extraArguments"_L1))
    {
        PTRY_VAR(const auto arguments_obj,
                 Json::requireObject(object, "extraArguments"));
        loadVersionExtraArguments(version.extraArguments, arguments_obj);
    }

    if (object.contains("loader"_L1))
    {
        PTRY_VAR(const auto loader_obj, Json::requireObject(object, "loader"));
        PTRY(loadVersionLoader(version.loader, loader_obj));
    }

    if (object.contains("libraries"_L1))
    {
        PTRY_VAR(const auto libraries, Json::requireArray(object, "libraries"));
        for (const auto library_raw : libraries)
        {
            PTRY_VAR(const auto library_object,
                     Json::requireObject(library_raw));
            ATLauncher::VersionLibrary library;
            PTRY(loadVersionLibrary(library, library_object));
            version.libraries.append(library);
        }
    }

    if (object.contains("mods"_L1))
    {
        PTRY_VAR(const auto mods, Json::requireArray(object, "mods"));
        for (const auto mod_raw : mods)
        {
            PTRY_VAR(const auto mod_object, Json::requireObject(mod_raw));
            ATLauncher::VersionMod mod;
            PTRY(loadVersionMod(mod, mod_object));
            version.mods.append(mod);
        }
    }

    if (object.contains("configs"_L1))
    {
        PTRY_VAR(const auto configs_object,
                 Json::requireObject(object, "configs"));
        PTRY(loadVersionConfigs(version.configs, configs_object));
    }

    const auto colour_object = Json::ensureObject(object, "colours");
    const auto colour_keys = colour_object.keys();
    for (const auto& key : colour_keys)
    {
        PTRY_ASSIGN(version.colours[key],
                    Json::requireString(colour_object.value(key), "colour"_L1));
    }

    const auto warnings_object = Json::ensureObject(object, "warnings");
    const auto warning_keys = warnings_object.keys();
    for (const auto& key : warning_keys)
    {
        PTRY_ASSIGN(
            version.warnings[key],
            Json::requireString(warnings_object.value(key), "warning"_L1));
    }

    const auto messages = Json::ensureObject(object, "messages");
    loadVersionMessages(version.messages, messages);

    const auto keeps = Json::ensureObject(object, "keeps");
    PTRY(loadVersionPathRules(version.keeps, keeps));

    const auto deletes = Json::ensureObject(object, "deletes");
    return loadVersionPathRules(version.deletes, deletes);
}
