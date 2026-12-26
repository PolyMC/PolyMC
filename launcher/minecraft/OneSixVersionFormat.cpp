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
[[nodiscard]] Result<> readString(const QJsonObject& root,
                                  QLatin1StringView key, QString& variable)
{
    if (root.contains(key))
    {
        auto res = requireString(root.value(key));
        if (!res)
        {
            return Unexpected(std::move(res).error());
        }
        variable = std::move(res).value();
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
        return Unexpected(std::move(libs_res).error());
    }
    const QJsonArray libs = std::move(libs_res).value();
    for (const auto library_value : libs)
    {
        auto library_obj = requireObject(library_value);
        if (!library_obj)
        {
            return Unexpected(std::move(library_obj).error());
        }
        // parse the library
        auto library = OneSixVersionFormat::libraryFromJson(
            problems, library_obj.value(), filename);
        if (!library)
        {
            return Unexpected(std::move(library).error());
        }
        list.append(std::move(library).value());
    }
    return {};
}
}  // namespace

Result<LibraryPtr> OneSixVersionFormat::libraryFromJson(
    ProblemContainer& problems, const QJsonObject& object,
    const QString& filename) noexcept
{
    auto out_res =
        MojangVersionFormat::libraryFromJson(problems, object, filename);
    if (!out_res)
    {
        return Unexpected(std::move(out_res).error());
    }
    LibraryPtr out = std::move(out_res).value();
    if (auto res = readString(object, "MMC-hint"_L1, out->m_hint); !res)
    {
        return Unexpected(std::move(res).error());
    }
    if (auto res =
            readString(object, "MMC-absulute_url"_L1, out->m_absoluteURL);
        !res)
    {
        return Unexpected(std::move(res).error());
    }
    if (auto res = readString(object, "MMC-absoluteUrl"_L1, out->m_absoluteURL);
        !res)
    {
        return Unexpected(std::move(res).error());
    }
    if (auto res = readString(object, "MMC-filename"_L1, out->m_filename); !res)
    {
        return Unexpected(std::move(res).error());
    }
    if (auto res = readString(object, "MMC-displayname"_L1, out->m_displayname);
        !res)
    {
        return Unexpected(std::move(res).error());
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
        return Unexpected(
            filename + u" contains a library with an invalid storage path: "_s +
            out->m_name.serialize());
    }
    return out;
}

QJsonObject OneSixVersionFormat::libraryToJson(Library* library) noexcept
{
    QJsonObject library_root = MojangVersionFormat::libraryToJson(library);
    writeString(library_root, u"MMC-absoluteUrl"_s, library->m_absoluteURL);
    writeString(library_root, u"MMC-hint"_s, library->m_hint);
    writeString(library_root, u"MMC-filename"_s, library->m_filename);
    writeString(library_root, u"MMC-displayname"_s, library->m_displayname);
    return library_root;
}

