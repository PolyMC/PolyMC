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
 *      Copyright 2013-2021 MultiMC Contributors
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

#include "MojangVersionFormat.h"
#include "Logging.h"
#include "AssetsUtils.h"
#include "MojangDownloadInfo.h"
#include "Rule.h"

#include <QDebug>
#include <QJsonArray>
#include <QObject>
#include <memory>
#include <utility>

#include "Json.h"

using namespace Qt::StringLiterals;
using namespace Json;
#include "ParseUtils.h"
#include <BuildConfig.h>

static const int CURRENT_MINIMUM_LAUNCHER_VERSION = 18;

static MojangAssetIndexInfo::Ptr assetIndexFromJson(const QJsonObject& obj);
static MojangDownloadInfo::Ptr downloadInfoFromJson(const QJsonObject& obj);
static MojangLibraryDownloadInfo::Ptr libDownloadInfoFromJson(
    const QJsonObject& libObj);
static QJsonObject assetIndexToJson(MojangAssetIndexInfo::Ptr assetidxinfo);
static QJsonObject libDownloadInfoToJson(
    MojangLibraryDownloadInfo::Ptr libinfo);
static QJsonObject downloadInfoToJson(MojangDownloadInfo::Ptr info);

namespace Bits
{
static void readString(const QJsonObject& root, const QString& key,
                       QString& variable)
{
    if (root.contains(key))
    {
        variable = requireString(root.value(key));
    }
}

static void readDownloadInfo(MojangDownloadInfo::Ptr out,
                             const QJsonObject& obj)
{
    // optional, not used
    readString(obj, u"path"_s, out->path);
    // required!
    out->sha1 = requireString(obj, "sha1");
    out->url = requireString(obj, "url");
    out->size = requireInteger(obj, "size");
}

static void readAssetIndex(MojangAssetIndexInfo::Ptr out,
                           const QJsonObject& obj)
{
    out->totalSize = requireInteger(obj, "totalSize");
    out->id = requireString(obj, "id");
    if (!AssetsUtils::isValidAssetsId(out->id))
    {
        throw JSONValidationError(
            u"Asset index id '%1' is invalid."_s.arg(out->id));
    }
    // out->known = true;
}
}  // namespace Bits

MojangDownloadInfo::Ptr downloadInfoFromJson(const QJsonObject& obj)
{
    auto out = std::make_shared<MojangDownloadInfo>();
    Bits::readDownloadInfo(out, obj);
    return out;
}

MojangAssetIndexInfo::Ptr assetIndexFromJson(const QJsonObject& obj)
{
    auto out = std::make_shared<MojangAssetIndexInfo>();
    Bits::readDownloadInfo(out, obj);
    Bits::readAssetIndex(out, obj);
    return out;
}

QJsonObject downloadInfoToJson(MojangDownloadInfo::Ptr info)
{
    QJsonObject out;
    if (!info->path.isNull())
    {
        out.insert(u"path"_s, info->path);
    }
    out.insert(u"sha1"_s, info->sha1);
    out.insert(u"size"_s, info->size);
    out.insert(u"url"_s, info->url);
    return out;
}

MojangLibraryDownloadInfo::Ptr libDownloadInfoFromJson(
    const QJsonObject& libObj)
{
    auto out = std::make_shared<MojangLibraryDownloadInfo>();
    auto dlObj = requireObject(libObj.value(u"downloads"_s));
    if (dlObj.contains(u"artifact"_s))
    {
        out->artifact = downloadInfoFromJson(requireObject(dlObj, "artifact"));
    }
    if (dlObj.contains(u"classifiers"_s))
    {
        auto classifiersObj = requireObject(dlObj, "classifiers");
        for (auto iter = classifiersObj.begin(); iter != classifiersObj.end();
             iter++)
        {
            auto classifier = iter.key();
            auto classifierObj = requireObject(iter.value());
            out->classifiers[classifier] = downloadInfoFromJson(classifierObj);
        }
    }
    return out;
}

QJsonObject libDownloadInfoToJson(MojangLibraryDownloadInfo::Ptr libinfo)
{
    QJsonObject out;
    if (libinfo->artifact)
    {
        out.insert(u"artifact"_s, downloadInfoToJson(libinfo->artifact));
    }
    if (libinfo->classifiers.size())
    {
        QJsonObject classifiersOut;
        for (auto iter = libinfo->classifiers.begin();
             iter != libinfo->classifiers.end(); iter++)
        {
            classifiersOut.insert(iter.key(), downloadInfoToJson(iter.value()));
        }
        out.insert(u"classifiers"_s, classifiersOut);
    }
    return out;
}

QJsonObject assetIndexToJson(MojangAssetIndexInfo::Ptr info)
{
    QJsonObject out;
    if (!info->path.isNull())
    {
        out.insert(u"path"_s, info->path);
    }
    out.insert(u"sha1"_s, info->sha1);
    out.insert(u"size"_s, info->size);
    out.insert(u"url"_s, info->url);
    out.insert(u"totalSize"_s, info->totalSize);
    out.insert(u"id"_s, info->id);
    return out;
}

