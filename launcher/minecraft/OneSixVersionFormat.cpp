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

#include "OneSixVersionFormat.h"
#include "Logging.h"
#include <QDebug>
#include <QJsonArray>
#include <QList>
#include <QObject>
#include <QUuid>
#include <memory>
#include <utility>
#include <Json.h>
#include "minecraft/Agent.h"
#include "minecraft/GradleSpecifier.h"
#include "minecraft/MojangDownloadInfo.h"
#include <minecraft/MojangVersionFormat.h>
#include "meta/JsonFormat.h"
#include "FileSystem.h"

using namespace Qt::StringLiterals;

using namespace Json;

namespace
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

[[nodiscard]] Result<> readLibs(const QJsonObject& root,
                                ProblemContainer& problems,
                                const QString& filename,
                                QLatin1StringView which,
                                QList<LibraryPtr>& list)
{
    auto libs_res = requireArray(root.value(which));
    if (!libs_res)
    {
        return std::unexpected(std::move(libs_res).error());
    }
    const QJsonArray libs = *std::move(libs_res);
    for (const auto library_value : libs)
    {
        auto library_obj = requireObject(library_value);
        if (!library_obj)
        {
            return std::unexpected(std::move(library_obj).error());
        }
        // parse the library
        auto library = OneSixVersionFormat::libraryFromJson(
            problems, *library_obj, filename);
        if (!library)
        {
            return std::unexpected(std::move(library).error());
        }
        list.append(*std::move(library));
    }
    return {};
}
}  // namespace

Result<LibraryPtr> OneSixVersionFormat::libraryFromJson(
    ProblemContainer& problems, const QJsonObject& object,
    const QString& filename)
{
    auto out_res =
        MojangVersionFormat::libraryFromJson(problems, object, filename);
    if (!out_res)
    {
        return std::unexpected(std::move(out_res).error());
    }
    LibraryPtr out = *std::move(out_res);
    if (auto res = readString(object, u"MMC-hint"_s, out->m_hint); !res)
    {
        return std::unexpected(std::move(res).error());
    }
    if (auto res = readString(object, u"MMC-absulute_url"_s, out->m_absoluteURL);
        !res)
    {
        return std::unexpected(std::move(res).error());
    }
    if (auto res = readString(object, u"MMC-absoluteUrl"_s, out->m_absoluteURL);
        !res)
    {
        return std::unexpected(std::move(res).error());
    }
    if (auto res = readString(object, u"MMC-filename"_s, out->m_filename); !res)
    {
        return std::unexpected(std::move(res).error());
    }
    if (auto res = readString(object, u"MMC-displayname"_s, out->m_displayname);
        !res)
    {
        return std::unexpected(std::move(res).error());
    }

    // Library storage paths are built from the name, classifiers and filename,
    // all of which come from JSON. Make sure none of them can make the path
    // climb out of the libraries folder.
    bool safe = FS::isSafeRelativePath(out->m_name.toPath(out->m_filename));
    for (const auto& classifier : std::as_const(out->m_nativeClassifiers))
    {
        GradleSpecifier native_spec = out->m_name;
        native_spec.setClassifier(classifier);
        safe =
            safe && FS::isSafeRelativePath(native_spec.toPath(out->m_filename));
    }
    if (!safe)
    {
        // Problems don't stop the library from being used, so reject the whole
        // file
        return std::unexpected<QString>(
            filename + u" contains a library with an invalid storage path: "_s +
            out->m_name.serialize());
    }
    return out;
}

QJsonObject OneSixVersionFormat::libraryToJson(Library* library)
{
    QJsonObject library_root = MojangVersionFormat::libraryToJson(library);
    writeString(library_root, u"MMC-absoluteUrl"_s, library->m_absoluteURL);
    writeString(library_root, u"MMC-hint"_s, library->m_hint);
    writeString(library_root, u"MMC-filename"_s, library->m_filename);
    writeString(library_root, u"MMC-displayname"_s, library->m_displayname);
    return library_root;
}

