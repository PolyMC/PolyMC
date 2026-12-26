// SPDX-License-Identifier: GPL-3.0-only
/*
 *  PolyMC - Minecraft Launcher
 *  Copyright (C) 2022 Sefa Eyeoglu <contact@scrumplex.net>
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
 *      Copyright 2020 Jamie Mansfield <jmansfield@cadixdev.org>
 *      Copyright 2020-2021 Petr Mrazek <peterix@gmail.com>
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

#include "FTBPackManifest.h"

#include "Json.h"

static Result<> loadSpecs(FTB::Specs& specs, const QJsonObject& object)
{
    auto id_res = Json::requireInteger64(object, "id");
    if (!id_res)
    {
        return Unexpected(std::move(id_res).error());
    }
    specs.id = id_res.value();

    auto minimum_res = Json::requireInteger(object, "minimum");
    if (!minimum_res)
    {
        return Unexpected(std::move(minimum_res).error());
    }
    specs.minimum = minimum_res.value();

    auto recommended_res = Json::requireInteger(object, "recommended");
    if (!recommended_res)
    {
        return Unexpected(std::move(recommended_res).error());
    }
    specs.recommended = recommended_res.value();
    return {};
}

static Result<> loadTag(FTB::Tag& tag, const QJsonObject& object)
{
    auto id_res = Json::requireInteger64(object, "id");
    if (!id_res)
    {
        return Unexpected(std::move(id_res).error());
    }
    tag.id = id_res.value();

    auto name_res = Json::requireString(object, "name");
    if (!name_res)
    {
        return Unexpected(std::move(name_res).error());
    }
    tag.name = std::move(name_res).value();
    return {};
}

static Result<> loadArt(FTB::Art& art, const QJsonObject& object)
{
    auto id_res = Json::requireInteger64(object, "id");
    if (!id_res)
    {
        return Unexpected(std::move(id_res).error());
    }
    art.id = id_res.value();

    auto url_res = Json::requireString(object, "url");
    if (!url_res)
    {
        return Unexpected(std::move(url_res).error());
    }
    art.url = std::move(url_res).value();

    auto type_res = Json::requireString(object, "type");
    if (!type_res)
    {
        return Unexpected(std::move(type_res).error());
    }
    art.type = std::move(type_res).value();

    auto width_res = Json::requireInteger(object, "width");
    if (!width_res)
    {
        return Unexpected(std::move(width_res).error());
    }
    art.width = width_res.value();

    auto height_res = Json::requireInteger(object, "height");
    if (!height_res)
    {
        return Unexpected(std::move(height_res).error());
    }
    art.height = height_res.value();

    auto compressed_res = Json::requireBoolean(object, "compressed");
    if (!compressed_res)
    {
        return Unexpected(std::move(compressed_res).error());
    }
    art.compressed = compressed_res.value();

    auto sha1_res = Json::requireString(object, "sha1");
    if (!sha1_res)
    {
        return Unexpected(std::move(sha1_res).error());
    }
    art.sha1 = std::move(sha1_res).value();

    auto updated_res = Json::requireInteger64(object, "updated");
    if (!updated_res)
    {
        return Unexpected(std::move(updated_res).error());
    }
    art.updated = updated_res.value();
    return {};
}

static Result<> loadAuthor(FTB::Author& author, const QJsonObject& object)
{
    auto id_res = Json::requireInteger64(object, "id");
    if (!id_res)
    {
        return Unexpected(std::move(id_res).error());
    }
    author.id = id_res.value();

    auto name_res = Json::requireString(object, "name");
    if (!name_res)
    {
        return Unexpected(std::move(name_res).error());
    }
    author.name = std::move(name_res).value();

    auto type_res = Json::requireString(object, "type");
    if (!type_res)
    {
        return Unexpected(std::move(type_res).error());
    }
    author.type = std::move(type_res).value();

    auto website_res = Json::requireString(object, "website");
    if (!website_res)
    {
        return Unexpected(std::move(website_res).error());
    }
    author.website = std::move(website_res).value();

    auto updated_res = Json::requireInteger64(object, "updated");
    if (!updated_res)
    {
        return Unexpected(std::move(updated_res).error());
    }
    author.updated = updated_res.value();
    return {};
}

static Result<> loadVersionInfo(FTB::VersionInfo& version,
                                const QJsonObject& object)
{
    auto id_res = Json::requireInteger64(object, "id");
    if (!id_res)
    {
        return Unexpected(std::move(id_res).error());
    }
    version.id = id_res.value();

    auto name_res = Json::requireString(object, "name");
    if (!name_res)
    {
        return Unexpected(std::move(name_res).error());
    }
    version.name = std::move(name_res).value();

    auto type_res = Json::requireString(object, "type");
    if (!type_res)
    {
        return Unexpected(std::move(type_res).error());
    }
    version.type = std::move(type_res).value();

    auto updated_res = Json::requireInteger64(object, "updated");
    if (!updated_res)
    {
        return Unexpected(std::move(updated_res).error());
    }
    version.updated = updated_res.value();

    auto specs_res = Json::requireObject(object, "specs");
    if (!specs_res)
    {
        return Unexpected(std::move(specs_res).error());
    }
    auto load_res = loadSpecs(version.specs, specs_res.value());
    if (!load_res)
    {
        return Unexpected(std::move(load_res).error());
    }
    return {};
}

Result<> FTB::loadModpack(FTB::Modpack& modpack,
                          const QJsonObject& object) noexcept
{
    auto id_res = Json::requireInteger64(object, "id");
    if (!id_res)
    {
        return Unexpected(std::move(id_res).error());
    }
    modpack.id = id_res.value();

    auto name_res = Json::requireString(object, "name");
    if (!name_res)
    {
        return Unexpected(std::move(name_res).error());
    }
    modpack.name = std::move(name_res).value();

    auto synopsis_res = Json::requireString(object, "synopsis");
    if (!synopsis_res)
    {
        return Unexpected(std::move(synopsis_res).error());
    }
    modpack.synopsis = std::move(synopsis_res).value();

    auto description_res = Json::requireString(object, "description");
    if (!description_res)
    {
        return Unexpected(std::move(description_res).error());
    }
    modpack.description = std::move(description_res).value();

    auto type_res = Json::requireString(object, "type");
    if (!type_res)
    {
        return Unexpected(std::move(type_res).error());
    }
    modpack.type = std::move(type_res).value();

    auto featured_res = Json::requireBoolean(object, "featured");
    if (!featured_res)
    {
        return Unexpected(std::move(featured_res).error());
    }
    modpack.featured = featured_res.value();

    auto installs_res = Json::requireInteger64(object, "installs");
    if (!installs_res)
    {
        return Unexpected(std::move(installs_res).error());
    }
    modpack.installs = installs_res.value();

    auto plays_res = Json::requireInteger64(object, "plays");
    if (!plays_res)
    {
        return Unexpected(std::move(plays_res).error());
    }
    modpack.plays = plays_res.value();

    auto updated_res = Json::requireInteger64(object, "updated");
    if (!updated_res)
    {
        return Unexpected(std::move(updated_res).error());
    }
    modpack.updated = updated_res.value();

    auto art_array_res = Json::requireArray(object, "art");
    if (!art_array_res)
    {
        return Unexpected(std::move(art_array_res).error());
    }
    const auto art_array = std::move(art_array_res).value();
    for (const auto& art_raw : art_array)
    {
        auto art_object_res = Json::requireObject(art_raw);
        if (!art_object_res)
        {
            return Unexpected(std::move(art_object_res).error());
        }
        FTB::Art art;
        auto load_res = loadArt(art, art_object_res.value());
        if (!load_res)
        {
            return Unexpected(std::move(load_res).error());
        }
        modpack.art.append(art);
    }

    auto author_array_res = Json::requireArray(object, "authors");
    if (!author_array_res)
    {
        return Unexpected(std::move(author_array_res).error());
    }
    const auto author_array = std::move(author_array_res).value();
    for (const auto& author_raw : author_array)
    {
        auto author_object_res = Json::requireObject(author_raw);
        if (!author_object_res)
        {
            return Unexpected(std::move(author_object_res).error());
        }
        FTB::Author author;
        auto load_res = loadAuthor(author, author_object_res.value());
        if (!load_res)
        {
            return Unexpected(std::move(load_res).error());
        }
        modpack.authors.append(author);
    }

    auto version_array_res = Json::requireArray(object, "versions");
    if (!version_array_res)
    {
        return Unexpected(std::move(version_array_res).error());
    }
    const auto version_array = std::move(version_array_res).value();
    for (const auto& version_raw : version_array)
    {
        auto version_object_res = Json::requireObject(version_raw);
        if (!version_object_res)
        {
            return Unexpected(std::move(version_object_res).error());
        }
        FTB::VersionInfo version;
        auto load_res = loadVersionInfo(version, version_object_res.value());
        if (!load_res)
        {
            return Unexpected(std::move(load_res).error());
        }
        modpack.versions.append(version);
    }

    auto tag_array_res = Json::requireArray(object, "tags");
    if (!tag_array_res)
    {
        return Unexpected(std::move(tag_array_res).error());
    }
    const auto tag_array = std::move(tag_array_res).value();
    for (const auto& tag_raw : tag_array)
    {
        auto tag_object_res = Json::requireObject(tag_raw);
        if (!tag_object_res)
        {
            return Unexpected(std::move(tag_object_res).error());
        }
        FTB::Tag tag;
        auto load_res = loadTag(tag, tag_object_res.value());
        if (!load_res)
        {
            return Unexpected(std::move(load_res).error());
        }
        modpack.tags.append(tag);
    }
    return {};
}

static Result<> loadVersionTarget(FTB::VersionTarget& target,
                                  const QJsonObject& object)
{
    auto id_res = Json::requireInteger64(object, "id");
    if (!id_res)
    {
        return Unexpected(std::move(id_res).error());
    }
    target.id = id_res.value();

    auto name_res = Json::requireString(object, "name");
    if (!name_res)
    {
        return Unexpected(std::move(name_res).error());
    }
    target.name = std::move(name_res).value();

    auto type_res = Json::requireString(object, "type");
    if (!type_res)
    {
        return Unexpected(std::move(type_res).error());
    }
    target.type = std::move(type_res).value();

    auto version_res = Json::requireString(object, "version");
    if (!version_res)
    {
        return Unexpected(std::move(version_res).error());
    }
    target.version = std::move(version_res).value();

    auto updated_res = Json::requireInteger64(object, "updated");
    if (!updated_res)
    {
        return Unexpected(std::move(updated_res).error());
    }
    target.updated = updated_res.value();
    return {};
}

static Result<> loadVersionFile(FTB::VersionFile& file,
                                const QJsonObject& object)
{
    auto id_res = Json::requireInteger64(object, "id");
    if (!id_res)
    {
        return Unexpected(std::move(id_res).error());
    }
    file.id = id_res.value();

    auto type_res = Json::requireString(object, "type");
    if (!type_res)
    {
        return Unexpected(std::move(type_res).error());
    }
    file.type = std::move(type_res).value();

    auto path_res = Json::requireString(object, "path");
    if (!path_res)
    {
        return Unexpected(std::move(path_res).error());
    }
    file.path = std::move(path_res).value();

    auto name_res = Json::requireString(object, "name");
    if (!name_res)
    {
        return Unexpected(std::move(name_res).error());
    }
    file.name = std::move(name_res).value();

    auto version_res = Json::requireString(object, "version");
    if (!version_res)
    {
        return Unexpected(std::move(version_res).error());
    }
    file.version = std::move(version_res).value();

    file.url = Json::ensureString(object, "url");  // optional

    auto sha1_res = Json::requireString(object, "sha1");
    if (!sha1_res)
    {
        return Unexpected(std::move(sha1_res).error());
    }
    file.sha1 = std::move(sha1_res).value();

    file.size = Json::ensureInteger64(object, "size", 0);

    auto client_only_res = Json::requireBoolean(object, "clientonly");
    if (!client_only_res)
    {
        return Unexpected(std::move(client_only_res).error());
    }
    file.clientOnly = client_only_res.value();

    auto server_only_res = Json::requireBoolean(object, "serveronly");
    if (!server_only_res)
    {
        return Unexpected(std::move(server_only_res).error());
    }
    file.serverOnly = server_only_res.value();

    auto optional_res = Json::requireBoolean(object, "optional");
    if (!optional_res)
    {
        return Unexpected(std::move(optional_res).error());
    }
    file.optional = optional_res.value();

    auto updated_res = Json::requireInteger64(object, "updated");
    if (!updated_res)
    {
        return Unexpected(std::move(updated_res).error());
    }
    file.updated = updated_res.value();

    const auto curseforge_object =
        Json::ensureObject(object, "curseforge");  // optional
    file.curseforge.project_id =
        Json::ensureString(curseforge_object, "project").toInt();
    file.curseforge.file_id =
        Json::ensureString(curseforge_object, "file").toInt();
    return {};
}

Result<> FTB::loadVersion(FTB::Version& version,
                          const QJsonObject& object) noexcept
{
    auto id_res = Json::requireInteger64(object, "id");
    if (!id_res)
    {
        return Unexpected(std::move(id_res).error());
    }
    version.id = id_res.value();

    auto parent_res = Json::requireInteger64(object, "parent");
    if (!parent_res)
    {
        return Unexpected(std::move(parent_res).error());
    }
    version.parent = parent_res.value();

    auto name_res = Json::requireString(object, "name");
    if (!name_res)
    {
        return Unexpected(std::move(name_res).error());
    }
    version.name = std::move(name_res).value();

    auto type_res = Json::requireString(object, "type");
    if (!type_res)
    {
        return Unexpected(std::move(type_res).error());
    }
    version.type = std::move(type_res).value();

    auto installs_res = Json::requireInteger64(object, "installs");
    if (!installs_res)
    {
        return Unexpected(std::move(installs_res).error());
    }
    version.installs = installs_res.value();

    auto plays_res = Json::requireInteger64(object, "plays");
    if (!plays_res)
    {
        return Unexpected(std::move(plays_res).error());
    }
    version.plays = plays_res.value();

    auto updated_res = Json::requireInteger64(object, "updated");
    if (!updated_res)
    {
        return Unexpected(std::move(updated_res).error());
    }
    version.updated = updated_res.value();

    auto specs_res = Json::requireObject(object, "specs");
    if (!specs_res)
    {
        return Unexpected(std::move(specs_res).error());
    }
    auto specs_load_res = loadSpecs(version.specs, specs_res.value());
    if (!specs_load_res)
    {
        return Unexpected(std::move(specs_load_res).error());
    }

    auto target_array_res = Json::requireArray(object, "targets");
    if (!target_array_res)
    {
        return Unexpected(std::move(target_array_res).error());
    }
    const auto target_array = std::move(target_array_res).value();
    for (const auto& target_raw : target_array)
    {
        auto target_object_res = Json::requireObject(target_raw);
        if (!target_object_res)
        {
            return Unexpected(std::move(target_object_res).error());
        }
        FTB::VersionTarget target;
        auto load_res = loadVersionTarget(target, target_object_res.value());
        if (!load_res)
        {
            return Unexpected(std::move(load_res).error());
        }
        version.targets.append(target);
    }

    auto file_array_res = Json::requireArray(object, "files");
    if (!file_array_res)
    {
        return Unexpected(std::move(file_array_res).error());
    }
    const auto file_array = std::move(file_array_res).value();
    for (const auto& file_raw : file_array)
    {
        auto file_object_res = Json::requireObject(file_raw);
        if (!file_object_res)
        {
            return Unexpected(std::move(file_object_res).error());
        }
        FTB::VersionFile file;
        auto load_res = loadVersionFile(file, file_object_res.value());
        if (!load_res)
        {
            return Unexpected(std::move(load_res).error());
        }
        version.files.append(file);
    }
    return {};
}
