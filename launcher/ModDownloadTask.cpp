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
#include <QFileInfo>

#include "LauncherServices.h"
#include "FileSystem.h"
#include "minecraft/mod/MetadataHandler.h"
#include "minecraft/mod/Resource.h"
#include "net/ChecksumValidator.h"
#include "net/Request.h"

#include <optional>
#include <utility>

using namespace Qt::StringLiterals;

namespace
{
bool isExistingDisabledOnly(
    const QDir& dir, const std::optional<Metadata::ModStruct>& existing)
{
    if (!existing)
    {
        return false;
    }
    const QString base = Resource::stripDisabledSuffix(existing->filename);
    if (base.isEmpty() || !FS::isSafeFileName(base))
    {
        return false;
    }
    return !QFileInfo::exists(dir.absoluteFilePath(base)) &&
           QFileInfo::exists(
               dir.absoluteFilePath(Resource::withDisabledSuffix(base)));
}
}  // namespace

ModDownloadTask::ModDownloadTask(
    const ModPlatform::IndexedPack& mod,
    const ModPlatform::IndexedVersion& version, ResourceFolderModel* mods,
    bool indexed)
    : m_mod(mod),
      m_mod_version(version),
      mods(mods),
      m_is_indexed(indexed && mods && mods->isIndexed())
{
    if (m_mod_version.fileSize > 0)
    {
        setExpectedSize(m_mod_version.fileSize);
    }
    setStatusSubject(tr("Downloading mod"));
}

bool ModDownloadTask::wasCacheHit() const
{
    return m_download && m_download->wasCacheHit();
}

void ModDownloadTask::executeTask()
{
    const auto& file_name = getFilename();
    if (!FS::isSafeFileName(file_name) ||
        file_name.compare(".index"_L1, Qt::CaseInsensitive) == 0)
    {
        emitFailed(tr("Invalid file name: %1").arg(file_name));
        return;
    }

    const std::optional<Metadata::ModStruct> existing =
        m_is_indexed ? LocalModUpdateTask::findExisting(mods->indexDir(), m_mod)
                     : std::nullopt;

    if (!mods->canInteract())
    {
        if (!mods->canAdd())
        {
            emitFailed(
                tr("Cannot modify files while the instance is running."));
            return;
        }
        if (mods->hasResourceFile(file_name))
        {
            emitFailed(
                tr("Cannot overwrite '%1' while the instance is running.")
                    .arg(file_name));
            return;
        }
        if (existing)
        {
            emitFailed(
                tr("Cannot replace existing '%1' while the instance is "
                   "running.")
                    .arg(m_mod.name));
            return;
        }
    }

    std::unique_ptr<Net::ChecksumValidator> validator;
    if (!m_mod_version.hash.isEmpty())
    {
        auto validator_res = Net::ChecksumValidator::create(
            m_mod_version.hash_type, m_mod_version.hash);
        if (!validator_res)
        {
            emitFailed(std::move(validator_res).error());
            return;
        }
        validator = std::move(validator_res).value();
    }

    if (m_is_indexed)
    {
        ModPlatform::IndexedPack preview_pack = m_mod;
        if (preview_pack.slug.isEmpty() && existing)
        {
            preview_pack.slug = existing->slug;
        }
        const auto preview =
            Metadata::create(mods->indexDir(), preview_pack, m_mod_version);
        if (!preview)
        {
            emitFailed(preview.error());
            return;
        }
        const QDir index_dir = mods->indexDir();
        const QString& preview_slug = preview.value().slug;
        const QString index_name =
            preview_slug.endsWith(".pw.toml"_L1, Qt::CaseInsensitive)
                ? preview_slug
                : preview_slug + u".pw.toml"_s;
        if (index_dir.exists())
        {
            if (const auto real_name =
                    Packwiz::getRealIndexName(index_dir, index_name, false);
                !real_name)
            {
                emitFailed(real_name.error());
                return;
            }
        }
    }

    const QString target_name =
        isExistingDisabledOnly(mods->dir(), existing)
            ? Resource::withDisabledSuffix(
                  Resource::stripDisabledSuffix(file_name))
            : file_name;

    auto files_net_job = makeUniqueQObjectPtr<NetJob>(u"ModDownload"_s,
                                                      LAUNCHER_SERVICES->network());
    files_net_job->setStatusSubject(tr("Downloading mod"));

    auto download = Net::Request::makeFile(
        QUrl(m_mod_version.downloadUrl),
        mods->dir().absoluteFilePath(target_name));
    if (m_mod_version.fileSize > 0)
    {
        download->setExpectedSize(m_mod_version.fileSize);
    }
    if (validator)
    {
        download->addValidator(std::move(validator));
    }
    m_download = download.get();
    files_net_job->addNetAction(std::move(download));
    addTask(std::move(files_net_job));

    if (m_is_indexed)
    {
        auto update_task = makeUniqueQObjectPtr<LocalModUpdateTask>(
            mods->indexDir(), m_mod, m_mod_version);
        connect(update_task.get(), &LocalModUpdateTask::hasOldMod, this,
                &ModDownloadTask::hasOldMod);
        connect(update_task.get(), &Task::succeeded, this,
                &ModDownloadTask::downloadSucceeded);
        addTask(std::move(update_task));
    }

    SequentialTask::executeTask();
}

void ModDownloadTask::downloadSucceeded()
{
    if (!mods->canInteract())
    {
        return;
    }
    const QString old_base = Resource::stripDisabledSuffix(m_old_mod_filename);
    const QString new_base =
        Resource::stripDisabledSuffix(m_mod_version.fileName);
    if (!m_old_mod_name.isEmpty() && old_base != new_base)
    {
        if (!mods->uninstallResource(m_old_mod_filename, true) &&
            FS::isSafeFileName(old_base))
        {
            QFile::remove(mods->dir().absoluteFilePath(old_base));
            QFile::remove(mods->dir().absoluteFilePath(
                Resource::withDisabledSuffix(old_base)));
        }
    }
}

// This indirection is done so that we don't delete a mod before being sure it
// was downloaded successfully!
void ModDownloadTask::hasOldMod(QString name, QString filename)
{
    m_old_mod_name = std::move(name);
    m_old_mod_filename = std::move(filename);
}

#include "moc_ModDownloadTask.cpp"