Result<VersionFilePtr> OneSixVersionFormat::versionFileFromJson(
    const QJsonDocument& doc, const QString& filename, bool ordered)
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

    const Meta::MetadataVersion format_version =
        Meta::parseFormatVersion(root, false);
    switch (format_version)
    {
        case Meta::MetadataVersion::InitialRelease:
            break;
        case Meta::MetadataVersion::Invalid:
            return std::unexpected<QString>(
                filename +
                u" does not contain a recognizable "
                "version of the metadata format."_s);
    }

    if (ordered)
    {
        if (root.contains(u"order"_s))
        {
            auto order = requireInteger(root.value(u"order"_s));
            if (!order)
            {
                return std::unexpected(std::move(order).error());
            }
            out->order = *order;
        }
        else
        {
            // FIXME: evaluate if we don't want to return an error here instead
            qCCritical(lcMinecraft) << filename << "doesn't contain an order field";
        }
    }

    out->name = root.value(u"name"_s).toString();

    if (root.contains(u"uid"_s))
    {
        out->uid = root.value(u"uid"_s).toString();
    }
    else
    {
        out->uid = root.value(u"fileId"_s).toString();
    }

    out->version = root.value(u"version"_s).toString();

    if (auto res = MojangVersionFormat::readVersionProperties(root, out.get());
        !res)
    {
        return std::unexpected(std::move(res).error());
    }

    // added for legacy Minecraft window embedding, TODO: remove
    if (auto res = readString(root, u"appletClass"_s, out->appletClass); !res)
    {
        return std::unexpected(std::move(res).error());
    }

    if (root.contains(u"+tweakers"_s))
    {
        auto tweakers_res = requireArray(root.value(u"+tweakers"_s));
        if (!tweakers_res)
        {
            return std::unexpected(std::move(tweakers_res).error());
        }
        const QJsonArray tweakers = *std::move(tweakers_res);
        for (const auto tweaker_value : tweakers)
        {
            auto tweaker = requireString(tweaker_value);
            if (!tweaker)
            {
                return std::unexpected(std::move(tweaker).error());
            }
            out->addTweakers.append(*std::move(tweaker));
        }
    }

    if (root.contains(u"+traits"_s))
    {
        auto traits_res = requireArray(root.value(u"+traits"_s));
        if (!traits_res)
        {
            return std::unexpected(std::move(traits_res).error());
        }
        const QJsonArray traits = *std::move(traits_res);
        for (const auto trait_value : traits)
        {
            auto trait = requireString(trait_value);
            if (!trait)
            {
                return std::unexpected(std::move(trait).error());
            }
            out->traits.insert(*std::move(trait));
        }
    }

    if (root.contains(u"+jvmArgs"_s))
    {
        auto args_res = requireArray(root.value(u"+jvmArgs"_s));
        if (!args_res)
        {
            return std::unexpected(std::move(args_res).error());
        }
        const QJsonArray args = *std::move(args_res);
        for (const auto arg : args)
        {
            auto arg_str = requireString(arg);
            if (!arg_str)
            {
                return std::unexpected(std::move(arg_str).error());
            }
            out->addnJvmArguments.append(*std::move(arg_str));
        }
    }

    if (root.contains(u"runtimes"_s))
    {
        auto runtimes = requireArray(root.value(u"runtimes"_s));
        if (!runtimes)
        {
            return std::unexpected(std::move(runtimes).error());
        }
        out->runtimes = *std::move(runtimes);
    }

    if (root.contains(u"modpack"_s))
    {
        auto modpack = requireObject(root.value(u"modpack"_s));
        if (!modpack)
        {
            return std::unexpected(std::move(modpack).error());
        }
        out->modpack = *std::move(modpack);
    }

    if (root.contains(u"jarMods"_s))
    {
        auto jar_mods_res = requireArray(root.value(u"jarMods"_s));
        if (!jar_mods_res)
        {
            return std::unexpected(std::move(jar_mods_res).error());
        }
        const QJsonArray jar_mods = *std::move(jar_mods_res);
        for (const auto jar_mod_value : jar_mods)
        {
            auto jar_mod_obj = requireObject(jar_mod_value);
            if (!jar_mod_obj)
            {
                return std::unexpected(std::move(jar_mod_obj).error());
            }
            // parse the jarmod
            auto jar_mod = OneSixVersionFormat::jarModFromJson(
                *out, *jar_mod_obj, filename);
            if (!jar_mod)
            {
                return std::unexpected(std::move(jar_mod).error());
            }
            // and add to jar mods
            out->jarMods.append(*std::move(jar_mod));
        }
    }
    else if (root.contains(
                 u"+jarMods"_s))  // DEPRECATED: old style '+jarMods' are only here
                               // for backwards compatibility
    {
        auto jar_mods_res = requireArray(root.value(u"+jarMods"_s));
        if (!jar_mods_res)
        {
            return std::unexpected(std::move(jar_mods_res).error());
        }
        const QJsonArray jar_mods = *std::move(jar_mods_res);
        for (const auto jar_mod_value : jar_mods)
        {
            auto jar_mod_obj = requireObject(jar_mod_value);
            if (!jar_mod_obj)
            {
                return std::unexpected(std::move(jar_mod_obj).error());
            }
            // parse the jarmod
            auto jar_mod = OneSixVersionFormat::plusJarModFromJson(
                *out, *jar_mod_obj, filename, out->name);
            if (!jar_mod)
            {
                return std::unexpected(std::move(jar_mod).error());
            }
            // and add to jar mods
            out->jarMods.append(*std::move(jar_mod));
        }
    }

    if (root.contains(u"mods"_s))
    {
        auto mods_res = requireArray(root.value(u"mods"_s));
        if (!mods_res)
        {
            return std::unexpected(std::move(mods_res).error());
        }
        const QJsonArray mods = *std::move(mods_res);
        for (const auto mod_value : mods)
        {
            auto mod_obj = requireObject(mod_value);
            if (!mod_obj)
            {
                return std::unexpected(std::move(mod_obj).error());
            }
            // parse the mod
            auto mod =
                OneSixVersionFormat::modFromJson(*out, *mod_obj, filename);
            if (!mod)
            {
                return std::unexpected(std::move(mod).error());
            }
            // and add to mods
            out->mods.append(*std::move(mod));
        }
    }

    const bool has_plus_libraries = root.contains(u"+libraries"_s);
    const bool has_libraries = root.contains(u"libraries"_s);
    if (has_plus_libraries && has_libraries)
    {
        out->addProblem(
            ProblemSeverity::Warning,
            QObject::tr("Version file has both '+libraries' and 'libraries'. "
                        "This is no longer supported."));
        if (auto res = readLibs(root, *out, filename, "libraries"_L1,
                                out->libraries);
            !res)
        {
            return std::unexpected(std::move(res).error());
        }
        if (auto res = readLibs(root, *out, filename, "+libraries"_L1,
                                out->libraries);
            !res)
        {
            return std::unexpected(std::move(res).error());
        }
    }
    else if (has_libraries)
    {
        if (auto res = readLibs(root, *out, filename, "libraries"_L1,
                                out->libraries);
            !res)
        {
            return std::unexpected(std::move(res).error());
        }
    }
    else if (has_plus_libraries)
    {
        if (auto res = readLibs(root, *out, filename, "+libraries"_L1,
                                out->libraries);
            !res)
        {
            return std::unexpected(std::move(res).error());
        }
    }

    if (root.contains("mavenFiles"_L1))
    {
        if (auto res = readLibs(root, *out, filename, "mavenFiles"_L1,
                                out->mavenFiles);
            !res)
        {
            return std::unexpected(std::move(res).error());
        }
    }

    if (root.contains(u"+agents"_s))
    {
        auto agents_res = requireArray(root.value(u"+agents"_s));
        if (!agents_res)
        {
            return std::unexpected(std::move(agents_res).error());
        }
        const QJsonArray agents = *std::move(agents_res);
        for (const auto agent_value : agents)
        {
            auto agent_obj = requireObject(agent_value);
            if (!agent_obj)
            {
                return std::unexpected(std::move(agent_obj).error());
            }
            auto library = libraryFromJson(*out, *agent_obj, filename);
            if (!library)
            {
                return std::unexpected(std::move(library).error());
            }
            QString arg = u""_s;
            if (auto res = readString(*agent_obj, u"argument"_s, arg); !res)
            {
                return std::unexpected(std::move(res).error());
            }
            AgentPtr agent(new Agent(*std::move(library), arg));
            out->agents.append(agent);
        }
    }

    // if we have mainJar, just use it
    if (root.contains(u"mainJar"_s))
    {
        auto library_obj = requireObject(root, "mainJar");
        if (!library_obj)
        {
            return std::unexpected(std::move(library_obj).error());
        }
        auto main_jar = libraryFromJson(*out, *library_obj, filename);
        if (!main_jar)
        {
            return std::unexpected(std::move(main_jar).error());
        }
        out->mainJar = *std::move(main_jar);
    }
    // else reconstruct it from downloads and id ... if that's available
    else if (!out->minecraftVersion.isEmpty())
    {
        auto library = std::make_shared<Library>();
        library->setRawName(
            GradleSpecifier(u"com.mojang:minecraft:%1:client"_s
                                .arg(out->minecraftVersion)));
        // we have a reliable client download, use it.
        if (out->mojangDownloads.contains(u"client"_s))
        {
            auto download_info = std::make_shared<MojangLibraryDownloadInfo>();
            download_info->artifact = out->mojangDownloads[u"client"_s];
            library->setMojangDownloadInfo(download_info);
        }
        // we got nothing...
        else
        {
            out->addProblem(
                ProblemSeverity::Error,
                QObject::tr(
                    "URL for the main jar could not be determined - Mojang "
                    "removed the server that we used as fallback."));
        }
        out->mainJar = library;
    }

    if (root.contains(u"requires"_s))
    {
        if (auto res = Meta::parseRequires(root, &out->required); !res)
        {
            return std::unexpected(std::move(res).error());
        }
    }
    const QString depends_on_minecraft_version =
        root.value(u"mcVersion"_s).toString();
    if (!depends_on_minecraft_version.isEmpty())
    {
        Meta::Require minecraft_require;
        minecraft_require.uid = u"net.minecraft"_s;
        minecraft_require.equalsVersion = depends_on_minecraft_version;
        if (out->required.count(minecraft_require) == 0)
        {
            out->required.insert(minecraft_require);
        }
    }
    if (root.contains("conflicts"_L1))
    {
        if (auto res = Meta::parseRequires(root, &out->conflicts,
                                           u"conflicts"_s);
            !res)
        {
            return std::unexpected(std::move(res).error());
        }
    }
    if (root.contains(u"volatile"_s))
    {
        auto is_volatile = requireBoolean(root, "volatile");
        if (!is_volatile)
        {
            return std::unexpected(std::move(is_volatile).error());
        }
        out->m_volatile = *is_volatile;
    }

    /* removed features that shouldn't be used */
    if (root.contains(u"tweakers"_s))
    {
        out->addProblem(
            ProblemSeverity::Error,
            QObject::tr(
                "Version file contains unsupported element 'tweakers'"));
    }
    if (root.contains(u"-libraries"_s))
    {
        out->addProblem(
            ProblemSeverity::Error,
            QObject::tr(
                "Version file contains unsupported element '-libraries'"));
    }
    if (root.contains(u"-tweakers"_s))
    {
        out->addProblem(
            ProblemSeverity::Error,
            QObject::tr(
                "Version file contains unsupported element '-tweakers'"));
    }
    if (root.contains(u"-minecraftArguments"_s))
    {
        out->addProblem(ProblemSeverity::Error,
                        QObject::tr("Version file contains unsupported element "
                                    "'-minecraftArguments'"));
    }
    if (root.contains(u"+minecraftArguments"_s))
    {
        out->addProblem(ProblemSeverity::Error,
                        QObject::tr("Version file contains unsupported element "
                                    "'+minecraftArguments'"));
    }
    return out;
}

