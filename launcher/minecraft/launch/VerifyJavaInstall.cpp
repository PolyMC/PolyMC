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

#include "VerifyJavaInstall.h"

#include <QString>
#include <memory>
#include <utility>

#include "launch/LaunchTask.h"
#include "java/JavaVersion.h"
#include "minecraft/LaunchProfile.h"
#include "minecraft/PackProfile.h"
#include "minecraft/MinecraftInstance.h"

using namespace Qt::StringLiterals;

#undef major
#undef minor

void VerifyJavaInstall::executeTask()
{
    const auto instance =
        std::dynamic_pointer_cast<MinecraftInstance>(m_parent->instance());
    const auto pack_profile = instance->getPackProfile();
    const auto settings = instance->settings();
    const auto stored_version = settings->get(u"JavaVersion"_s).toString();
    const auto ignore_compatibility =
        settings->get(u"IgnoreJavaCompatibility"_s).toBool();

    const auto compatible_majors =
        pack_profile->getProfile()->getCompatibleJavaMajors();

    const JavaVersion java_version(stored_version);

    if (compatible_majors.isEmpty() ||
        compatible_majors.contains(java_version.major()))
    {
        emitSucceeded();
        return;
    }

    if (ignore_compatibility)
    {
        Q_EMIT logLine(
            tr("Java major version is incompatible. Things might break."),
            MessageLevel::Warning);
        emitSucceeded();
        return;
    }

    Q_EMIT logLine(tr("This instance is not compatible with Java version %1.\n"
                    "Please switch to one of the following Java versions for "
                    "this instance:")
                     .arg(java_version.major()),
                 MessageLevel::Error);
    for (const auto major : std::as_const(compatible_majors))
    {
        Q_EMIT logLine(tr("Java version %1").arg(major), MessageLevel::Error);
    }
    emitFailed(u"Incompatible Java major version"_s);
}

#include "moc_VerifyJavaInstall.cpp"
