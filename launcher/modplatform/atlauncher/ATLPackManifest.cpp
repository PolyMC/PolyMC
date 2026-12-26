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

static Result<> loadVersionLoader(ATLauncher::VersionLoader& loader,
                                  const QJsonObject& object)
{
    auto type_res = Json::requireString(object, "type");
    if (!type_res)
    {
        return Unexpected(std::move(type_res).error());
    }
    loader.type = std::move(type_res).value();
    loader.choose = Json::ensureBoolean(object, "choose", false);

    auto metadata_res = Json::requireObject(object, "metadata");
    if (!metadata_res)
    {
        return Unexpected(std::move(metadata_res).error());
    }
    const auto metadata = std::move(metadata_res).value();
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
    return {};
}

static Result<> loadVersionLibrary(ATLauncher::VersionLibrary& library,
                                   const QJsonObject& object)
{
    auto url_res = Json::requireString(object, "url");
    if (!url_res)
    {
        return Unexpected(std::move(url_res).error());
    }
    library.url = std::move(url_res).value();

    auto file_res = Json::requireString(object, "file");
    if (!file_res)
    {
        return Unexpected(std::move(file_res).error());
    }
    library.file = std::move(file_res).value();

    auto md5_res = Json::requireString(object, "md5");
    if (!md5_res)
    {
        return Unexpected(std::move(md5_res).error());
    }
    library.md5 = std::move(md5_res).value();

    auto download_res = Json::requireString(object, "download");
    if (!download_res)
    {
        return Unexpected(std::move(download_res).error());
    }
    library.download_raw = std::move(download_res).value();
    library.download = parseDownloadType(library.download_raw);

    library.server = Json::ensureString(object, "server", u""_s);
    return {};
}

static Result<> loadVersionConfigs(ATLauncher::VersionConfigs& configs,
                                   const QJsonObject& object)
{
    auto filesize_res = Json::requireInteger(object, "filesize");
    if (!filesize_res)
    {
        return Unexpected(std::move(filesize_res).error());
    }
    configs.filesize = filesize_res.value();

    auto sha1_res = Json::requireString(object, "sha1");
    if (!sha1_res)
    {
        return Unexpected(std::move(sha1_res).error());
    }
    configs.sha1 = std::move(sha1_res).value();
    return {};
}

