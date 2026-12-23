// SPDX-License-Identifier: GPL-3.0-only
/*
 *  PolyMC - Minecraft Launcher
 *  Copyright (c) 2022 flowln <flowlnlnln@gmail.com>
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

#include "ModFolderLoadTask.h"

#include "minecraft/mod/MetadataHandler.h"
#include "minecraft/mod/ModDetails.h"

#include <QThread>
#include <utility>

ModFolderLoadTask::ModFolderLoadTask(QDir mods_dir, QDir index_dir,
                                     bool is_indexed, bool clean_orphan)
    : Task(nullptr, false),
      m_mods_dir(mods_dir),
      m_index_dir(index_dir),
      m_is_indexed(is_indexed),
      m_clean_orphan(clean_orphan),
      m_result(new Result()),
      m_thread_to_spawn_into(thread())
{
}

void ModFolderLoadTask::executeTask()
{
    if (thread() != m_thread_to_spawn_into)
    {
        connect(this, &Task::finished, this->thread(), &QThread::quit);
    }

    std::map<QString, std::unique_ptr<Mod>> mods;

    if (m_is_indexed)
    {
        // Read metadata first
        getFromMetadata(mods);
    }

    // Read JAR files that don't have metadata
    m_mods_dir.refresh();
    for (const auto& entry : m_mods_dir.entryInfoList())
    {
        if (m_aborted)
        {
            emitAborted();
            return;
        }
        auto mod = std::make_unique<Mod>(entry);
        const QString id = mod->internal_id();

        if (mod->enabled())
        {
            auto it = mods.find(id);
            if (it != mods.end())
            {
                it->second->setStatus(ModStatus::Installed);
            }
            else
            {
                mod->setStatus(ModStatus::NoMetadata);
                mods[id] = std::move(mod);
            }
        }
        else
        {
            QString chopped_id = id.chopped(9);
            auto it = mods.find(chopped_id);
            if (it != mods.end())
            {
                auto metadata = it->second->metadata();
                if (metadata)
                {
                    mod->setMetadata(*metadata);
                    mod->setStatus(ModStatus::Installed);
                    mods.erase(it);
                }
                else
                {
                    mod->setStatus(ModStatus::NoMetadata);
                }
                mods[id] = std::move(mod);
            }
            else
            {
                mod->setStatus(ModStatus::NoMetadata);
                mods[id] = std::move(mod);
            }
        }
    }

    // Remove orphan metadata to prevent issues
    // See https://github.com/PolyMC/PolyMC/issues/996
    if (m_clean_orphan)
    {
        for (auto iter = mods.begin(); iter != mods.end();)
        {
            if (iter->second->status() == ModStatus::NotInstalled)
            {
                // Only remove the metadata: the file it points to doesn't
                // exist, and the filename comes from the metadata itself, so it
                // can't be trusted for deletion
                if (iter->second->metadata())
                {
                    Metadata::remove(m_index_dir,
                                     iter->second->metadata()->slug);
                }
                iter = mods.erase(iter);
            }
            else
            {
                ++iter;
            }
        }
    }

    for (auto& [id, mod] : mods)
    {
        mod->moveToThread(m_thread_to_spawn_into);
        m_result->mods.insert(id, Mod::Ptr(mod.release()));
    }

    if (m_aborted)
    {
        emitAborted();
    }
    else
    {
        emitSucceeded();
    }
}

void ModFolderLoadTask::getFromMetadata(
    std::map<QString, std::unique_ptr<Mod>>& mods)
{
    m_index_dir.refresh();
    for (const auto& entry : m_index_dir.entryList(QDir::Files))
    {
        if (m_aborted)
        {
            return;
        }
        auto metadata = Metadata::get(m_index_dir, entry);

        if (!metadata.isValid())
        {
            continue;
        }

        auto mod = std::make_unique<Mod>(m_mods_dir, metadata);
        mod->setStatus(ModStatus::NotInstalled);
        const QString id = mod->internal_id();
        mods[id] = std::move(mod);
    }
}

#include "moc_ModFolderLoadTask.cpp"
