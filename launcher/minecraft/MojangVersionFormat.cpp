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

namespace
{
constexpr int g_current_minimum_launcher_version = 18;

namespace Bits
{
[[nodiscard]] Result<> readString(const QJsonObject& root,
                                  QLatin1StringView key, QString& variable)
{
    if (root.contains(key))
    {
        PTRY_ASSIGN(variable, requireString(root.value(key)));
    }
    return {};
}

[[nodiscard]] Result<> readDownloadInfo(const MojangDownloadInfo::Ptr& out,
                                        const QJsonObject& object)
{
    // optional, not used
    PTRY(readString(object, "path"_L1, out->path));
    // required!
    PTRY_ASSIGN(out->sha1, requireString(object, "sha1"));
    PTRY_ASSIGN(out->url, requireString(object, "url"));
    PTRY_ASSIGN(out->size, requireInteger(object, "size"));
    return {};
}

[[nodiscard]] Result<> readAssetIndex(const MojangAssetIndexInfo::Ptr& out,
                                      const QJsonObject& object)
{
    PTRY_ASSIGN(out->totalSize, requireInteger(object, "totalSize"));
    PTRY_ASSIGN(out->id, requireString(object, "id"));

    if (!AssetsUtils::isValidAssetsId(out->id))
    {
        return Unexpected(u"Asset index id '%1' is invalid."_s.arg(out->id));
    }
    // out->known = true;
    return {};
}
}  // namespace Bits

[[nodiscard]] Result<MojangDownloadInfo::Ptr> downloadInfoFromJson(
    const QJsonObject& object)
{
    auto out = std::make_shared<MojangDownloadInfo>();
    PTRY(Bits::readDownloadInfo(out, object));
    return out;
}

[[nodiscard]] Result<MojangAssetIndexInfo::Ptr> assetIndexFromJson(
    const QJsonObject& object)
{
    auto out = std::make_shared<MojangAssetIndexInfo>();
    PTRY(Bits::readDownloadInfo(out, object));
    PTRY(Bits::readAssetIndex(out, object));
    return out;
}

QJsonObject downloadInfoToJson(const MojangDownloadInfo::Ptr& info)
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

[[nodiscard]] Result<MojangLibraryDownloadInfo::Ptr> libDownloadInfoFromJson(
    const QJsonObject& object)
{
    auto out = std::make_shared<MojangLibraryDownloadInfo>();
    PTRY_VAR(const QJsonObject downloads_object,
             requireObject(object.value("downloads"_L1)));
    if (downloads_object.contains("artifact"_L1))
    {
        PTRY_VAR(const auto artifact_obj,
                 requireObject(downloads_object, "artifact"));
        PTRY_ASSIGN(out->artifact, downloadInfoFromJson(artifact_obj));
    }
    if (downloads_object.contains("classifiers"_L1))
    {
        PTRY_VAR(const QJsonObject classifiers_object,
                 requireObject(downloads_object, "classifiers"));
        for (auto it = classifiers_object.begin();
             it != classifiers_object.end(); ++it)
        {
            const QString classifier = it.key();
            PTRY_VAR(const auto classifier_obj, requireObject(it.value()));
            PTRY_ASSIGN(out->classifiers[classifier],
                        downloadInfoFromJson(classifier_obj));
        }
    }
    return out;
}

QJsonObject libDownloadInfoToJson(const MojangLibraryDownloadInfo::Ptr& info)
{
    QJsonObject out;
    if (info->artifact)
    {
        out.insert(u"artifact"_s, downloadInfoToJson(info->artifact));
    }
    if (!info->classifiers.isEmpty())
    {
        QJsonObject classifiers_out;
        for (auto it = info->classifiers.cbegin();
             it != info->classifiers.cend(); ++it)
        {
            classifiers_out.insert(it.key(), downloadInfoToJson(it.value()));
        }
        out.insert(u"classifiers"_s, classifiers_out);
    }
    return out;
}

QJsonObject assetIndexToJson(const MojangAssetIndexInfo::Ptr& info)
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
}  // namespace

