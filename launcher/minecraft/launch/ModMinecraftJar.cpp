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

#include "ModMinecraftJar.h"
#include <QDir>
#include <QFile>
#include <QStringList>
#include <memory>
#include "launch/LaunchTask.h"
#include "MMCZip.h"
#include "FileSystem.h"
#include "minecraft/LaunchProfile.h"
#include "minecraft/MinecraftInstance.h"
#include "minecraft/PackProfile.h"

using namespace Qt::StringLiterals;

void ModMinecraftJar::executeTask()
{
    const auto minecraft_instance =
        std::dynamic_pointer_cast<MinecraftInstance>(m_parent->instance());

    const auto jar_mods = minecraft_instance->getJarMods();
    if (jar_mods.empty())
    {
        emitSucceeded();
        return;
    }
    // nuke obsolete stripped jar(s) if needed
    if (!FS::ensureFolderPathExists(minecraft_instance->binRoot()))
    {
        emitFailed(tr("Couldn't create the bin folder for Minecraft.jar"));
        return;
    }

    const QString final_jar_path =
        QDir(minecraft_instance->binRoot()).absoluteFilePath(u"minecraft.jar"_s);
    if (!removeJar())
    {
        emitFailed(
            tr("Couldn't remove stale jar file: %1").arg(final_jar_path));
        return;
    }

    // create temporary modded jar, if needed
    const auto components = minecraft_instance->getPackProfile();
    const auto profile = components->getProfile();
    const auto main_jar = profile->getMainJar();
    if (!main_jar)
    {
        emitFailed(
            tr("Couldn't find the Minecraft jar file to add the jar mods to."));
        return;
    }
    QStringList jars;
    QStringList native_jars;
    QStringList native32_jars;
    QStringList native64_jars;
    main_jar->getApplicableFiles(minecraft_instance->runtimeContext(), jars,
                                 native_jars, native32_jars, native64_jars,
                                 minecraft_instance->getLocalLibraryPath());
    // Native libraries only end up in the native lists, leaving this one
    // empty
    if (jars.isEmpty())
    {
        emitFailed(
            tr("Couldn't find the Minecraft jar file to add the jar mods "
               "to."));
        return;
    }
    const QString source_jar_path = jars[0];
    if (!MMCZip::createModdedJar(source_jar_path, final_jar_path, jar_mods))
    {
        emitFailed(tr("Failed to create the custom Minecraft jar file."));
        return;
    }
    emitSucceeded();
}

void ModMinecraftJar::finalize()
{
    removeJar();
}

bool ModMinecraftJar::removeJar()
{
    const auto minecraft_instance =
        std::dynamic_pointer_cast<MinecraftInstance>(m_parent->instance());
    const QString final_jar_path =
        QDir(minecraft_instance->binRoot()).absoluteFilePath(u"minecraft.jar"_s);
    QFile final_jar(final_jar_path);
    if (final_jar.exists() && !final_jar.remove())
    {
        return false;
    }
    return true;
}

#include "moc_ModMinecraftJar.cpp"
