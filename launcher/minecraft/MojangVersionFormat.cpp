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
[[nodiscard]] Result<> readString(const QJsonObject& root, const QString& key,
                                  QString& variable)
{
    if (root.contains(key))
    {
        auto res = requireString(root.value(key));
        if (!res)
        {
            return std::unexpected(std::move(res).error());
        }
        variable = *std::move(res);
    }
    return {};
}

[[nodiscard]] Result<> readDownloadInfo(const MojangDownloadInfo::Ptr& out,
                                        const QJsonObject& object)
{
    // optional, not used
    if (auto res = readString(object, u"path"_s, out->path); !res)
    {
        return std::unexpected(std::move(res).error());
    }
    // required!
    auto sha1 = requireString(object, "sha1");
    if (!sha1)
    {
        return std::unexpected(std::move(sha1).error());
    }
    out->sha1 = *std::move(sha1);

    auto url = requireString(object, "url");
    if (!url)
    {
        return std::unexpected(std::move(url).error());
    }
    out->url = *std::move(url);

    auto size = requireInteger(object, "size");
    if (!size)
    {
        return std::unexpected(std::move(size).error());
    }
    out->size = *size;
    return {};
}

[[nodiscard]] Result<> readAssetIndex(const MojangAssetIndexInfo::Ptr& out,
                                      const QJsonObject& object)
{
    auto total_size = requireInteger(object, "totalSize");
    if (!total_size)
    {
        return std::unexpected(std::move(total_size).error());
    }
    out->totalSize = *total_size;

    auto id = requireString(object, "id");
    if (!id)
    {
        return std::unexpected(std::move(id).error());
    }
    out->id = *std::move(id);

    if (!AssetsUtils::isValidAssetsId(out->id))
    {
        return std::unexpected(
            u"Asset index id '%1' is invalid."_s.arg(out->id));
    }
    // out->known = true;
    return {};
}
}  // namespace Bits

[[nodiscard]] Result<MojangDownloadInfo::Ptr> downloadInfoFromJson(
    const QJsonObject& object)
{
    auto out = std::make_shared<MojangDownloadInfo>();
    if (auto res = Bits::readDownloadInfo(out, object); !res)
    {
        return std::unexpected(std::move(res).error());
    }
    return out;
}