QJsonDocument OneSixVersionFormat::versionFileToJson(
    const VersionFilePtr& patch)
{
    QJsonObject root;
    writeString(root, u"name"_s, patch->name);

    writeString(root, u"uid"_s, patch->uid);

    writeString(root, u"version"_s, patch->version);

    Meta::serializeFormatVersion(root, Meta::MetadataVersion::InitialRelease);

    MojangVersionFormat::writeVersionProperties(patch.get(), root);

    if (patch->mainJar)
    {
        root.insert(u"mainJar"_s, libraryToJson(patch->mainJar.get()));
    }
    writeString(root, u"appletClass"_s, patch->appletClass);
    writeStringList(root, u"+tweakers"_s, patch->addTweakers);
    writeStringList(root, u"+traits"_s, patch->traits.values());
    // Written like they are read in versionFileFromJson(), customizing a
    // component would drop them otherwise
    writeStringList(root, u"+jvmArgs"_s, patch->addnJvmArguments);
    if (!patch->agents.isEmpty())
    {
        QJsonArray array;
        for (const auto& agent : std::as_const(patch->agents))
        {
            QJsonObject agent_object =
                OneSixVersionFormat::libraryToJson(agent->library().get());
            if (!agent->argument().isEmpty())
            {
                agent_object.insert(u"argument"_s, agent->argument());
            }
            array.append(agent_object);
        }
        root.insert(u"+agents"_s, array);
    }
    if (!patch->libraries.isEmpty())
    {
        QJsonArray array;
        for (const auto& value : std::as_const(patch->libraries))
        {
            array.append(OneSixVersionFormat::libraryToJson(value.get()));
        }
        root.insert(u"libraries"_s, array);
    }
    if (!patch->mavenFiles.isEmpty())
    {
        QJsonArray array;
        for (const auto& value : std::as_const(patch->mavenFiles))
        {
            array.append(OneSixVersionFormat::libraryToJson(value.get()));
        }
        root.insert(u"mavenFiles"_s, array);
    }
    if (!patch->jarMods.isEmpty())
    {
        QJsonArray array;
        for (const auto& value : std::as_const(patch->jarMods))
        {
            array.append(OneSixVersionFormat::jarModtoJson(value.get()));
        }
        root.insert(u"jarMods"_s, array);
    }
    if (!patch->mods.isEmpty())
    {
        QJsonArray array;
        for (const auto& value : std::as_const(patch->mods))
        {
            array.append(OneSixVersionFormat::modtoJson(value.get()));
        }
        root.insert(u"mods"_s, array);
    }
    if (!patch->required.empty())
    {
        Meta::serializeRequires(root, &patch->required, u"requires"_s);
    }
    if (!patch->conflicts.empty())
    {
        Meta::serializeRequires(root, &patch->conflicts, u"conflicts"_s);
    }
    if (patch->m_volatile)
    {
        root.insert(u"volatile"_s, true);
    }
    // write the contents to a json document.
    QJsonDocument out;
    out.setObject(root);
    return out;
}

