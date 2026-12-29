// SPDX-License-Identifier: GPL-3.0-only
/*
 *  PolyMC - Minecraft Launcher
 *  Copyright (C) 2022 Sefa Eyeoglu <contact@scrumplex.net>
 *  Copyright (C) 2022 dada513 <dada513@protonmail.com>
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

#include "MinecraftLaunchSteps.h"
#include "Logging.h"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QMetaObject>
#include <QString>
#include <QStringList>
#include <utility>

#include "Application.h"
#include "ArchiveReader.h"
#include "FileSystem.h"
#include "MMCZip.h"
#include "java/JavaVersion.h"
#include "launch/LaunchTask.h"
#include "minecraft/AssetsUtils.h"
#include "minecraft/LaunchProfile.h"
#include "minecraft/MinecraftInstance.h"
#include "minecraft/PackProfile.h"

using namespace Qt::StringLiterals;

#ifdef major
#undef major
#endif
#ifdef minor
#undef minor
#endif

namespace
{

QString replaceNativeSuffix(QString target, const QString& suffix,
                            const QString& replacement)
{
    if (!target.endsWith(suffix))
    {
        return target;
    }
    target.resize(target.length() - suffix.length());
    return target + replacement;
}

Result<> unzipNativeJar(const QString& source, const QString& destination,
                        bool jnihack, bool openal, bool glfw, bool sdl)
{
    Archive::Reader reader;
    if (auto open_res = reader.open(source, Archive::ReadMode::ZipOnly);
        !open_res)
    {
        return open_res;
    }

    while (true)
    {
        auto next_res = reader.nextEntry();
        if (!next_res)
        {
            return Unexpected(std::move(next_res).error());
        }
        if (!next_res.value())
        {
            break;
        }
        const Archive::EntryInfo& info = *next_res.value();

        QString name = info.m_name;
        if ((glfw && name.contains("glfw"_L1, Qt::CaseInsensitive)) ||
            (openal && name.contains("openal"_L1, Qt::CaseInsensitive)) ||
            (sdl && name.contains("sdl"_L1, Qt::CaseInsensitive)))
        {
            if (auto skip_res = reader.skipEntry(); !skip_res)
            {
                return skip_res;
            }
            continue;
        }
        if (jnihack)
        {
            name = replaceNativeSuffix(name, u".jnilib"_s, u".dylib"_s);
        }

        const bool is_dir_entry = info.m_is_directory;
        const auto resolved =
            FS::resolvePathInside(destination, name, is_dir_entry);
        if (!resolved)
        {
            qCWarning(lcLaunch) << "Skipping native" << name
                                << "as it tries to place itself outside of"
                                << destination;
            if (auto skip_res = reader.skipEntry(); !skip_res)
            {
                return skip_res;
            }
            continue;
        }
        if (info.m_is_symlink || info.m_is_hardlink)
        {
            qCWarning(lcLaunch)
                << "Skipping native" << name << "as it is a symbolic link";
            if (auto skip_res = reader.skipEntry(); !skip_res)
            {
                return skip_res;
            }
            continue;
        }

        QString absolute_file_path = *resolved;
        if (is_dir_entry)
        {
            if (!absolute_file_path.endsWith(u'/'))
            {
                absolute_file_path.append(u'/');
            }
            if (!FS::ensureFolderPathExists(absolute_file_path))
            {
                return Unexpected(u"Failed to create directory "_s +
                                  absolute_file_path);
            }
            if (auto skip_res = reader.skipEntry(); !skip_res)
            {
                return skip_res;
            }
        }
        else if (auto write_res =
                     reader.extractEntryToFile(absolute_file_path);
                 !write_res)
        {
            return Unexpected(std::move(write_res).error());
        }
    }
    return {};
}

bool removeModdedJar(const MinecraftInstance& instance)
{
    const QString final_jar_path =
        QDir(instance.binRoot()).absoluteFilePath(u"minecraft.jar"_s);
    QFile final_jar(final_jar_path);
    return !final_jar.exists() || final_jar.remove();
}

}  // namespace

namespace MinecraftLaunchSteps
{

Result<> createGameFolders(LaunchTask& task)
{
    const auto instance = task.instance();
    if (!FS::ensureFolderPathExists(instance->gameRoot()))
    {
        task.onLogLine(u"Couldn't create the main game folder"_s,
                       MessageLevel::Error);
        return Unexpected(
            QCoreApplication::translate("CreateGameFolders",
                                        "Couldn't create the main game folder"));
    }

    // Workaround for MCL-3732: ensure 'server-resource-packs' exists
    if (!FS::ensureFolderPathExists(
            FS::pathCombine(instance->gameRoot(), u"server-resource-packs"_s)))
    {
        task.onLogLine(u"Couldn't create the 'server-resource-packs' folder"_s,
                       MessageLevel::Error);
    }
    return {};
}

Result<> claimAccount(LaunchTask& task)
{
    task.claimSessionAccount();
    return {};
}

void releaseAccount(LaunchTask& task)
{
    task.releaseSessionAccount();
}

Result<> modMinecraftJar(LaunchTask& task)
{
    const auto instance = task.instance();
    const auto jar_mods = instance->getJarMods();
    if (jar_mods.empty())
    {
        return {};
    }

    if (!FS::ensureFolderPathExists(instance->binRoot()))
    {
        return Unexpected(QCoreApplication::translate(
            "ModMinecraftJar",
            "Couldn't create the bin folder for Minecraft.jar"));
    }

    const QString final_jar_path =
        QDir(instance->binRoot()).absoluteFilePath(u"minecraft.jar"_s);
    if (!removeModdedJar(*instance))
    {
        return Unexpected(QCoreApplication::translate(
                              "ModMinecraftJar",
                              "Couldn't remove stale jar file: %1")
                              .arg(final_jar_path));
    }

    const auto profile = instance->getPackProfile()->getProfile();
    const auto main_jar = profile->getMainJar();
    if (!main_jar)
    {
        return Unexpected(QCoreApplication::translate(
            "ModMinecraftJar",
            "Couldn't find the Minecraft jar file to add the jar mods to."));
    }

    QStringList jars;
    QStringList native_jars;
    QStringList native32_jars;
    QStringList native64_jars;
    main_jar->getApplicableFiles(instance->runtimeContext(), jars, native_jars,
                                 native32_jars, native64_jars,
                                 instance->getLocalLibraryPath());
    if (jars.isEmpty())
    {
        return Unexpected(QCoreApplication::translate(
            "ModMinecraftJar",
            "Couldn't find the Minecraft jar file to add the jar mods to."));
    }

    if (const auto res =
            MMCZip::createModdedJar(jars[0], final_jar_path, jar_mods);
        !res)
    {
        qCCritical(lcLaunch) << res.error();
        return Unexpected(
            QCoreApplication::translate(
                "ModMinecraftJar",
                "Failed to create the custom Minecraft jar file: %1")
                .arg(res.error()));
    }
    return {};
}

void finalizeModMinecraftJar(LaunchTask& task)
{
    removeModdedJar(*task.instance());
}

Result<> extractNatives(LaunchTask& task)
{
    const auto instance = task.instance();
    const auto native_jars = instance->getNativeJars();
    if (native_jars.isEmpty())
    {
        return {};
    }

    const auto settings = instance->settings();
    const bool native_openal = settings->get(u"UseNativeOpenAL"_s).toBool();
    const bool native_glfw = settings->get(u"UseNativeGLFW"_s).toBool();
    const bool native_sdl = settings->get(u"UseNativeSDL"_s).toBool();

    const auto output_path = instance->getNativePath();
    const bool jni_hack_enabled = instance->getJavaVersion().major() >= 8;
    for (const auto& source : native_jars)
    {
        if (const auto res =
                unzipNativeJar(source, output_path, jni_hack_enabled,
                               native_openal, native_glfw, native_sdl);
            !res)
        {
            const char* reason = QT_TRANSLATE_NOOP(
                "ExtractNatives",
                "Couldn't extract native jar '%1' to destination '%2': %3");
            task.onLogLine(
                QString::fromUtf8(reason).arg(source, output_path, res.error()),
                MessageLevel::Fatal);
            return Unexpected(
                QCoreApplication::translate("ExtractNatives", reason)
                    .arg(source, output_path, res.error()));
        }
    }
    return {};
}

void finalizeExtractNatives(LaunchTask& task)
{
    const QString target_dir =
        FS::pathCombine(task.instance()->instanceRoot(), u"natives/"_s);
    FS::deletePath(target_dir);
}

Result<> reconstructAssets(LaunchTask& task)
{
    const auto instance = task.instance();
    const auto assets =
        instance->getPackProfile()->getProfile()->getMinecraftAssets();
    if (const auto res =
            AssetsUtils::reconstructAssets(assets->id, instance->resourcesDir());
        !res)
    {
        task.onLogLine(
            u"Failed to reconstruct Minecraft assets: "_s + res.error(),
            MessageLevel::Error);
    }
    return {};
}

Result<> verifyJavaInstall(LaunchTask& task)
{
    const auto instance = task.instance();
    const auto settings = instance->settings();
    const auto stored_version = settings->get(u"JavaVersion"_s).toString();
    const auto ignore_compatibility =
        settings->get(u"IgnoreJavaCompatibility"_s).toBool();

    const auto compatible_majors =
        instance->getPackProfile()->getProfile()->getCompatibleJavaMajors();
    const JavaVersion java_version(stored_version);

    if (compatible_majors.isEmpty() ||
        compatible_majors.contains(java_version.major()))
    {
        return {};
    }

    if (ignore_compatibility)
    {
        task.onLogLine(
            QCoreApplication::translate(
                "VerifyJavaInstall",
                "Java major version is incompatible. Things might break."),
            MessageLevel::Warning);
        return {};
    }

    task.onLogLine(
        QCoreApplication::translate(
            "VerifyJavaInstall",
            "This instance is not compatible with Java version %1.\n"
            "Please switch to one of the following Java versions for "
            "this instance:")
            .arg(java_version.major()),
        MessageLevel::Error);
    for (const auto major : std::as_const(compatible_majors))
    {
        task.onLogLine(QCoreApplication::translate("VerifyJavaInstall",
                                                   "Java version %1")
                           .arg(major),
                       MessageLevel::Error);
    }
    return Unexpected(u"Incompatible Java major version"_s);
}

Result<> quitAfterGameStop(LaunchTask&)
{
    QMetaObject::invokeMethod(APPLICATION, &QCoreApplication::quit,
                              Qt::QueuedConnection);
    return {};
}

}  // namespace MinecraftLaunchSteps
