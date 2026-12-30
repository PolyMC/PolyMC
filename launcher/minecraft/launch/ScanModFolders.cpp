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

#include "ScanModFolders.h"
#include <memory>
#include "launch/LaunchTask.h"
#include "minecraft/MinecraftInstance.h"
#include "minecraft/mod/ResourceFolderModel.h"

void ScanModFolders::executeTask()
{
    const auto inst = m_parent->instance();

    auto* loaders = inst->loaderModList();
    connect(loaders, &ResourceFolderModel::updateFinished, this,
            &ScanModFolders::modsDone, Qt::SingleShotConnection);
    if (!loaders->update() && !loaders->isUpdating())
    {
        disconnect(loaders, &ResourceFolderModel::updateFinished, this,
                   &ScanModFolders::modsDone);
        m_modsDone = true;
    }

    auto* cores = inst->coreModList();
    connect(cores, &ResourceFolderModel::updateFinished, this,
            &ScanModFolders::coreModsDone, Qt::SingleShotConnection);
    if (!cores->update() && !cores->isUpdating())
    {
        disconnect(cores, &ResourceFolderModel::updateFinished, this,
                   &ScanModFolders::coreModsDone);
        m_coreModsDone = true;
    }
    checkDone();
}

void ScanModFolders::modsDone()
{
    m_modsDone = true;
    checkDone();
}

void ScanModFolders::coreModsDone()
{
    m_coreModsDone = true;
    checkDone();
}

void ScanModFolders::checkDone()
{
    if (isRunning() && m_modsDone && m_coreModsDone)
    {
        emitSucceeded();
    }
}

#include "moc_ScanModFolders.cpp"