Result<LibraryPtr> OneSixVersionFormat::plusJarModFromJson(
    ProblemContainer& /*problems*/, const QJsonObject& object,
    const QString& filename, const QString& name)
{
    LibraryPtr out(new Library());
    if (!object.contains(u"name"_s))
    {
        return std::unexpected<QString>(
            filename + u"contains a jarmod that doesn't have a 'name' field"_s);
    }

    // just make up something unique on the spot for the library name.
    const QString id = QUuid::createUuid().toString(QUuid::WithoutBraces);
    out->setRawName(GradleSpecifier(u"org.multimc.jarmods:"_s + id + u":1"_s));

    // filename override is the old name
    out->setFilename(object.value(u"name"_s).toString());

    // it needs to be local, it is stored in the instance jarmods folder
    out->setHint(u"local"_s);

    // read the original name if present - some versions did not set it
    // it is the original jar mod filename before it got renamed at the point of
    // addition
    const QString display_name = object.value(u"originalName"_s).toString();
    if (display_name.isEmpty())
    {
        QString fixed = name;
        fixed.remove(u" (jar mod)"_s);
        out->setDisplayName(fixed);
    }
    else
    {
        out->setDisplayName(display_name);
    }
    return out;
}

Result<LibraryPtr> OneSixVersionFormat::jarModFromJson(
    ProblemContainer& problems, const QJsonObject& object,
    const QString& filename)
{
    return libraryFromJson(problems, object, filename);
}

QJsonObject OneSixVersionFormat::jarModtoJson(Library* jarmod)
{
    return libraryToJson(jarmod);
}

Result<LibraryPtr> OneSixVersionFormat::modFromJson(ProblemContainer& problems,
                                                    const QJsonObject& object,
                                                    const QString& filename)
{
    return libraryFromJson(problems, object, filename);
}

QJsonObject OneSixVersionFormat::modtoJson(Library* mod)
{
    return libraryToJson(mod);
}
