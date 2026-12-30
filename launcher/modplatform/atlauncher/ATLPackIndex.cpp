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
    PTRY_ASSIGN(version.version, Json::requireString(object, "version"));
    PTRY_ASSIGN(version.minecraft, Json::requireString(object, "minecraft"));
    return {};
}
}  // namespace

Result<> ATLauncher::loadIndexedPack(ATLauncher::IndexedPack& pack,
                                     const QJsonObject& object) noexcept
{
    PTRY_ASSIGN(pack.id, Json::requireInteger(object, "id"));
    PTRY_ASSIGN(pack.position, Json::requireInteger(object, "position"));
    PTRY_ASSIGN(pack.name, Json::requireString(object, "name"));
    PTRY_VAR(const auto type, Json::requireString(object, "type"));
    pack.type = type == "private"_L1 ? ATLauncher::PackType::Private
                                     : ATLauncher::PackType::Public;

    PTRY_VAR(const auto versions, Json::requireArray(object, "versions"));
    for (const auto version_value : versions)
    {
        PTRY_VAR(const auto version_object, Json::requireObject(version_value));
        ATLauncher::IndexedVersion version;
        PTRY(loadIndexedVersion(version, version_object));
        pack.versions.append(version);
    }
    pack.system = Json::ensureBoolean(object, "system", false);
    pack.description = Json::ensureString(object, "description", u""_s);

    static const QRegularExpression non_alphanumeric(u"[^A-Za-z0-9]"_s);
    pack.safeName = pack.name;
    pack.safeName.remove(non_alphanumeric);
    return {};
}
