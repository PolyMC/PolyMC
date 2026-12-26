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

#include <QFile>

#include "Application.h"
#include "FileSystem.h"
#include "minecraft/mod/MetadataHandler.h"
#include "minecraft/mod/ModFolderModel.h"
#include "net/Download.h"

using namespace Qt::StringLiterals;

namespace
{
bool indexedPackAlreadyInstalled(QDir dir, const ModPlatform::IndexedPack& pack)
{
    Metadata::ModStruct existing;
    if (!pack.slug.isEmpty() &&
        QFile::exists(dir.absoluteFilePath(pack.slug + u".pw.toml"_s)))
    {
        existing = Metadata::get(dir, pack.slug);
    }
    if (!existing.isValid() || existing.project_id != pack.addonId ||
        existing.provider != pack.provider || existing.api_url != pack.apiUrl)
    {
        QVariant addon_id = pack.addonId;
        existing = Metadata::get(dir, addon_id);
        if (!existing.isValid() || existing.project_id != pack.addonId ||
            existing.provider != pack.provider ||
            existing.api_url != pack.apiUrl)
        {
            return false;
        }
    }
    return true;
}
}  // namespace

ModDownloadTask::ModDownloadTask(
    const ModPlatform::IndexedPack& mod,
    const ModPlatform::IndexedVersion& version, ResourceFolderModel* mods,
    bool indexed)
    : m_mod(mod), m_mod_version(version), mods(mods)
{
    if (indexed && mods->isIndexed())
    {
        m_update_task.reset(
            new LocalModUpdateTask(mods->indexDir(), m_mod, m_mod_version));
        connect(m_update_task.get(), &LocalModUpdateTask::hasOldMod, this,
                &ModDownloadTask::hasOldMod);
    }

    auto files_net_job = makeUniqueQObjectPtr<NetJob>(tr("Mod download"),
                                                      APPLICATION->network());
    files_net_job->setStatusSubject(tr("Downloading mod"));

    auto download = Net::Download::makeFile(
        QUrl(m_mod_version.downloadUrl),
        mods->dir().absoluteFilePath(getFilename()));
    if (m_mod_version.fileSize > 0)
    {
        download->setExpectedSize(m_mod_version.fileSize);
        setExpectedSize(m_mod_version.fileSize);
    }
    m_download = download.get();
    files_net_job->addNetAction(std::move(download));
    connect(files_net_job.get(), &NetJob::succeeded, this,
            &ModDownloadTask::downloadSucceeded);

    setStatusSubject(tr("Downloading mod"));
    addTask(std::move(files_net_job));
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
    if (!mods->canInteract())
    {
        if (!mods->canAdd())
        {
            emitFailed(
                tr("Cannot modify files while the instance is running."));
            return;
        }
        const QString target_path = mods->dir().absoluteFilePath(file_name);
        if (QFile::exists(target_path) ||
            QFile::exists(target_path + u".disabled"_s))
        {
            emitFailed(
                tr("Cannot overwrite '%1' while the instance is running.")
                    .arg(file_name));
            return;
        }
        if (m_update_task &&
            indexedPackAlreadyInstalled(mods->indexDir(), m_mod))
        {
            emitFailed(
                tr("Cannot replace existing '%1' while the instance is "
                   "running.")
                    .arg(m_mod.name));
            return;
        }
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
    if (!mods->canInteract())
    {
        return;
    }
    const auto& [name, filename] = to_delete;
    if (!name.isEmpty() && filename != m_mod_version.fileName)
    {
        mods->uninstallResource(filename, true);
    }
}

// This indirection is done so that we don't delete a mod before being sure it
// was downloaded successfully!
void ModDownloadTask::hasOldMod(QString name, QString filename)
{
    to_delete = {std::move(name), std::move(filename)};
}

#include "moc_ModDownloadTask.cpp"
