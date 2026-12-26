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

MetadataVersion currentFormatVersion()
{
    return MetadataVersion::InitialRelease;
}

// Index
static VersionListPtr parseIndexEntry(const QJsonObject& obj)
{
    VersionListPtr list =
        std::make_shared<VersionList>(requireString(obj, "uid"));
    list->setName(ensureString(obj, "name", QString()));
    list->setSha256(ensureString(obj, "sha256", QString()));
    return list;
}

static std::shared_ptr<Index> parseIndexInternal(const QJsonObject& obj)
{
    const QJsonArray packages = requireArray(obj, "packages");
    QVector<VersionListPtr> lists;
    lists.reserve(packages.size());
    for (const QJsonValue& item : packages)
    {
        lists.push_back(parseIndexEntry(requireObject(item, u"'packages'"_s)));
    }
    return std::make_shared<Index>(lists);
}

// Version
static VersionPtr parseCommonVersion(const QString& uid, const QJsonObject& obj)
{
    VersionPtr version =
        std::make_shared<Version>(uid, requireString(obj, "version"));
    version->setTime(
        QDateTime::fromString(requireString(obj, "releaseTime"), Qt::ISODate)
            .toMSecsSinceEpoch() /
        1000);
    version->setType(ensureString(obj, "type", QString()));
    version->setRecommended(ensureBoolean(obj, "recommended", false));
    version->setVolatile(ensureBoolean(obj, "volatile", false));
    RequireSet required, conflicts;
    parseRequires(obj, &required, u"requires"_s);
    parseRequires(obj, &conflicts, u"conflicts"_s);
    version->setRequires(required, conflicts);
    return version;
}

static std::shared_ptr<Version> parseVersionInternal(const QJsonObject& obj)
{
    VersionPtr version = parseCommonVersion(requireString(obj, "uid"), obj);

    version->setData(OneSixVersionFormat::versionFileFromJson(
        QJsonDocument(obj),
        u"%1/%2.json"_s.arg(version->uid(), version->version()),
        obj.contains(u"order"_s)));
    return version;
}

// Version list / package
static std::shared_ptr<VersionList> parseVersionListInternal(
    const QJsonObject& obj)
{
    const QString uid = requireString(obj, "uid");

    const QJsonArray versionsRaw = requireArray(obj, "versions");
    QVector<VersionPtr> versions;
    versions.reserve(versionsRaw.size());
    for (const QJsonValue& item : versionsRaw)
    {
        const QJsonObject version_obj = requireObject(item, u"'versions'"_s);
        auto version = parseCommonVersion(uid, version_obj);
        version->setProvidesRecommendations();
        version->setSha256(ensureString(version_obj, "sha256", QString()));
        versions.push_back(version);
    }

    VersionListPtr list = std::make_shared<VersionList>(uid);
    list->setName(ensureString(obj, "name", QString()));
    list->setVersions(versions);
    return list;
}

MetadataVersion parseFormatVersion(const QJsonObject& obj, bool required)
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

void serializeFormatVersion(QJsonObject& obj, Meta::MetadataVersion version)
{
    if (version == MetadataVersion::Invalid)
    {
        return;
    }
    obj.insert(u"formatVersion"_s, int(version));
}

void parseIndex(const QJsonObject& obj, Index* ptr)
{
    const MetadataVersion version = parseFormatVersion(obj);
    switch (version)
    {
        case MetadataVersion::InitialRelease:
            ptr->merge(parseIndexInternal(obj));
            break;
        case MetadataVersion::Invalid:
            throw ParseException(QObject::tr("Unknown format version!"));
    }
}

void parseVersionList(const QJsonObject& obj, VersionList* ptr)
{
    const MetadataVersion version = parseFormatVersion(obj);
    switch (version)
    {
        case MetadataVersion::InitialRelease:
            ptr->merge(parseVersionListInternal(obj));
            break;
        case MetadataVersion::Invalid:
            throw ParseException(QObject::tr("Unknown format version!"));
    }
}

void parseVersion(const QJsonObject& obj, Version* ptr)
{
    const MetadataVersion version = parseFormatVersion(obj);
    switch (version)
    {
        case MetadataVersion::InitialRelease:
            ptr->merge(parseVersionInternal(obj));
            break;
        case MetadataVersion::Invalid:
            throw ParseException(QObject::tr("Unknown format version!"));
    }
}

/*
[
{"uid":"foo", "equals":"version"}
]
*/
void parseRequires(const QJsonObject& obj, RequireSet* ptr,
                   const QString& keyName)
{
    if (obj.contains(keyName))
    {
        auto reqArray = requireArray(obj, keyName);
        auto iter = reqArray.begin();
        while (iter != reqArray.end())
        {
            auto reqObject = requireObject(*iter);
            auto uid = requireString(reqObject, u"uid"_s);
            auto equals = ensureString(reqObject, u"equals"_s, QString());
            auto suggests = ensureString(reqObject, u"suggests"_s, QString());
            ptr->insert({uid, equals, suggests});
            iter++;
        }
    }
}
void serializeRequires(QJsonObject& obj, const RequireSet* ptr,
                       const QString& keyName)
{
    if (!ptr || ptr->empty())
    {
        return;
    }
    QJsonArray arrOut;
    for (auto& iter : *ptr)
    {
        QJsonObject reqOut;
        reqOut.insert(u"uid"_s, iter.uid);
        if (!iter.equalsVersion.isEmpty())
        {
            reqOut.insert(u"equals"_s, iter.equalsVersion);
        }
        if (!iter.suggests.isEmpty())
        {
            reqOut.insert(u"suggests"_s, iter.suggests);
        }
        arrOut.append(reqOut);
    }
    obj.insert(keyName, arrOut);
}

}  // namespace Meta
