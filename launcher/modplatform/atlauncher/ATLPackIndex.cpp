/*
 * Copyright 2020-2021 Jamie Mansfield <jmansfield@cadixdev.org>
 * Copyright 2021 Petr Mrazek <peterix@gmail.com>
 *
 * Licensed under the Apache License, Version 2.0 (the "License");
 * you may not use this file except in compliance with the License.
 * You may obtain a copy of the License at
 *
 *     http://www.apache.org/licenses/LICENSE-2.0
 *
 * Unless required by applicable law or agreed to in writing, software
 * distributed under the License is distributed on an "AS IS" BASIS,
 * WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
 * See the License for the specific language governing permissions and
 * limitations under the License.
 */

#include "ATLPackIndex.h"

#include <QRegularExpression>

#include "Json.h"

using namespace Qt::StringLiterals;

namespace
{
Result<> loadIndexedVersion(ATLauncher::IndexedVersion& version,
                            const QJsonObject& object)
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
    return {};
}
}  // namespace

Result<> ATLauncher::loadIndexedPack(ATLauncher::IndexedPack& pack,
                                     const QJsonObject& object) noexcept
{
    auto id_res = Json::requireInteger(object, "id");
    if (!id_res)
    {
        return Unexpected(std::move(id_res).error());
    }
    pack.id = id_res.value();

    auto position_res = Json::requireInteger(object, "position");
    if (!position_res)
    {
        return Unexpected(std::move(position_res).error());
    }
    pack.position = position_res.value();

    auto name_res = Json::requireString(object, "name");
    if (!name_res)
    {
        return Unexpected(std::move(name_res).error());
    }
    pack.name = std::move(name_res).value();

    auto type_res = Json::requireString(object, "type");
    if (!type_res)
    {
        return Unexpected(std::move(type_res).error());
    }
    pack.type = type_res.value() == "private"_L1 ? ATLauncher::PackType::Private
                                                 : ATLauncher::PackType::Public;

    auto versions_res = Json::requireArray(object, "versions");
    if (!versions_res)
    {
        return Unexpected(std::move(versions_res).error());
    }
    const auto versions = std::move(versions_res).value();
    for (const auto version_value : versions)
    {
        auto version_object_res = Json::requireObject(version_value);
        if (!version_object_res)
        {
            return Unexpected(std::move(version_object_res).error());
        }
        ATLauncher::IndexedVersion version;
        auto load_res =
            loadIndexedVersion(version, version_object_res.value());
        if (!load_res)
        {
            return Unexpected(std::move(load_res).error());
        }
        pack.versions.append(version);
    }
    pack.system = Json::ensureBoolean(object, "system", false);
    pack.description = Json::ensureString(object, "description", u""_s);

    static const QRegularExpression non_alphanumeric(u"[^A-Za-z0-9]"_s);
    pack.safeName = pack.name;
    pack.safeName.remove(non_alphanumeric);
    return {};
}
