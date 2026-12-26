/* Copyright 2015-2021 MultiMC Contributors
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

#include "JsonFormat.h"

#include <QDateTime>
#include <QJsonArray>
#include <QJsonDocument>
#include <QList>
#include <QObject>
#include <algorithm>
#include <iterator>
#include <memory>
#include <utility>

// FIXME: remove this from here... somehow
#include "minecraft/OneSixVersionFormat.h"
#include "Json.h"

#include "Index.h"
#include "Version.h"
#include "VersionList.h"

using namespace Qt::StringLiterals;

using namespace Json;

namespace Meta
{

MetadataVersion currentFormatVersion() noexcept
{
    return MetadataVersion::InitialRelease;
}

// Index
static Result<VersionListPtr> parseIndexEntry(const QJsonObject& obj)
{
    auto uid = requireString(obj, "uid");
    if (!uid)
    {
        return Unexpected(std::move(uid).error());
    }
    VersionListPtr list = std::make_shared<VersionList>(uid.value());
    list->setName(ensureString(obj, "name", QString()));
    list->setSha256(ensureString(obj, "sha256", QString()));
    return list;
}

static Result<std::shared_ptr<Index>> parseIndexInternal(const QJsonObject& obj)
{
    auto packages_res = requireArray(obj, "packages");
    if (!packages_res)
    {
        return Unexpected(std::move(packages_res).error());
    }
    const QJsonArray packages = std::move(packages_res).value();
    QVector<VersionListPtr> lists;
    lists.reserve(packages.size());
    for (const QJsonValue& item : packages)
    {
        auto item_obj = requireObject(item, u"'packages'"_s);
        if (!item_obj)
        {
            return Unexpected(std::move(item_obj).error());
        }
        auto entry = parseIndexEntry(item_obj.value());
        if (!entry)
        {
            return Unexpected(std::move(entry).error());
        }
        lists.push_back(std::move(entry).value());
    }
    return std::make_shared<Index>(lists);
}

// Version
static Result<VersionPtr> parseCommonVersion(const QString& uid,
                                             const QJsonObject& obj)
{
    auto version_str = requireString(obj, "version");
    if (!version_str)
    {
        return Unexpected(std::move(version_str).error());
    }
    auto release_time = requireString(obj, "releaseTime");
    if (!release_time)
    {
        return Unexpected(std::move(release_time).error());
    }
    VersionPtr version = std::make_shared<Version>(uid, version_str.value());
    version->setTime(QDateTime::fromString(release_time.value(), Qt::ISODate)
                         .toMSecsSinceEpoch() /
                     1000);
    version->setType(ensureString(obj, "type", QString()));
    version->setRecommended(ensureBoolean(obj, "recommended", false));
    version->setVolatile(ensureBoolean(obj, "volatile", false));
    RequireSet required;
    RequireSet conflicts;
    if (auto res = parseRequires(obj, &required, u"requires"_s); !res)
    {
        return Unexpected(std::move(res).error());
    }
    if (auto res = parseRequires(obj, &conflicts, u"conflicts"_s); !res)
    {
        return Unexpected(std::move(res).error());
    }
    version->setRequires(required, conflicts);
    return version;
}

static Result<std::shared_ptr<Version>> parseVersionInternal(
    const QJsonObject& obj)
{
    auto uid = requireString(obj, "uid");
    if (!uid)
    {
        return Unexpected(std::move(uid).error());
    }
    auto version_res = parseCommonVersion(uid.value(), obj);
    if (!version_res)
    {
        return Unexpected(std::move(version_res).error());
    }
    VersionPtr version = std::move(version_res).value();

    auto data_res = OneSixVersionFormat::versionFileFromJson(
        QJsonDocument(obj),
        u"%1/%2.json"_s.arg(version->uid(), version->version()),
        obj.contains(u"order"_s));
    if (!data_res)
    {
        return Unexpected(std::move(data_res).error());
    }
    version->setData(std::move(data_res).value());
    return version;
}

// Version list / package
static Result<std::shared_ptr<VersionList>> parseVersionListInternal(
    const QJsonObject& obj)
{
    auto uid_res = requireString(obj, "uid");
    if (!uid_res)
    {
        return Unexpected(std::move(uid_res).error());
    }
    const QString uid = std::move(uid_res).value();

    auto raw_versions_res = requireArray(obj, "versions");
    if (!raw_versions_res)
    {
        return Unexpected(std::move(raw_versions_res).error());
    }
    const QJsonArray raw_versions = std::move(raw_versions_res).value();
    QVector<VersionPtr> versions;
    versions.reserve(raw_versions.size());
    for (const QJsonValue& item : raw_versions)
    {
        auto version_obj_res = requireObject(item, u"'versions'"_s);
        if (!version_obj_res)
        {
            return Unexpected(std::move(version_obj_res).error());
        }
        const QJsonObject version_obj = std::move(version_obj_res).value();
        auto version_res = parseCommonVersion(uid, version_obj);
        if (!version_res)
        {
            return Unexpected(std::move(version_res).error());
        }
        VersionPtr version = std::move(version_res).value();
        version->setProvidesRecommendations();
        version->setSha256(ensureString(version_obj, "sha256", QString()));
        versions.push_back(std::move(version));
    }

    VersionListPtr list = std::make_shared<VersionList>(uid);
    list->setName(ensureString(obj, "name", QString()));
    list->setVersions(versions);
    return list;
}

MetadataVersion parseFormatVersion(const QJsonObject& obj,
                                   bool required) noexcept
{
    if (!obj.contains(u"formatVersion"_s))
    {
        if (required)
        {
            return MetadataVersion::Invalid;
        }
        return MetadataVersion::InitialRelease;
    }
    if (!obj.value(u"formatVersion"_s).isDouble())
    {
        return MetadataVersion::Invalid;
    }
    switch (obj.value(u"formatVersion"_s).toInt())
    {
        case 0:
        case 1:
            return MetadataVersion::InitialRelease;
        default:
            return MetadataVersion::Invalid;
    }
}

void serializeFormatVersion(QJsonObject& obj,
                            Meta::MetadataVersion version) noexcept
{
    if (version == MetadataVersion::Invalid)
    {
        return;
    }
    obj.insert(u"formatVersion"_s, int(version));
}

Result<> parseIndex(const QJsonObject& obj, Index* ptr) noexcept
{
    const MetadataVersion version = parseFormatVersion(obj);
    switch (version)
    {
        case MetadataVersion::InitialRelease:
        {
            auto parsed = parseIndexInternal(obj);
            if (!parsed)
            {
                return Unexpected(std::move(parsed).error());
            }
            ptr->merge(parsed.value());
            return {};
        }
        case MetadataVersion::Invalid:
            return Unexpected(QObject::tr("Unknown format version!"));
    }
    return Unexpected(QObject::tr("Unknown format version!"));
}

Result<> parseVersionList(const QJsonObject& obj, VersionList* ptr) noexcept
{
    const MetadataVersion version = parseFormatVersion(obj);
    switch (version)
    {
        case MetadataVersion::InitialRelease:
        {
            auto parsed = parseVersionListInternal(obj);
            if (!parsed)
            {
                return Unexpected(std::move(parsed).error());
            }
            ptr->merge(parsed.value());
            return {};
        }
        case MetadataVersion::Invalid:
            return Unexpected(QObject::tr("Unknown format version!"));
    }
    return Unexpected(QObject::tr("Unknown format version!"));
}

Result<> parseVersion(const QJsonObject& obj, Version* ptr) noexcept
{
    const MetadataVersion version = parseFormatVersion(obj);
    switch (version)
    {
        case MetadataVersion::InitialRelease:
        {
            auto parsed = parseVersionInternal(obj);
            if (!parsed)
            {
                return Unexpected(std::move(parsed).error());
            }
            ptr->merge(parsed.value());
            return {};
        }
        case MetadataVersion::Invalid:
            return Unexpected(QObject::tr("Unknown format version!"));
    }
    return Unexpected(QObject::tr("Unknown format version!"));
}

/*
[
{"uid":"foo", "equals":"version"}
]
*/
Result<> parseRequires(const QJsonObject& obj, RequireSet* ptr,
                       const QString& key) noexcept
{
    if (obj.contains(key))
    {
        auto requires_array_res = requireArray(obj, key);
        if (!requires_array_res)
        {
            return Unexpected(std::move(requires_array_res).error());
        }
        const QJsonArray requires_array = std::move(requires_array_res).value();
        for (const QJsonValue& item : requires_array)
        {
            auto require_object_res = requireObject(item);
            if (!require_object_res)
            {
                return Unexpected(std::move(require_object_res).error());
            }
            const QJsonObject require_object =
                std::move(require_object_res).value();
            auto uid_res = requireString(require_object, u"uid"_s);
            if (!uid_res)
            {
                return Unexpected(std::move(uid_res).error());
            }
            const QString equals =
                ensureString(require_object, u"equals"_s, QString());
            const QString suggests =
                ensureString(require_object, u"suggests"_s, QString());
            ptr->insert({std::move(uid_res).value(), equals, suggests});
        }
    }
    return {};
}
void serializeRequires(QJsonObject& obj, const RequireSet* ptr,
                       const QString& key) noexcept
{
    if (!ptr || ptr->empty())
    {
        return;
    }
    QJsonArray output_array;
    for (const Require& require : *ptr)
    {
        QJsonObject require_object;
        require_object.insert(u"uid"_s, require.uid);
        if (!require.equalsVersion.isEmpty())
        {
            require_object.insert(u"equals"_s, require.equalsVersion);
        }
        if (!require.suggests.isEmpty())
        {
            require_object.insert(u"suggests"_s, require.suggests);
        }
        output_array.append(require_object);
    }
    obj.insert(key, output_array);
}

}  // namespace Meta
