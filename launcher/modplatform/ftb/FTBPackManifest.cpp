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

static void loadSpecs(FTB::Specs& specs, const QJsonObject& object)
{
    specs.id = Json::requireInteger64(object, "id");
    specs.minimum = Json::requireInteger(object, "minimum");
    specs.recommended = Json::requireInteger(object, "recommended");
}

static void loadTag(FTB::Tag& tag, const QJsonObject& object)
{
    tag.id = Json::requireInteger64(object, "id");
    tag.name = Json::requireString(object, "name");
}

static void loadArt(FTB::Art& art, const QJsonObject& object)
{
    art.id = Json::requireInteger64(object, "id");
    art.url = Json::requireString(object, "url");
    art.type = Json::requireString(object, "type");
    art.width = Json::requireInteger(object, "width");
    art.height = Json::requireInteger(object, "height");
    art.compressed = Json::requireBoolean(object, "compressed");
    art.sha1 = Json::requireString(object, "sha1");
    art.updated = Json::requireInteger64(object, "updated");
}

static void loadAuthor(FTB::Author& author, const QJsonObject& object)
{
    author.id = Json::requireInteger64(object, "id");
    author.name = Json::requireString(object, "name");
    author.type = Json::requireString(object, "type");
    author.website = Json::requireString(object, "website");
    author.updated = Json::requireInteger64(object, "updated");
}

static void loadVersionInfo(FTB::VersionInfo& version,
                            const QJsonObject& object)
{
    version.id = Json::requireInteger64(object, "id");
    version.name = Json::requireString(object, "name");
    version.type = Json::requireString(object, "type");
    version.updated = Json::requireInteger64(object, "updated");
    const auto specs = Json::requireObject(object, "specs");
    loadSpecs(version.specs, specs);
}

void FTB::loadModpack(FTB::Modpack& modpack, const QJsonObject& object)
{
    modpack.id = Json::requireInteger64(object, "id");
    modpack.name = Json::requireString(object, "name");
    modpack.synopsis = Json::requireString(object, "synopsis");
    modpack.description = Json::requireString(object, "description");
    modpack.type = Json::requireString(object, "type");
    modpack.featured = Json::requireBoolean(object, "featured");
    modpack.installs = Json::requireInteger64(object, "installs");
    modpack.plays = Json::requireInteger64(object, "plays");
    modpack.updated = Json::requireInteger64(object, "updated");
    const auto art_array = Json::requireArray(object, "art");
    for (const auto& art_raw : art_array)
    {
        const auto art_object = Json::requireObject(art_raw);
        FTB::Art art;
        loadArt(art, art_object);
        modpack.art.append(art);
    }
    const auto author_array = Json::requireArray(object, "authors");
    for (const auto& author_raw : author_array)
    {
        const auto author_object = Json::requireObject(author_raw);
        FTB::Author author;
        loadAuthor(author, author_object);
        modpack.authors.append(author);
    }
    const auto version_array = Json::requireArray(object, "versions");
    for (const auto& version_raw : version_array)
    {
        const auto version_object = Json::requireObject(version_raw);
        FTB::VersionInfo version;
        loadVersionInfo(version, version_object);
        modpack.versions.append(version);
    }
    const auto tag_array = Json::requireArray(object, "tags");
    for (const auto& tag_raw : tag_array)
    {
        const auto tag_object = Json::requireObject(tag_raw);
        FTB::Tag tag;
        loadTag(tag, tag_object);
        modpack.tags.append(tag);
    }
}

static void loadVersionTarget(FTB::VersionTarget& target,
                              const QJsonObject& object)
{
    target.id = Json::requireInteger64(object, "id");
    target.name = Json::requireString(object, "name");
    target.type = Json::requireString(object, "type");
    target.version = Json::requireString(object, "version");
    target.updated = Json::requireInteger64(object, "updated");
}

static void loadVersionFile(FTB::VersionFile& file, const QJsonObject& object)
{
    file.id = Json::requireInteger64(object, "id");
    file.type = Json::requireString(object, "type");
    file.path = Json::requireString(object, "path");
    file.name = Json::requireString(object, "name");
    file.version = Json::requireString(object, "version");
    file.url = Json::ensureString(object, "url");  // optional
    file.sha1 = Json::requireString(object, "sha1");
    file.size = Json::ensureInteger64(object, "size", 0);
    file.clientOnly = Json::requireBoolean(object, "clientonly");
    file.serverOnly = Json::requireBoolean(object, "serveronly");
    file.optional = Json::requireBoolean(object, "optional");
    file.updated = Json::requireInteger64(object, "updated");
    const auto curseforge_object =
        Json::ensureObject(object, "curseforge");  // optional
    file.curseforge.project_id =
        Json::ensureString(curseforge_object, "project").toInt();
    file.curseforge.file_id =
        Json::ensureString(curseforge_object, "file").toInt();
}

void FTB::loadVersion(FTB::Version& version, const QJsonObject& object)
{
    version.id = Json::requireInteger64(object, "id");
    version.parent = Json::requireInteger64(object, "parent");
    version.name = Json::requireString(object, "name");
    version.type = Json::requireString(object, "type");
    version.installs = Json::requireInteger64(object, "installs");
    version.plays = Json::requireInteger64(object, "plays");
    version.updated = Json::requireInteger64(object, "updated");
    const auto specs = Json::requireObject(object, "specs");
    loadSpecs(version.specs, specs);
    const auto target_array = Json::requireArray(object, "targets");
    for (const auto& target_raw : target_array)
    {
        const auto target_object = Json::requireObject(target_raw);
        FTB::VersionTarget target;
        loadVersionTarget(target, target_object);
        version.targets.append(target);
    }
    const auto file_array = Json::requireArray(object, "files");
    for (const auto& file_raw : file_array)
    {
        const auto file_object = Json::requireObject(file_raw);
        FTB::VersionFile file;
        loadVersionFile(file, file_object);
        version.files.append(file);
    }
}

// static void loadVersionChangelog(FTB::VersionChangelog & m, QJsonObject &
// obj)
//{
//     m.content = Json::requireString(obj, "content");
//     m.updated = Json::requireInteger(obj, "updated");
// }
