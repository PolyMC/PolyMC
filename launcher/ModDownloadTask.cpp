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
 */

#include "ModDownloadTask.h"

#include "Application.h"
#include "FileSystem.h"
#include "minecraft/mod/ModFolderModel.h"
#include "net/Download.h"

ModDownloadTask::ModDownloadTask(
    const ModPlatform::IndexedPack& mod,
    const ModPlatform::IndexedVersion& version,
    const std::shared_ptr<ResourceFolderModel> mods, bool is_indexed)
    : m_mod(mod), m_mod_version(version), mods(mods)
{
    auto modFolderModel = std::dynamic_pointer_cast<ModFolderModel>(mods);
    if (is_indexed && modFolderModel)
    {
        m_update_task.reset(new LocalModUpdateTask(modFolderModel->indexDir(),
                                                   m_mod, m_mod_version));
        connect(m_update_task.get(), &LocalModUpdateTask::hasOldMod, this,
                &ModDownloadTask::hasOldMod);
    }

    m_filesNetJob.reset(new NetJob(tr("Mod download"), APPLICATION->network()));
    m_filesNetJob->setStatus(tr("Downloading %1...").arg(m_mod.name));

    m_download = Net::Download::makeFile(
        m_mod_version.downloadUrl, mods->dir().absoluteFilePath(getFilename()));
    if (m_mod_version.fileSize > 0)
    {
        m_download->setExpectedSize(m_mod_version.fileSize);
        setExpectedSize(m_mod_version.fileSize);
    }
    m_filesNetJob->addNetAction(m_download);
    connect(m_filesNetJob.get(), &NetJob::succeeded, this,
            &ModDownloadTask::downloadSucceeded);
    connect(m_filesNetJob.get(), &NetJob::finished, this,
            &ModDownloadTask::downloadFinished);

    setStatus(tr("Downloading %1...").arg(m_mod.name));
    addTask(m_filesNetJob);
}

bool ModDownloadTask::wasCacheHit() const
{
    return m_download && m_download->wasCacheHit();
}

void ModDownloadTask::executeTask()
{
    const auto& file_name = getFilename();
    if (!FS::isSafeFileName(file_name))
    {
        emitFailed(tr("Invalid file name: %1").arg(file_name));
        return;
    }
    if (m_update_task)
    {
        m_update_task->start();
        if (!m_update_task->wasSuccessful())
        {
            emitFailed(m_update_task->failReason());
            return;
        }
    }
    SequentialTask::executeTask();
}

void ModDownloadTask::downloadSucceeded()
{
    auto name = std::get<0>(to_delete);
    auto filename = std::get<1>(to_delete);
    if (!name.isEmpty() && filename != m_mod_version.fileName)
    {
        static_cast<ModFolderModel*>(mods.get())->uninstallMod(filename, true);
    }
}

void ModDownloadTask::downloadFinished()
{
    m_filesNetJob.reset();
}

// This indirection is done so that we don't delete a mod before being sure it
// was downloaded successfully!
void ModDownloadTask::hasOldMod(QString name, QString filename)
{
    to_delete = {name, filename};
}

#include "moc_ModDownloadTask.cpp"
