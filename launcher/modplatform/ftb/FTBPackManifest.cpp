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
    PTRY_ASSIGN(specs.id, Json::requireInteger64(object, "id"));
    PTRY_ASSIGN(specs.minimum, Json::requireInteger(object, "minimum"));
    PTRY_ASSIGN(specs.recommended, Json::requireInteger(object, "recommended"));
    return {};
}

static Result<> loadTag(FTB::Tag& tag, const QJsonObject& object)
{
    PTRY_ASSIGN(tag.id, Json::requireInteger64(object, "id"));
    PTRY_ASSIGN(tag.name, Json::requireString(object, "name"));
    return {};
}

static Result<> loadArt(FTB::Art& art, const QJsonObject& object)
{
    PTRY_ASSIGN(art.id, Json::requireInteger64(object, "id"));
    PTRY_ASSIGN(art.url, Json::requireString(object, "url"));
    PTRY_ASSIGN(art.type, Json::requireString(object, "type"));
    PTRY_ASSIGN(art.width, Json::requireInteger(object, "width"));
    PTRY_ASSIGN(art.height, Json::requireInteger(object, "height"));
    PTRY_ASSIGN(art.compressed, Json::requireBoolean(object, "compressed"));
    PTRY_ASSIGN(art.sha1, Json::requireString(object, "sha1"));
    PTRY_ASSIGN(art.updated, Json::requireInteger64(object, "updated"));
    return {};
}

static Result<> loadAuthor(FTB::Author& author, const QJsonObject& object)
{
    PTRY_ASSIGN(author.id, Json::requireInteger64(object, "id"));
    PTRY_ASSIGN(author.name, Json::requireString(object, "name"));
    PTRY_ASSIGN(author.type, Json::requireString(object, "type"));
    PTRY_ASSIGN(author.website, Json::requireString(object, "website"));
    PTRY_ASSIGN(author.updated, Json::requireInteger64(object, "updated"));
    return {};
}

static Result<> loadVersionInfo(FTB::VersionInfo& version,
                                const QJsonObject& object)
{
    PTRY_ASSIGN(version.id, Json::requireInteger64(object, "id"));
    PTRY_ASSIGN(version.name, Json::requireString(object, "name"));
    PTRY_ASSIGN(version.type, Json::requireString(object, "type"));
    PTRY_ASSIGN(version.updated, Json::requireInteger64(object, "updated"));
    PTRY_VAR(const auto specs, Json::requireObject(object, "specs"));
    PTRY(loadSpecs(version.specs, specs));
    return {};
}

Result<> FTB::loadModpack(FTB::Modpack& modpack,
                          const QJsonObject& object) noexcept
{
    PTRY_ASSIGN(modpack.id, Json::requireInteger64(object, "id"));
    PTRY_ASSIGN(modpack.name, Json::requireString(object, "name"));
    PTRY_ASSIGN(modpack.synopsis, Json::requireString(object, "synopsis"));
    PTRY_ASSIGN(modpack.description,
                Json::requireString(object, "description"));
    PTRY_ASSIGN(modpack.type, Json::requireString(object, "type"));
    PTRY_ASSIGN(modpack.featured, Json::requireBoolean(object, "featured"));
    PTRY_ASSIGN(modpack.installs, Json::requireInteger64(object, "installs"));
    PTRY_ASSIGN(modpack.plays, Json::requireInteger64(object, "plays"));
    PTRY_ASSIGN(modpack.updated, Json::requireInteger64(object, "updated"));

    PTRY_VAR(const auto art_array, Json::requireArray(object, "art"));
    for (const auto& art_raw : art_array)
    {
        PTRY_VAR(const auto art_object, Json::requireObject(art_raw));
        FTB::Art art;
        PTRY(loadArt(art, art_object));
        modpack.art.append(art);
    }

    PTRY_VAR(const auto author_array, Json::requireArray(object, "authors"));
    for (const auto& author_raw : author_array)
    {
        PTRY_VAR(const auto author_object, Json::requireObject(author_raw));
        FTB::Author author;
        PTRY(loadAuthor(author, author_object));
        modpack.authors.append(author);
    }

    PTRY_VAR(const auto version_array, Json::requireArray(object, "versions"));
    for (const auto& version_raw : version_array)
    {
        PTRY_VAR(const auto version_object, Json::requireObject(version_raw));
        FTB::VersionInfo version;
        PTRY(loadVersionInfo(version, version_object));
        modpack.versions.append(version);
    }

    PTRY_VAR(const auto tag_array, Json::requireArray(object, "tags"));
    for (const auto& tag_raw : tag_array)
    {
        PTRY_VAR(const auto tag_object, Json::requireObject(tag_raw));
        FTB::Tag tag;
        PTRY(loadTag(tag, tag_object));
        modpack.tags.append(tag);
    }
    return {};
}