[[nodiscard]] Result<MojangAssetIndexInfo::Ptr> assetIndexFromJson(
    const QJsonObject& object)
{
    auto out = std::make_shared<MojangAssetIndexInfo>();
    if (auto res = Bits::readDownloadInfo(out, object); !res)
    {
        return std::unexpected(std::move(res).error());
    }
    if (auto res = Bits::readAssetIndex(out, object); !res)
    {
        return std::unexpected(std::move(res).error());
    }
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
    auto downloads_res = requireObject(object.value(u"downloads"_s));
    if (!downloads_res)
    {
        return std::unexpected(std::move(downloads_res).error());
    }
    const QJsonObject downloads_object = *std::move(downloads_res);
    if (downloads_object.contains(u"artifact"_s))
    {
        auto artifact_obj = requireObject(downloads_object, "artifact");
        if (!artifact_obj)
        {
            return std::unexpected(std::move(artifact_obj).error());
        }
        auto artifact = downloadInfoFromJson(*artifact_obj);
        if (!artifact)
        {
            return std::unexpected(std::move(artifact).error());
        }
        out->artifact = *std::move(artifact);
    }
    if (downloads_object.contains(u"classifiers"_s))
    {
        auto classifiers_res = requireObject(downloads_object, "classifiers");
        if (!classifiers_res)
        {
            return std::unexpected(std::move(classifiers_res).error());
        }
        const QJsonObject classifiers_object = *std::move(classifiers_res);
        for (auto it = classifiers_object.begin();
             it != classifiers_object.end(); ++it)
        {
            const QString classifier = it.key();
            auto classifier_obj = requireObject(it.value());
            if (!classifier_obj)
            {
                return std::unexpected(std::move(classifier_obj).error());
            }
            auto info = downloadInfoFromJson(*classifier_obj);
            if (!info)
            {
                return std::unexpected(std::move(info).error());
            }
            out->classifiers[classifier] = *std::move(info);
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
    if (auto res = Bits::readString(in, u"id"_s, out->minecraftVersion); !res)
    {
        return std::unexpected(std::move(res).error());
    }
    if (auto res = Bits::readString(in, u"mainClass"_s, out->mainClass); !res)
    {
        return std::unexpected(std::move(res).error());
    }
    if (auto res =
            Bits::readString(in, u"minecraftArguments"_s, out->minecraftArguments);
        !res)
    {
        return std::unexpected(std::move(res).error());
    }
    if (out->minecraftArguments.isEmpty())
    {
        QString process_arguments;
        if (auto res = Bits::readString(in, u"processArguments"_s,
                                        process_arguments);
            !res)
        {
            return std::unexpected(std::move(res).error());
        }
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
    if (auto res = Bits::readString(in, u"type"_s, out->type); !res)
    {
        return std::unexpected(std::move(res).error());
    }

    if (auto res = Bits::readString(in, u"assets"_s, out->assets); !res)
    {
        return std::unexpected(std::move(res).error());
    }
    if (in.contains(u"assetIndex"_s))
    {
        auto asset_index_obj = requireObject(in, "assetIndex");
        if (!asset_index_obj)
        {
            return std::unexpected(std::move(asset_index_obj).error());
        }
        auto asset_index = assetIndexFromJson(*asset_index_obj);
        if (!asset_index)
        {
            return std::unexpected(std::move(asset_index).error());
        }
        out->mojangAssetIndex = *std::move(asset_index);
    }
    else if (!out->assets.isNull())
    {
        if (!AssetsUtils::isValidAssetsId(out->assets))
        {
            return std::unexpected(
                u"Asset index id '%1' is invalid."_s.arg(out->assets));
        }
        out->mojangAssetIndex =
            std::make_shared<MojangAssetIndexInfo>(out->assets);
    }

    out->releaseTime = timeFromS3Time(in.value(u"releaseTime"_s).toString(u""_s));
    out->updateTime = timeFromS3Time(in.value(u"time"_s).toString(u""_s));

    if (in.contains(u"minimumLauncherVersion"_s))
    {
        auto min_version =
            requireInteger(in.value(u"minimumLauncherVersion"_s));
        if (!min_version)
        {
            return std::unexpected(std::move(min_version).error());
        }
        out->minimumLauncherVersion = *min_version;
        if (out->minimumLauncherVersion > g_current_minimum_launcher_version)
        {
            out->addProblem(
                ProblemSeverity::Warning,
                QObject::tr("The 'minimumLauncherVersion' value of this "
                            "version (%1) is higher than supported by %3 (%2). "
                            "It might not work properly!")
                    .arg(out->minimumLauncherVersion)
                    .arg(g_current_minimum_launcher_version)
                    .arg(BuildConfig.LAUNCHER_NAME));
        }
    }

    if (in.contains(u"compatibleJavaMajors"_s))
    {
        auto majors_res = requireArray(in.value(u"compatibleJavaMajors"_s));
        if (!majors_res)
        {
            return std::unexpected(std::move(majors_res).error());
        }
        const QJsonArray majors = *std::move(majors_res);
        for (const auto compatible : majors)
        {
            auto major = requireInteger(compatible);
            if (!major)
            {
                return std::unexpected(std::move(major).error());
            }
            out->compatibleJavaMajors.append(*major);
        }
    }

    if (in.contains(u"downloads"_s))
    {
        auto downloads_res = requireObject(in, "downloads");
        if (!downloads_res)
        {
            return std::unexpected(std::move(downloads_res).error());
        }
        const QJsonObject downloads_object = *std::move(downloads_res);
        for (auto it = downloads_object.begin(); it != downloads_object.end();
             ++it)
        {
            const QString classifier = it.key();
            auto classifier_obj = requireObject(it.value());
            if (!classifier_obj)
            {
                return std::unexpected(std::move(classifier_obj).error());
            }
            auto download_info = downloadInfoFromJson(*classifier_obj);
            if (!download_info)
            {
                return std::unexpected(std::move(download_info).error());
            }
            out->mojangDownloads[classifier] = *std::move(download_info);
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
        return std::unexpected<QString>(filename + u" is empty or null"_s);
    }
    if (!doc.isObject())
    {
        return std::unexpected<QString>(filename + u" is not an object"_s);
    }

    const QJsonObject root = doc.object();

    if (auto res = readVersionProperties(root, out.get()); !res)
    {
        return std::unexpected(std::move(res).error());
    }

    out->name = u"Minecraft"_s;
    out->uid = u"net.minecraft"_s;
    out->version = out->minecraftVersion;
    // out->filename = filename;

    if (root.contains(u"libraries"_s))
    {
        auto libraries_res = requireArray(root.value(u"libraries"_s));
        if (!libraries_res)
        {
            return std::unexpected(std::move(libraries_res).error());
        }
        const QJsonArray libraries = *std::move(libraries_res);
        for (const auto library_value : libraries)
        {
            auto library_obj = requireObject(library_value);
            if (!library_obj)
            {
                return std::unexpected(std::move(library_obj).error());
            }

            auto library = MojangVersionFormat::libraryFromJson(
                *out, *library_obj, filename);
            if (!library)
            {
                return std::unexpected(std::move(library).error());
            }
            out->libraries.append(*std::move(library));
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
    if (!object.contains(u"name"_s))
    {
        return std::unexpected<QString>(
            filename + u"contains a library that doesn't have a 'name' field"_s);
    }
    const QString raw_name = object.value(u"name"_s).toString();
    out->m_name = raw_name;
    if (!out->m_name.valid())
    {
        problems.addProblem(
            ProblemSeverity::Error,
            QObject::tr("Library %1 name is broken and cannot be processed.")
                .arg(raw_name));
    }

    if (auto res = Bits::readString(object, u"url"_s, out->m_repositoryURL);
        !res)
    {
        return std::unexpected(std::move(res).error());
    }
    if (object.contains(u"extract"_s))
    {
        out->m_hasExcludes = true;
        auto extract_res = requireObject(object.value(u"extract"_s));
        if (!extract_res)
        {
            return std::unexpected(std::move(extract_res).error());
        }
        const QJsonObject extract_object = *std::move(extract_res);
        auto exclude_res = requireArray(extract_object.value(u"exclude"_s));
        if (!exclude_res)
        {
            return std::unexpected(std::move(exclude_res).error());
        }
        const QJsonArray exclude_array = *std::move(exclude_res);
        for (const auto exclude_value : exclude_array)
        {
            auto exclude = requireString(exclude_value);
            if (!exclude)
            {
                return std::unexpected(std::move(exclude).error());
            }
            out->m_extractExcludes.append(*std::move(exclude));
        }
    }
    if (object.contains(u"natives"_s))
    {
        auto natives_res = requireObject(object.value(u"natives"_s));
        if (!natives_res)
        {
            return std::unexpected(std::move(natives_res).error());
        }
        const QJsonObject natives_object = *std::move(natives_res);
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
    if (object.contains(u"rules"_s))
    {
        out->applyRules = true;
        out->m_rules = rulesFromJsonV4(object);
    }
    if (object.contains(u"downloads"_s))
    {
        auto downloads = libDownloadInfoFromJson(object);
        if (!downloads)
        {
            return std::unexpected(std::move(downloads).error());
        }
        out->m_mojangDownloads = *std::move(downloads);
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
            const QJsonObject rule_object = rule->toJson();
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