Result<> MojangVersionFormat::readVersionProperties(const QJsonObject& in,
                                                    VersionFile* out) noexcept
{
    PTRY(Bits::readString(in, "id"_L1, out->minecraftVersion));
    PTRY(Bits::readString(in, "mainClass"_L1, out->mainClass));
    PTRY(Bits::readString(in, "minecraftArguments"_L1,
                          out->minecraftArguments));
    if (out->minecraftArguments.isEmpty())
    {
        QString process_arguments;
        PTRY(Bits::readString(in, "processArguments"_L1, process_arguments));
        const QString lower_arguments = process_arguments.toLower();
        if (lower_arguments == "legacy"_L1)
        {
            out->minecraftArguments = u" ${auth_player_name} ${auth_session}"_s;
        }
        else if (lower_arguments == "username_session"_L1)
        {
            out->minecraftArguments =
                u"--username ${auth_player_name} --session ${auth_session}"_s;
        }
        else if (lower_arguments == "username_session_version"_L1)
        {
            out->minecraftArguments =
                u"--username ${auth_player_name} --session ${auth_session} "
                "--version ${profile_name}"_s;
        }
        else if (!lower_arguments.isEmpty())
        {
            out->addProblem(
                ProblemSeverity::Error,
                QObject::tr("processArguments is set to unknown value '%1'")
                    .arg(process_arguments));
        }
    }
    PTRY(Bits::readString(in, "type"_L1, out->type));
    PTRY(Bits::readString(in, "assets"_L1, out->assets));
    if (in.contains("assetIndex"_L1))
    {
        PTRY_VAR(const auto asset_index_obj, requireObject(in, "assetIndex"));
        PTRY_ASSIGN(out->mojangAssetIndex, assetIndexFromJson(asset_index_obj));
    }
    else if (!out->assets.isNull())
    {
        if (!AssetsUtils::isValidAssetsId(out->assets))
        {
            return Unexpected(
                u"Asset index id '%1' is invalid."_s.arg(out->assets));
        }
        out->mojangAssetIndex =
            std::make_shared<MojangAssetIndexInfo>(out->assets);
    }

    out->releaseTime = timeFromS3Time(in.value("releaseTime"_L1).toString());
    out->updateTime = timeFromS3Time(in.value("time"_L1).toString());

    if (in.contains("minimumLauncherVersion"_L1))
    {
        PTRY_ASSIGN(out->minimumLauncherVersion,
                    requireInteger(in.value("minimumLauncherVersion"_L1)));
        if (out->minimumLauncherVersion > g_current_minimum_launcher_version)
        {
            out->addProblem(
                ProblemSeverity::Warning,
                QObject::tr("The 'minimumLauncherVersion' value of this "
                            "version (%1) is higher than supported by %3 (%2). "
                            "It might not work properly!")
                    .arg(out->minimumLauncherVersion)
                    .arg(g_current_minimum_launcher_version)
                    .arg(QString::fromUtf8(BuildConfig.LAUNCHER_NAME)));
        }
    }

    if (in.contains("compatibleJavaMajors"_L1))
    {
        PTRY_VAR(const QJsonArray majors,
                 requireArray(in.value("compatibleJavaMajors"_L1)));
        for (const auto compatible : majors)
        {
            PTRY_VAR(const auto major, requireInteger(compatible));
            out->compatibleJavaMajors.append(major);
        }
    }

    if (in.contains("downloads"_L1))
    {
        PTRY_VAR(const QJsonObject downloads_object,
                 requireObject(in, "downloads"));
        for (auto it = downloads_object.begin(); it != downloads_object.end();
             ++it)
        {
            const QString classifier = it.key();
            PTRY_VAR(const auto classifier_obj, requireObject(it.value()));
            PTRY_ASSIGN(out->mojangDownloads[classifier],
                        downloadInfoFromJson(classifier_obj));
        }
    }
    return {};
}

Result<VersionFilePtr> MojangVersionFormat::versionFileFromJson(
    const QJsonDocument& doc, const QString& filename) noexcept
{
    VersionFilePtr out(new VersionFile());
    if (doc.isNull())
    {
        return Unexpected(filename + u" is empty or null"_s);
    }
    if (!doc.isObject())
    {
        return Unexpected(filename + u" is not an object"_s);
    }

    const QJsonObject root = doc.object();

    PTRY(readVersionProperties(root, out.get()));

    out->name = u"Minecraft"_s;
    out->uid = u"net.minecraft"_s;
    out->version = out->minecraftVersion;
    // out->filename = filename;

    if (root.contains("libraries"_L1))
    {
        PTRY_VAR(const QJsonArray libraries,
                 requireArray(root.value("libraries"_L1)));
        for (const auto library_value : libraries)
        {
            PTRY_VAR(const auto library_obj, requireObject(library_value));
            PTRY_VAR(auto library,
                     MojangVersionFormat::libraryFromJson(*out, library_obj,
                                                          filename));
            out->libraries.append(std::move(library));
        }
    }
    return out;
}