Result<VersionFilePtr> OneSixVersionFormat::versionFileFromJson(
    const QJsonDocument& doc, const QString& filename, bool ordered) noexcept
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

    const Meta::MetadataVersion format_version =
        Meta::parseFormatVersion(root, false);
    switch (format_version)
    {
        case Meta::MetadataVersion::InitialRelease:
            break;
        case Meta::MetadataVersion::Invalid:
            return Unexpected(
                filename +
                u" does not contain a recognizable "
                "version of the metadata format."_s);
    }

    if (ordered)
    {
        if (root.contains("order"_L1))
        {
            auto order = requireInteger(root.value("order"_L1));
            if (!order)
            {
                return Unexpected(std::move(order).error());
            }
            out->order = order.value();
        }
        else
        {
            // FIXME: evaluate if we don't want to return an error here instead
            qCCritical(lcMinecraft) << filename << "doesn't contain an order field";
        }
    }

    out->name = root.value("name"_L1).toString();

    if (root.contains("uid"_L1))
    {
        out->uid = root.value("uid"_L1).toString();
    }
    else
    {
        out->uid = root.value("fileId"_L1).toString();
    }

    out->version = root.value("version"_L1).toString();

    if (auto res = MojangVersionFormat::readVersionProperties(root, out.get());
        !res)
    {
        return Unexpected(std::move(res).error());
    }

    // added for legacy Minecraft window embedding, TODO: remove
    if (auto res = readString(root, "appletClass"_L1, out->appletClass); !res)
    {
        return Unexpected(std::move(res).error());
    }

    if (root.contains("+tweakers"_L1))
    {
        auto tweakers_res = requireArray(root.value("+tweakers"_L1));
        if (!tweakers_res)
        {
            return Unexpected(std::move(tweakers_res).error());
        }
        const QJsonArray tweakers = std::move(tweakers_res).value();
        for (const auto tweaker_value : tweakers)
        {
            auto tweaker = requireString(tweaker_value);
            if (!tweaker)
            {
                return Unexpected(std::move(tweaker).error());
            }
            out->addTweakers.append(std::move(tweaker).value());
        }
    }

    if (root.contains("+traits"_L1))
    {
        auto traits_res = requireArray(root.value("+traits"_L1));
        if (!traits_res)
        {
            return Unexpected(std::move(traits_res).error());
        }
        const QJsonArray traits = std::move(traits_res).value();
        for (const auto trait_value : traits)
        {
            auto trait = requireString(trait_value);
            if (!trait)
            {
                return Unexpected(std::move(trait).error());
            }
            out->traits.insert(std::move(trait).value());
        }
    }

    if (root.contains("+jvmArgs"_L1))
    {
        auto args_res = requireArray(root.value("+jvmArgs"_L1));
        if (!args_res)
        {
            return Unexpected(std::move(args_res).error());
        }
        const QJsonArray args = std::move(args_res).value();
        for (const auto arg : args)
        {
            auto arg_str = requireString(arg);
            if (!arg_str)
            {
                return Unexpected(std::move(arg_str).error());
            }
            out->addnJvmArguments.append(std::move(arg_str).value());
        }
    }

    if (root.contains("runtimes"_L1))
    {
        auto runtimes = requireArray(root.value("runtimes"_L1));
        if (!runtimes)
        {
            return Unexpected(std::move(runtimes).error());
        }
        out->runtimes = std::move(runtimes).value();
    }

    if (root.contains("modpack"_L1))
    {
        auto modpack = requireObject(root.value("modpack"_L1));
        if (!modpack)
        {
            return Unexpected(std::move(modpack).error());
        }
        out->modpack = std::move(modpack).value();
    }

    if (root.contains("jarMods"_L1))
    {
        auto jar_mods_res = requireArray(root.value("jarMods"_L1));
        if (!jar_mods_res)
        {
            return Unexpected(std::move(jar_mods_res).error());
        }
        const QJsonArray jar_mods = std::move(jar_mods_res).value();
        for (const auto jar_mod_value : jar_mods)
        {
            auto jar_mod_obj = requireObject(jar_mod_value);
            if (!jar_mod_obj)
            {
                return Unexpected(std::move(jar_mod_obj).error());
            }
            // parse the jarmod
            auto jar_mod = OneSixVersionFormat::jarModFromJson(
                *out, jar_mod_obj.value(), filename);
            if (!jar_mod)
            {
                return Unexpected(std::move(jar_mod).error());
            }
            // and add to jar mods
            out->jarMods.append(std::move(jar_mod).value());
        }
    }
    else if (root.contains(
                 "+jarMods"_L1))  // DEPRECATED: old style '+jarMods' are only here
                                  // for backwards compatibility
    {
        auto jar_mods_res = requireArray(root.value("+jarMods"_L1));
        if (!jar_mods_res)
        {
            return Unexpected(std::move(jar_mods_res).error());
        }
        const QJsonArray jar_mods = std::move(jar_mods_res).value();
        for (const auto jar_mod_value : jar_mods)
        {
            auto jar_mod_obj = requireObject(jar_mod_value);
            if (!jar_mod_obj)
            {
                return Unexpected(std::move(jar_mod_obj).error());
            }
            // parse the jarmod
            auto jar_mod = OneSixVersionFormat::plusJarModFromJson(
                *out, jar_mod_obj.value(), filename, out->name);
            if (!jar_mod)
            {
                return Unexpected(std::move(jar_mod).error());
            }
            // and add to jar mods
            out->jarMods.append(std::move(jar_mod).value());
        }
    }

    if (root.contains("mods"_L1))
    {
        auto mods_res = requireArray(root.value("mods"_L1));
        if (!mods_res)
        {
            return Unexpected(std::move(mods_res).error());
        }
        const QJsonArray mods = std::move(mods_res).value();
        for (const auto mod_value : mods)
        {
            auto mod_obj = requireObject(mod_value);
            if (!mod_obj)
            {
                return Unexpected(std::move(mod_obj).error());
            }
            // parse the mod
            auto mod = OneSixVersionFormat::modFromJson(*out, mod_obj.value(),
                                                        filename);
            if (!mod)
            {
                return Unexpected(std::move(mod).error());
            }
            // and add to mods
            out->mods.append(std::move(mod).value());
        }
    }

    const bool has_plus_libraries = root.contains("+libraries"_L1);
    const bool has_libraries = root.contains("libraries"_L1);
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
            return Unexpected(std::move(res).error());
        }
        if (auto res = readLibs(root, *out, filename, "+libraries"_L1,
                                out->libraries);
            !res)
        {
            return Unexpected(std::move(res).error());
        }
    }
    else if (has_libraries)
    {
        if (auto res = readLibs(root, *out, filename, "libraries"_L1,
                                out->libraries);
            !res)
        {
            return Unexpected(std::move(res).error());
        }
    }
    else if (has_plus_libraries)
    {
        if (auto res = readLibs(root, *out, filename, "+libraries"_L1,
                                out->libraries);
            !res)
        {
            return Unexpected(std::move(res).error());
        }
    }

    if (root.contains("mavenFiles"_L1))
    {
        if (auto res = readLibs(root, *out, filename, "mavenFiles"_L1,
                                out->mavenFiles);
            !res)
        {
            return Unexpected(std::move(res).error());
        }
    }

    if (root.contains("+agents"_L1))
    {
        auto agents_res = requireArray(root.value("+agents"_L1));
        if (!agents_res)
        {
            return Unexpected(std::move(agents_res).error());
        }
        const QJsonArray agents = std::move(agents_res).value();
        for (const auto agent_value : agents)
        {
            auto agent_obj = requireObject(agent_value);
            if (!agent_obj)
            {
                return Unexpected(std::move(agent_obj).error());
            }
            auto library = libraryFromJson(*out, agent_obj.value(), filename);
            if (!library)
            {
                return Unexpected(std::move(library).error());
            }
            QString arg = u""_s;
            if (auto res = readString(agent_obj.value(), "argument"_L1, arg);
                !res)
            {
                return Unexpected(std::move(res).error());
            }
            AgentPtr agent(new Agent(std::move(library).value(), arg));
            out->agents.append(agent);
        }
    }

    // if we have mainJar, just use it
    if (root.contains("mainJar"_L1))
    {
        auto library_obj = requireObject(root, "mainJar");
        if (!library_obj)
        {
            return Unexpected(std::move(library_obj).error());
        }
        auto main_jar = libraryFromJson(*out, library_obj.value(), filename);
        if (!main_jar)
        {
            return Unexpected(std::move(main_jar).error());
        }
        out->mainJar = std::move(main_jar).value();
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

    if (root.contains("requires"_L1))
    {
        if (auto res = Meta::parseRequires(root, &out->required); !res)
        {
            return Unexpected(std::move(res).error());
        }
    }
    const QString depends_on_minecraft_version =
        root.value("mcVersion"_L1).toString();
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
            return Unexpected(std::move(res).error());
        }
    }
    if (root.contains("volatile"_L1))
    {
        auto is_volatile = requireBoolean(root, "volatile");
        if (!is_volatile)
        {
            return Unexpected(std::move(is_volatile).error());
        }
        out->m_volatile = is_volatile.value();
    }

    /* removed features that shouldn't be used */
    if (root.contains("tweakers"_L1))
    {
        out->addProblem(
            ProblemSeverity::Error,
            QObject::tr(
                "Version file contains unsupported element 'tweakers'"));
    }
    if (root.contains("-libraries"_L1))
    {
        out->addProblem(
            ProblemSeverity::Error,
            QObject::tr(
                "Version file contains unsupported element '-libraries'"));
    }
    if (root.contains("-tweakers"_L1))
    {
        out->addProblem(
            ProblemSeverity::Error,
            QObject::tr(
                "Version file contains unsupported element '-tweakers'"));
    }
    if (root.contains("-minecraftArguments"_L1))
    {
        out->addProblem(ProblemSeverity::Error,
                        QObject::tr("Version file contains unsupported element "
                                    "'-minecraftArguments'"));
    }
    if (root.contains("+minecraftArguments"_L1))
    {
        out->addProblem(ProblemSeverity::Error,
                        QObject::tr("Version file contains unsupported element "
                                    "'+minecraftArguments'"));
    }
    return out;
}