void MojangVersionFormat::readVersionProperties(const QJsonObject& in,
                                                VersionFile* out)
{
    Bits::readString(in, u"id"_s, out->minecraftVersion);
    Bits::readString(in, u"mainClass"_s, out->mainClass);
    Bits::readString(in, u"minecraftArguments"_s, out->minecraftArguments);
    if (out->minecraftArguments.isEmpty())
    {
        QString processArguments;
        Bits::readString(in, u"processArguments"_s, processArguments);
        QString toCompare = processArguments.toLower();
        if (toCompare == "legacy"_L1)
        {
            out->minecraftArguments = u" ${auth_player_name} ${auth_session}"_s;
        }
        else if (toCompare == "username_session"_L1)
        {
            out->minecraftArguments =
                u"--username ${auth_player_name} --session ${auth_session}"_s;
        }
        else if (toCompare == "username_session_version"_L1)
        {
            out->minecraftArguments =
                u"--username ${auth_player_name} --session ${auth_session} "
                "--version ${profile_name}"_s;
        }
        else if (!toCompare.isEmpty())
        {
            out->addProblem(
                ProblemSeverity::Error,
                QObject::tr("processArguments is set to unknown value '%1'")
                    .arg(processArguments));
        }
    }
    Bits::readString(in, u"type"_s, out->type);

    Bits::readString(in, u"assets"_s, out->assets);
    if (in.contains(u"assetIndex"_s))
    {
        out->mojangAssetIndex =
            assetIndexFromJson(requireObject(in, "assetIndex"));
    }
    else if (!out->assets.isNull())
    {
        if (!AssetsUtils::isValidAssetsId(out->assets))
        {
            throw JSONValidationError(
                u"Asset index id '%1' is invalid."_s.arg(out->assets));
        }
        out->mojangAssetIndex =
            std::make_shared<MojangAssetIndexInfo>(out->assets);
    }

    out->releaseTime = timeFromS3Time(in.value(u"releaseTime"_s).toString(u""_s));
    out->updateTime = timeFromS3Time(in.value(u"time"_s).toString(u""_s));

    if (in.contains(u"minimumLauncherVersion"_s))
    {
        out->minimumLauncherVersion =
            requireInteger(in.value(u"minimumLauncherVersion"_s));
        if (out->minimumLauncherVersion > CURRENT_MINIMUM_LAUNCHER_VERSION)
        {
            out->addProblem(
                ProblemSeverity::Warning,
                QObject::tr("The 'minimumLauncherVersion' value of this "
                            "version (%1) is higher than supported by %3 (%2). "
                            "It might not work properly!")
                    .arg(out->minimumLauncherVersion)
                    .arg(CURRENT_MINIMUM_LAUNCHER_VERSION)
                    .arg(BuildConfig.LAUNCHER_NAME));
        }
    }

    if (in.contains(u"compatibleJavaMajors"_s))
    {
        for (auto compatible : requireArray(in.value(u"compatibleJavaMajors"_s)))
        {
            out->compatibleJavaMajors.append(requireInteger(compatible));
        }
    }

    if (in.contains(u"downloads"_s))
    {
        auto downloadsObj = requireObject(in, "downloads");
        for (auto iter = downloadsObj.begin(); iter != downloadsObj.end();
             iter++)
        {
            auto classifier = iter.key();
            auto classifierObj = requireObject(iter.value());
            out->mojangDownloads[classifier] =
                downloadInfoFromJson(classifierObj);
        }
    }
}

VersionFilePtr MojangVersionFormat::versionFileFromJson(
    const QJsonDocument& doc, const QString& filename)
{
    VersionFilePtr out(new VersionFile());
    if (doc.isNull())
    {
        throw JSONValidationError(filename + u" is empty or null"_s);
    }
    if (!doc.isObject())
    {
        throw JSONValidationError(filename + u" is not an object"_s);
    }

    QJsonObject root = doc.object();

    readVersionProperties(root, out.get());

    out->name = u"Minecraft"_s;
    out->uid = u"net.minecraft"_s;
    out->version = out->minecraftVersion;
    // out->filename = filename;

    if (root.contains(u"libraries"_s))
    {
        for (auto libVal : requireArray(root.value(u"libraries"_s)))
        {
            auto libObj = requireObject(libVal);

            auto lib =
                MojangVersionFormat::libraryFromJson(*out, libObj, filename);
            out->libraries.append(lib);
        }
    }
    return out;
}