static Result<> loadVersionMod(ATLauncher::VersionMod& mod,
                               const QJsonObject& object)
{
    auto name_res = Json::requireString(object, "name");
    if (!name_res)
    {
        return Unexpected(std::move(name_res).error());
    }
    mod.name = std::move(name_res).value();

    auto version_res = Json::requireString(object, "version");
    if (!version_res)
    {
        return Unexpected(std::move(version_res).error());
    }
    mod.version = std::move(version_res).value();

    auto url_res = Json::requireString(object, "url");
    if (!url_res)
    {
        return Unexpected(std::move(url_res).error());
    }
    mod.url = std::move(url_res).value();

    auto file_res = Json::requireString(object, "file");
    if (!file_res)
    {
        return Unexpected(std::move(file_res).error());
    }
    mod.file = std::move(file_res).value();

    mod.md5 = Json::ensureString(object, "md5", u""_s);
    mod.filesize = Json::ensureInteger64(object, "filesize", 0);

    auto download_res = Json::requireString(object, "download");
    if (!download_res)
    {
        return Unexpected(std::move(download_res).error());
    }
    mod.download_raw = std::move(download_res).value();
    mod.download = parseDownloadType(mod.download_raw);

    auto type_res = Json::requireString(object, "type");
    if (!type_res)
    {
        return Unexpected(std::move(type_res).error());
    }
    mod.type_raw = std::move(type_res).value();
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
        auto extract_to_res = Json::requireString(object, "extractTo");
        if (!extract_to_res)
        {
            return Unexpected(std::move(extract_to_res).error());
        }
        mod.extractTo_raw = std::move(extract_to_res).value();
        mod.extractTo = parseModType(mod.extractTo_raw);
        mod.extractFolder =
            Json::ensureString(object, "extractFolder", u""_s)
                .replace(u"%s%"_s, u"/"_s);
    }

    if (object.contains(u"decompType"_s))
    {
        auto decomp_type_res = Json::requireString(object, "decompType");
        if (!decomp_type_res)
        {
            return Unexpected(std::move(decomp_type_res).error());
        }
        mod.decompType_raw = std::move(decomp_type_res).value();
        mod.decompType = parseModType(mod.decompType_raw);

        auto decomp_file_res = Json::requireString(object, "decompFile");
        if (!decomp_file_res)
        {
            return Unexpected(std::move(decomp_file_res).error());
        }
        mod.decompFile = std::move(decomp_file_res).value();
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
        auto depends_array_res = Json::requireArray(object, "depends");
        if (!depends_array_res)
        {
            return Unexpected(std::move(depends_array_res).error());
        }
        const auto depends_array = std::move(depends_array_res).value();
        for (const auto dependency : depends_array)
        {
            auto dep_res = Json::requireString(dependency);
            if (!dep_res)
            {
                return Unexpected(std::move(dep_res).error());
            }
            mod.depends.append(std::move(dep_res).value());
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

static Result<> loadVersionKeep(ATLauncher::VersionKeep& keep,
                                const QJsonObject& object)
{
    auto base_res = Json::requireString(object, "base");
    if (!base_res)
    {
        return Unexpected(std::move(base_res).error());
    }
    keep.base = std::move(base_res).value();

    auto target_res = Json::requireString(object, "target");
    if (!target_res)
    {
        return Unexpected(std::move(target_res).error());
    }
    keep.target = std::move(target_res).value();
    return {};
}

static Result<> loadVersionKeeps(ATLauncher::VersionKeeps& keeps,
                                 const QJsonObject& object)
{
    if (object.contains(u"files"_s))
    {
        auto files_res = Json::requireArray(object, "files");
        if (!files_res)
        {
            return Unexpected(std::move(files_res).error());
        }
        const auto files = std::move(files_res).value();
        for (const auto keep_raw : files)
        {
            auto keep_object_res = Json::requireObject(keep_raw);
            if (!keep_object_res)
            {
                return Unexpected(std::move(keep_object_res).error());
            }
            ATLauncher::VersionKeep keep;
            auto load_res = loadVersionKeep(keep, keep_object_res.value());
            if (!load_res)
            {
                return Unexpected(std::move(load_res).error());
            }
            keeps.files.append(keep);
        }
    }

    if (object.contains(u"folders"_s))
    {
        auto folders_res = Json::requireArray(object, "folders");
        if (!folders_res)
        {
            return Unexpected(std::move(folders_res).error());
        }
        const auto folders = std::move(folders_res).value();
        for (const auto keep_raw : folders)
        {
            auto keep_object_res = Json::requireObject(keep_raw);
            if (!keep_object_res)
            {
                return Unexpected(std::move(keep_object_res).error());
            }
            ATLauncher::VersionKeep keep;
            auto load_res = loadVersionKeep(keep, keep_object_res.value());
            if (!load_res)
            {
                return Unexpected(std::move(load_res).error());
            }
            keeps.folders.append(keep);
        }
    }
    return {};
}

static Result<> loadVersionDelete(ATLauncher::VersionDelete& deletion,
                                  const QJsonObject& object)
{
    auto base_res = Json::requireString(object, "base");
    if (!base_res)
    {
        return Unexpected(std::move(base_res).error());
    }
    deletion.base = std::move(base_res).value();

    auto target_res = Json::requireString(object, "target");
    if (!target_res)
    {
        return Unexpected(std::move(target_res).error());
    }
    deletion.target = std::move(target_res).value();
    return {};
}

static Result<> loadVersionDeletes(ATLauncher::VersionDeletes& deletes,
                                   const QJsonObject& object)
{
    if (object.contains(u"files"_s))
    {
        auto files_res = Json::requireArray(object, "files");
        if (!files_res)
        {
            return Unexpected(std::move(files_res).error());
        }
        const auto files = std::move(files_res).value();
        for (const auto delete_raw : files)
        {
            auto delete_object_res = Json::requireObject(delete_raw);
            if (!delete_object_res)
            {
                return Unexpected(std::move(delete_object_res).error());
            }
            ATLauncher::VersionDelete version_delete;
            auto load_res =
                loadVersionDelete(version_delete, delete_object_res.value());
            if (!load_res)
            {
                return Unexpected(std::move(load_res).error());
            }
            deletes.files.append(version_delete);
        }
    }

    if (object.contains(u"folders"_s))
    {
        auto folders_res = Json::requireArray(object, "folders");
        if (!folders_res)
        {
            return Unexpected(std::move(folders_res).error());
        }
        const auto folders = std::move(folders_res).value();
        for (const auto delete_raw : folders)
        {
            auto delete_object_res = Json::requireObject(delete_raw);
            if (!delete_object_res)
            {
                return Unexpected(std::move(delete_object_res).error());
            }
            ATLauncher::VersionDelete version_delete;
            auto load_res =
                loadVersionDelete(version_delete, delete_object_res.value());
            if (!load_res)
            {
                return Unexpected(std::move(load_res).error());
            }
            deletes.folders.append(version_delete);
        }
    }
    return {};
}

Result<> ATLauncher::loadVersion(PackVersion& version,
                                 const QJsonObject& object) noexcept
{
    auto version_res = Json::requireString(object, "version");
    if (!version_res)
    {
        return Unexpected(std::move(version_res).error());
    }
    version.version = std::move(version_res).value();

    auto minecraft_res = Json::requireString(object, "minecraft");
    if (!minecraft_res)
    {
        return Unexpected(std::move(minecraft_res).error());
    }
    version.minecraft = std::move(minecraft_res).value();
    version.noConfigs = Json::ensureBoolean(object, "noConfigs", false);

    if (object.contains(u"mainClass"_s))
    {
        auto main_res = Json::requireObject(object, "mainClass");
        if (!main_res)
        {
            return Unexpected(std::move(main_res).error());
        }
        loadVersionMainClass(version.mainClass, main_res.value());
    }

    if (object.contains(u"extraArguments"_s))
    {
        auto arguments_res = Json::requireObject(object, "extraArguments");
        if (!arguments_res)
        {
            return Unexpected(std::move(arguments_res).error());
        }
        loadVersionExtraArguments(version.extraArguments,
                                  arguments_res.value());
    }

    if (object.contains(u"loader"_s))
    {
        auto loader_res = Json::requireObject(object, "loader");
        if (!loader_res)
        {
            return Unexpected(std::move(loader_res).error());
        }
        auto load_res = loadVersionLoader(version.loader, loader_res.value());
        if (!load_res)
        {
            return Unexpected(std::move(load_res).error());
        }
    }

    if (object.contains(u"libraries"_s))
    {
        auto libraries_res = Json::requireArray(object, "libraries");
        if (!libraries_res)
        {
            return Unexpected(std::move(libraries_res).error());
        }
        const auto libraries = std::move(libraries_res).value();
        for (const auto library_raw : libraries)
        {
            auto library_object_res = Json::requireObject(library_raw);
            if (!library_object_res)
            {
                return Unexpected(std::move(library_object_res).error());
            }
            ATLauncher::VersionLibrary library;
            auto load_res =
                loadVersionLibrary(library, library_object_res.value());
            if (!load_res)
            {
                return Unexpected(std::move(load_res).error());
            }
            version.libraries.append(library);
        }
    }

    if (object.contains(u"mods"_s))
    {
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
            ATLauncher::VersionMod mod;
            auto load_res = loadVersionMod(mod, mod_object_res.value());
            if (!load_res)
            {
                return Unexpected(std::move(load_res).error());
            }
            version.mods.append(mod);
        }
    }

    if (object.contains(u"configs"_s))
    {
        auto configs_object_res = Json::requireObject(object, "configs");
        if (!configs_object_res)
        {
            return Unexpected(std::move(configs_object_res).error());
        }
        auto load_res =
            loadVersionConfigs(version.configs, configs_object_res.value());
        if (!load_res)
        {
            return Unexpected(std::move(load_res).error());
        }
    }

    const auto colour_object = Json::ensureObject(object, "colours");
    const auto colour_keys = colour_object.keys();
    for (const auto& key : colour_keys)
    {
        auto colour_res =
            Json::requireString(colour_object.value(key), u"colour"_s);
        if (!colour_res)
        {
            return Unexpected(std::move(colour_res).error());
        }
        version.colours[key] = std::move(colour_res).value();
    }

    const auto warnings_object = Json::ensureObject(object, "warnings");
    const auto warning_keys = warnings_object.keys();
    for (const auto& key : warning_keys)
    {
        auto warning_res =
            Json::requireString(warnings_object.value(key), u"warning"_s);
        if (!warning_res)
        {
            return Unexpected(std::move(warning_res).error());
        }
        version.warnings[key] = std::move(warning_res).value();
    }

    const auto messages = Json::ensureObject(object, "messages");
    loadVersionMessages(version.messages, messages);

    const auto keeps = Json::ensureObject(object, "keeps");
    auto keeps_res = loadVersionKeeps(version.keeps, keeps);
    if (!keeps_res)
    {
        return Unexpected(std::move(keeps_res).error());
    }

    const auto deletes = Json::ensureObject(object, "deletes");
    auto deletes_res = loadVersionDeletes(version.deletes, deletes);
    if (!deletes_res)
    {
        return Unexpected(std::move(deletes_res).error());
    }
    return {};
}