QJsonDocument OneSixVersionFormat::versionFileToJson(
    const VersionFilePtr& patch) noexcept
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
    const QString& filename, const QString& name) noexcept
{
    LibraryPtr out(new Library());
    if (!object.contains("name"_L1))
    {
        return Unexpected(
            filename + u"contains a jarmod that doesn't have a 'name' field"_s);
    }

    // just make up something unique on the spot for the library name.
    const QString id = QUuid::createUuid().toString(QUuid::WithoutBraces);
    out->setRawName(GradleSpecifier(u"org.multimc.jarmods:"_s + id + u":1"_s));

    // filename override is the old name
    out->setFilename(object.value("name"_L1).toString());

    // it needs to be local, it is stored in the instance jarmods folder
    out->setHint(u"local"_s);

    // read the original name if present - some versions did not set it
    // it is the original jar mod filename before it got renamed at the point of
    // addition
    const QString display_name = object.value("originalName"_L1).toString();
    if (display_name.isEmpty())
    {
        QString fixed = name;
        fixed.remove(" (jar mod)"_L1);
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
    const QString& filename) noexcept
{
    return libraryFromJson(problems, object, filename);
}

QJsonObject OneSixVersionFormat::jarModtoJson(Library* jarmod) noexcept
{
    return libraryToJson(jarmod);
}

Result<LibraryPtr> OneSixVersionFormat::modFromJson(
    ProblemContainer& problems, const QJsonObject& object,
    const QString& filename) noexcept
{
    return libraryFromJson(problems, object, filename);
}

QJsonObject OneSixVersionFormat::modtoJson(Library* mod) noexcept
{
    return libraryToJson(mod);
}