void MojangVersionFormat::writeVersionProperties(const VersionFile* in,
                                                 QJsonObject& out)
{
    writeString(out, u"id"_s, in->minecraftVersion);
    writeString(out, u"mainClass"_s, in->mainClass);
    writeString(out, u"minecraftArguments"_s, in->minecraftArguments);
    writeString(out, u"type"_s, in->type);
    if (!in->releaseTime.isNull())
    {
        writeString(out, u"releaseTime"_s, timeToS3Time(in->releaseTime));
    }
    if (!in->updateTime.isNull())
    {
        writeString(out, u"time"_s, timeToS3Time(in->updateTime));
    }
    if (in->minimumLauncherVersion != -1)
    {
        out.insert(u"minimumLauncherVersion"_s, in->minimumLauncherVersion);
    }
    writeString(out, u"assets"_s, in->assets);
    // Read in readVersionProperties(), so write it too
    if (!in->compatibleJavaMajors.isEmpty())
    {
        QJsonArray compatibleJavaMajors;
        for (auto major : in->compatibleJavaMajors)
        {
            compatibleJavaMajors.append(major);
        }
        out.insert(u"compatibleJavaMajors"_s, compatibleJavaMajors);
    }
    if (in->mojangAssetIndex && in->mojangAssetIndex->known)
    {
        out.insert(u"assetIndex"_s, assetIndexToJson(in->mojangAssetIndex));
    }
    if (in->mojangDownloads.size())
    {
        QJsonObject downloadsOut;
        for (auto iter = in->mojangDownloads.begin();
             iter != in->mojangDownloads.end(); iter++)
        {
            downloadsOut.insert(iter.key(), downloadInfoToJson(iter.value()));
        }
        out.insert(u"downloads"_s, downloadsOut);
    }
}

QJsonDocument MojangVersionFormat::versionFileToJson(
    const VersionFilePtr& patch)
{
    QJsonObject root;
    writeVersionProperties(patch.get(), root);
    if (!patch->libraries.isEmpty())
    {
        QJsonArray array;
        for (const auto& value : std::as_const(patch->libraries))
        {
            array.append(MojangVersionFormat::libraryToJson(value.get()));
        }
        root.insert(u"libraries"_s, array);
    }

    // write the contents to a json document.
    {
        QJsonDocument out;
        out.setObject(root);
        return out;
    }
}

LibraryPtr MojangVersionFormat::libraryFromJson(ProblemContainer& problems,
                                                const QJsonObject& libObj,
                                                const QString& filename)
{
    LibraryPtr out(new Library());
    if (!libObj.contains(u"name"_s))
    {
        throw JSONValidationError(
            filename + u"contains a library that doesn't have a 'name' field"_s);
    }
    auto rawName = libObj.value(u"name"_s).toString();
    out->m_name = rawName;
    if (!out->m_name.valid())
    {
        problems.addProblem(
            ProblemSeverity::Error,
            QObject::tr("Library %1 name is broken and cannot be processed.")
                .arg(rawName));
    }

    Bits::readString(libObj, u"url"_s, out->m_repositoryURL);
    if (libObj.contains(u"extract"_s))
    {
        out->m_hasExcludes = true;
        auto extractObj = requireObject(libObj.value(u"extract"_s));
        for (auto excludeVal : requireArray(extractObj.value(u"exclude"_s)))
        {
            out->m_extractExcludes.append(requireString(excludeVal));
        }
    }
    if (libObj.contains(u"natives"_s))
    {
        QJsonObject nativesObj = requireObject(libObj.value(u"natives"_s));
        for (auto it = nativesObj.begin(); it != nativesObj.end(); ++it)
        {
            if (!it.value().isString())
            {
                qCWarning(lcMinecraft) << filename
                           << "contains an invalid native (skipping)";
                continue;
            }
            // FIXME: Skip unknown platforms
            out->m_nativeClassifiers[it.key()] = it.value().toString();
        }
    }
    if (libObj.contains(u"rules"_s))
    {
        out->applyRules = true;
        out->m_rules = rulesFromJsonV4(libObj);
    }
    if (libObj.contains(u"downloads"_s))
    {
        out->m_mojangDownloads = libDownloadInfoFromJson(libObj);
    }
    return out;
}

QJsonObject MojangVersionFormat::libraryToJson(Library* library)
{
    QJsonObject libRoot;
    libRoot.insert(u"name"_s, library->m_name.serialize());
    writeString(libRoot, u"url"_s, library->m_repositoryURL);
    if (library->isNative())
    {
        QJsonObject nativeList;
        auto iter = library->m_nativeClassifiers.begin();
        while (iter != library->m_nativeClassifiers.end())
        {
            nativeList.insert(iter.key(), iter.value());
            iter++;
        }
        libRoot.insert(u"natives"_s, nativeList);
        if (library->m_extractExcludes.size())
        {
            QJsonArray excludes;
            QJsonObject extract;
            for (const auto& exclude :
                 std::as_const(library->m_extractExcludes))
            {
                excludes.append(exclude);
            }
            extract.insert(u"exclude"_s, excludes);
            libRoot.insert(u"extract"_s, extract);
        }
    }
    if (library->m_rules.size())
    {
        QJsonArray allRules;
        for (auto& rule : library->m_rules)
        {
            QJsonObject ruleObj = rule->toJson();
            allRules.append(ruleObj);
        }
        libRoot.insert(u"rules"_s, allRules);
    }
    if (library->m_mojangDownloads)
    {
        auto downloadsObj = libDownloadInfoToJson(library->m_mojangDownloads);
        libRoot.insert(u"downloads"_s, downloadsObj);
    }
    return libRoot;
}
