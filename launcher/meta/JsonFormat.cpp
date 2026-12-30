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
#include <QHash>
#include <QJsonArray>
#include <QJsonDocument>
#include <QList>
#include <QObject>
#include <algorithm>
#include <iterator>
#include <memory>
#include <utility>

// FIXME: remove this from here... somehow
#include "Json.h"
#include "minecraft/OneSixVersionFormat.h"

#include "Index.h"
#include "Version.h"
#include "VersionList.h"

using namespace Qt::StringLiterals;

using namespace Json;

namespace Meta
{

namespace
{

QString internVersionType(const QString& value)
{
    static const QString k_release = u"release"_s;
    static const QString k_snapshot = u"snapshot"_s;
    static const QString k_old_beta = u"old_beta"_s;
    static const QString k_old_alpha = u"old_alpha"_s;
    if (value == k_release)
    {
        return k_release;
    }
    if (value == k_snapshot)
    {
        return k_snapshot;
    }
    if (value == k_old_beta)
    {
        return k_old_beta;
    }
    if (value == k_old_alpha)
    {
        return k_old_alpha;
    }
    return value;
}

QString internComponentUid(const QString& value)
{
    static const QString k_mc = u"net.minecraft"_s;
    static const QString k_lwjgl3 = u"org.lwjgl3"_s;
    static const QString k_lwjgl = u"org.lwjgl"_s;
    static const QString k_intermediary = u"net.fabricmc.intermediary"_s;
    if (value == k_mc)
    {
        return k_mc;
    }
    if (value == k_lwjgl3)
    {
        return k_lwjgl3;
    }
    if (value == k_lwjgl)
    {
        return k_lwjgl;
    }
    if (value == k_intermediary)
    {
        return k_intermediary;
    }
    return value;
}

QString internPooled(const QString& value, QHash<QString, QString>* pool)
{
    if (!pool || value.isEmpty())
    {
        return value;
    }
    const auto it = pool->constFind(value);
    if (it != pool->cend())
    {
        return it.value();
    }
    pool->insert(value, value);
    return value;
}

Result<RequireSet> parseRequiresPooled(const QJsonObject& obj,
                                       const QString& key,
                                       QHash<QString, QString>* pool) noexcept
{
    RequireSet result;
    if (obj.contains(key))
    {
        PTRY_VAR(const QJsonArray requires_array, requireArray(obj, key));
        result.reserve(static_cast<size_t>(requires_array.size()));
        for (const QJsonValue& item : requires_array)
        {
            PTRY_VAR(const QJsonObject require_object, requireObject(item));
            PTRY_VAR(const QString raw_uid,
                     requireString(require_object, "uid"));
            const QString uid = internComponentUid(raw_uid);
            const QString equals =
                internPooled(ensureString(require_object, "equals"), pool);
            const QString suggests =
                internPooled(ensureString(require_object, "suggests"), pool);
            result.insert({uid, equals, suggests});
        }
    }
    return result;
}

struct ParsedVersionList
{
    QString m_name;
    QVector<VersionPtr> m_versions;
};

}  // namespace

// Index
static Result<VersionListPtr> parseIndexEntry(const QJsonObject& obj)
{
    PTRY_VAR(const auto uid, requireString(obj, "uid"));
    VersionListPtr list = std::make_shared<VersionList>(uid);
    list->setName(ensureString(obj, "name", QString()));
    list->setSha256(ensureString(obj, "sha256", QString()));
    return list;
}

static Result<std::shared_ptr<Index>> parseIndexInternal(const QJsonObject& obj)
{
    PTRY_VAR(const QJsonArray packages, requireArray(obj, "packages"));
    QVector<VersionListPtr> lists;
    lists.reserve(packages.size());
    for (const QJsonValue& item : packages)
    {
        PTRY_VAR(const auto item_obj, requireObject(item, "'packages'"_L1));
        PTRY_VAR(auto entry, parseIndexEntry(item_obj));
        lists.push_back(std::move(entry));
    }
    return std::make_shared<Index>(lists);
}

// Version
static Result<VersionPtr> parseCommonVersion(const QString& uid,
                                             const QJsonObject& obj,
                                             QHash<QString, QString>* pool)
{
    PTRY_VAR(const auto version_str, requireString(obj, "version"));
    PTRY_VAR(const auto release_time, requireString(obj, "releaseTime"));
    VersionPtr version = std::make_shared<Version>(uid, version_str);
    version->setTime(
        QDateTime::fromString(release_time, Qt::ISODate).toMSecsSinceEpoch() /
        1000);
    version->setType(internVersionType(ensureString(obj, "type", QString())));
    version->setRecommended(ensureBoolean(obj, "recommended", false));
    version->setVolatile(ensureBoolean(obj, "volatile", false));
    PTRY_VAR(auto required, parseRequiresPooled(obj, u"requires"_s, pool));
    PTRY_VAR(auto conflicts, parseRequiresPooled(obj, u"conflicts"_s, pool));
    version->setRequires(std::move(required), std::move(conflicts));
    return version;
}

static Result<std::shared_ptr<Version>> parseVersionInternal(
    const QJsonObject& obj)
{
    PTRY_VAR(const auto uid, requireString(obj, "uid"));
    PTRY_VAR(VersionPtr version, parseCommonVersion(uid, obj, nullptr));
    PTRY_VAR(auto data,
             OneSixVersionFormat::versionFileFromJson(
                 QJsonDocument(obj),
                 u"%1/%2.json"_s.arg(version->uid(), version->version()),
                 obj.contains("order"_L1)));
    version->setData(std::move(data));
    return version;
}

// Version list / package
static Result<ParsedVersionList> parseVersionListInternal(
    const QJsonObject& obj)
{
    PTRY_VAR(const QString uid, requireString(obj, "uid"));
    PTRY_VAR(const QJsonArray raw_versions, requireArray(obj, "versions"));
    ParsedVersionList out;
    out.m_name = ensureString(obj, "name", QString());
    out.m_versions.reserve(raw_versions.size());
    QHash<QString, QString> intern_pool;
    for (const QJsonValue& item : raw_versions)
    {
        PTRY_VAR(const QJsonObject version_obj,
                 requireObject(item, "'versions'"_L1));
        PTRY_VAR(VersionPtr version,
                 parseCommonVersion(uid, version_obj, &intern_pool));
        version->setProvidesRecommendations();
        version->setSha256(ensureString(version_obj, "sha256", QString()));
        out.m_versions.push_back(std::move(version));
    }

    return out;
}

Result<MetadataVersion> parseFormatVersion(const QJsonObject& obj,
                                           bool required) noexcept
{
    if (!obj.contains("formatVersion"_L1))
    {
        if (required)
        {
            return Unexpected(u"Missing formatVersion field."_s);
        }
        return MetadataVersion::InitialRelease;
    }
    const QJsonValue format_version = obj.value("formatVersion"_L1);
    if (!format_version.isDouble())
    {
        return Unexpected(u"formatVersion must be a number."_s);
    }
    const int version_num = format_version.toInt();
    switch (version_num)
    {
        case 0:
        case 1:
            return MetadataVersion::InitialRelease;
        default:
            return Unexpected(
                u"Unknown format version %1!"_s.arg(version_num));
    }
}

void serializeFormatVersion(QJsonObject& obj,
                            Meta::MetadataVersion version) noexcept
{
    if (version == MetadataVersion::Invalid)
    {
        return;
    }
    obj.insert(u"formatVersion"_s, static_cast<int>(version));
}

Result<> parseIndex(const QJsonObject& obj, Index* ptr) noexcept
{
    PTRY(parseFormatVersion(obj));
    PTRY_VAR(const auto parsed, parseIndexInternal(obj));
    ptr->merge(parsed);
    return {};
}

Result<> parseVersionList(const QJsonObject& obj, VersionList* ptr) noexcept
{
    PTRY(parseFormatVersion(obj));
    PTRY_VAR(auto parsed, parseVersionListInternal(obj));
    ptr->mergeParsed(parsed.m_name, parsed.m_versions);
    return {};
}

Result<> parseVersion(const QJsonObject& obj, Version* ptr) noexcept
{
    PTRY(parseFormatVersion(obj));
    PTRY_VAR(const auto parsed, parseVersionInternal(obj));
    ptr->merge(parsed);
    return {};
}

/*
[
{"uid":"foo", "equals":"version"}
]
*/
Result<RequireSet> parseRequires(const QJsonObject& obj,
                                 const QString& key) noexcept
{
    return parseRequiresPooled(obj, key, nullptr);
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