void MojangVersionFormat::writeVersionProperties(const VersionFile* in,
                                                 QJsonObject& out) noexcept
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
        QJsonArray compatible_java_majors;
        for (const int major : in->compatibleJavaMajors)
        {
            compatible_java_majors.append(major);
        }
        out.insert(u"compatibleJavaMajors"_s, compatible_java_majors);
    }
    if (in->mojangAssetIndex && in->mojangAssetIndex->known)
    {
        out.insert(u"assetIndex"_s, assetIndexToJson(in->mojangAssetIndex));
    }
    if (!in->mojangDownloads.isEmpty())
    {
        QJsonObject downloads_out;
        for (auto it = in->mojangDownloads.cbegin();
             it != in->mojangDownloads.cend(); ++it)
        {
            downloads_out.insert(it.key(), downloadInfoToJson(it.value()));
        }
        out.insert(u"downloads"_s, downloads_out);
    }
}

QJsonDocument MojangVersionFormat::versionFileToJson(
    const VersionFilePtr& patch) noexcept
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
    QJsonDocument out;
    out.setObject(root);
    return out;
}

Result<LibraryPtr> MojangVersionFormat::libraryFromJson(
    ProblemContainer& problems, const QJsonObject& object,
    const QString& filename) noexcept
{
    LibraryPtr out(new Library());
    if (!object.contains("name"_L1))
    {
        return Unexpected(
            filename +
            u" contains a library that doesn't have a 'name' field"_s);
    }
    const QString raw_name = object.value("name"_L1).toString();
    out->m_name = raw_name;
    if (!out->m_name.valid())
    {
        problems.addProblem(
            ProblemSeverity::Error,
            QObject::tr("Library %1 name is broken and cannot be processed.")
                .arg(raw_name));
    }

    PTRY(Bits::readString(object, "url"_L1, out->m_repositoryURL));
    if (object.contains("extract"_L1))
    {
        out->m_hasExcludes = true;
        PTRY_VAR(const QJsonObject extract_object,
                 requireObject(object.value("extract"_L1)));
        PTRY_VAR(const QJsonArray exclude_array,
                 requireArray(extract_object.value("exclude"_L1)));
        for (const auto exclude_value : exclude_array)
        {
            PTRY_VAR(auto exclude, requireString(exclude_value));
            out->m_extractExcludes.append(std::move(exclude));
        }
    }
    if (object.contains("natives"_L1))
    {
        PTRY_VAR(const QJsonObject natives_object,
                 requireObject(object.value("natives"_L1)));
        for (auto it = natives_object.begin(); it != natives_object.end(); ++it)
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
    if (object.contains("rules"_L1))
    {
        out->applyRules = true;
        out->m_rules = rulesFromJsonV4(object);
    }
    if (object.contains("downloads"_L1))
    {
        PTRY_ASSIGN(out->m_mojangDownloads, libDownloadInfoFromJson(object));
    }
    return out;
}

QJsonObject MojangVersionFormat::libraryToJson(Library* library) noexcept
{
    QJsonObject library_root;
    library_root.insert(u"name"_s, library->m_name.serialize());
    writeString(library_root, u"url"_s, library->m_repositoryURL);
    if (library->isNative())
    {
        QJsonObject native_list;
        for (auto it = library->m_nativeClassifiers.cbegin();
             it != library->m_nativeClassifiers.cend(); ++it)
        {
            native_list.insert(it.key(), it.value());
        }
        library_root.insert(u"natives"_s, native_list);
        if (!library->m_extractExcludes.isEmpty())
        {
            QJsonArray excludes;
            QJsonObject extract;
            for (const auto& exclude :
                 std::as_const(library->m_extractExcludes))
            {
                excludes.append(exclude);
            }
            extract.insert(u"exclude"_s, excludes);
            library_root.insert(u"extract"_s, extract);
        }
    }
    if (!library->m_rules.isEmpty())
    {
        QJsonArray all_rules;
        for (const auto& rule : std::as_const(library->m_rules))
        {
            const QJsonObject rule_object = rule.toJson();
            all_rules.append(rule_object);
        }
        library_root.insert(u"rules"_s, all_rules);
    }
    if (library->m_mojangDownloads)
    {
        const QJsonObject downloads_object =
            libDownloadInfoToJson(library->m_mojangDownloads);
        library_root.insert(u"downloads"_s, downloads_object);
    }
    return library_root;
}