static Result<> loadVersionTarget(FTB::VersionTarget& target,
                                  const QJsonObject& object)
{
    PTRY_ASSIGN(target.id, Json::requireInteger64(object, "id"));
    PTRY_ASSIGN(target.name, Json::requireString(object, "name"));
    PTRY_ASSIGN(target.type, Json::requireString(object, "type"));
    PTRY_ASSIGN(target.version, Json::requireString(object, "version"));
    PTRY_ASSIGN(target.updated, Json::requireInteger64(object, "updated"));
    return {};
}

static Result<> loadVersionFile(FTB::VersionFile& file,
                                const QJsonObject& object)
{
    PTRY_ASSIGN(file.id, Json::requireInteger64(object, "id"));
    PTRY_ASSIGN(file.type, Json::requireString(object, "type"));
    PTRY_ASSIGN(file.path, Json::requireString(object, "path"));
    PTRY_ASSIGN(file.name, Json::requireString(object, "name"));
    PTRY_ASSIGN(file.version, Json::requireString(object, "version"));
    file.url = Json::ensureString(object, "url");  // optional
    PTRY_ASSIGN(file.sha1, Json::requireString(object, "sha1"));
    file.size = Json::ensureInteger64(object, "size", 0);
    PTRY_ASSIGN(file.clientOnly, Json::requireBoolean(object, "clientonly"));
    PTRY_ASSIGN(file.serverOnly, Json::requireBoolean(object, "serveronly"));
    PTRY_ASSIGN(file.optional, Json::requireBoolean(object, "optional"));
    PTRY_ASSIGN(file.updated, Json::requireInteger64(object, "updated"));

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
    PTRY_ASSIGN(version.id, Json::requireInteger64(object, "id"));
    PTRY_ASSIGN(version.parent, Json::requireInteger64(object, "parent"));
    PTRY_ASSIGN(version.name, Json::requireString(object, "name"));
    PTRY_ASSIGN(version.type, Json::requireString(object, "type"));
    PTRY_ASSIGN(version.installs, Json::requireInteger64(object, "installs"));
    PTRY_ASSIGN(version.plays, Json::requireInteger64(object, "plays"));
    PTRY_ASSIGN(version.updated, Json::requireInteger64(object, "updated"));
    PTRY_VAR(const auto specs, Json::requireObject(object, "specs"));
    PTRY(loadSpecs(version.specs, specs));

    PTRY_VAR(const auto target_array, Json::requireArray(object, "targets"));
    for (const auto& target_raw : target_array)
    {
        PTRY_VAR(const auto target_object, Json::requireObject(target_raw));
        FTB::VersionTarget target;
        PTRY(loadVersionTarget(target, target_object));
        version.targets.append(target);
    }

    PTRY_VAR(const auto file_array, Json::requireArray(object, "files"));
    for (const auto& file_raw : file_array)
    {
        PTRY_VAR(const auto file_object, Json::requireObject(file_raw));
        FTB::VersionFile file;
        PTRY(loadVersionFile(file, file_object));
        version.files.append(file);
    }
    return {};
}
