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

#include "Application.h"
#include "FileSystem.h"
#include "minecraft/mod/MetadataHandler.h"
#include "minecraft/mod/Resource.h"
#include "net/ChecksumValidator.h"
#include "net/Request.h"

#include <QCryptographicHash>
#include <optional>

using namespace Qt::StringLiterals;

namespace
{
bool indexedPackAlreadyInstalled(QDir dir, const ModPlatform::IndexedPack& pack)
{
    Metadata::ModStruct existing;
    const QString slug_file =
        pack.slug.endsWith(".pw.toml"_L1) ? pack.slug : pack.slug + u".pw.toml"_s;
    if (!pack.slug.isEmpty() && FS::isSafeFileName(slug_file) &&
        FS::isPathInside(dir.absolutePath(), dir.absoluteFilePath(slug_file),
                         false) &&
        QFile::exists(dir.absoluteFilePath(slug_file)))
    {
        if (auto res = Metadata::get(dir, pack.slug); res)
        {
            existing = std::move(res).value();
        }
    }
    if (!existing.isValid() || existing.project_id != pack.addonId ||
        existing.provider != pack.provider || existing.api_url != pack.apiUrl)
    {
        const auto found = Metadata::get(dir, pack.addonId);
        if (!found || !found->isValid() || found->project_id != pack.addonId ||
            found->provider != pack.provider || found->api_url != pack.apiUrl)
        {
            return false;
        }
    }
    return true;
}
std::optional<QCryptographicHash::Algorithm> checksumAlgorithmFor(
    QStringView hashtype)
{
    if (hashtype.compare("sha512"_L1, Qt::CaseInsensitive) == 0)
    {
        return QCryptographicHash::Sha512;
    }
    if (hashtype.compare("sha256"_L1, Qt::CaseInsensitive) == 0)
    {
        return QCryptographicHash::Sha256;
    }
    if (hashtype.compare("sha1"_L1, Qt::CaseInsensitive) == 0)
    {
        return QCryptographicHash::Sha1;
    }
    if (hashtype.compare("md5"_L1, Qt::CaseInsensitive) == 0)
    {
        return QCryptographicHash::Md5;
    }
    return std::nullopt;
}
}  // namespace

Result<QString> ModDownloadTask::resolveTargetPath(
    const QDir& target_dir, QStringView file_name) noexcept
{
    if (!FS::isSafeFileName(file_name))
    {
        return Unexpected(tr("Invalid file name: %1").arg(file_name));
    }
    const QString stripped = Resource::stripDisabledSuffix(file_name.toString());
    if (file_name.compare(".index"_L1, Qt::CaseInsensitive) == 0 ||
        stripped.compare(".index"_L1, Qt::CaseInsensitive) == 0)
    {
        return Unexpected(tr("Invalid file name: %1").arg(file_name));
    }

    const QString base = target_dir.absolutePath();
    const QString target = target_dir.absoluteFilePath(file_name.toString());
    if (!FS::isPathInside(base, target, false))
    {
        return Unexpected(
            tr("Target path escapes destination folder: %1").arg(file_name));
    }

    const QFileInfo info(target);
    if (info.isDir() && !info.isSymLink())
    {
        return Unexpected(
            tr("Target path is a directory: %1").arg(file_name));
    }

    return target;
}

ModDownloadTask::ModDownloadTask(
    const ModPlatform::IndexedPack& mod,
    const ModPlatform::IndexedVersion& version, ResourceFolderModel* mods,
    bool indexed)
    : m_mod(mod),
      m_mod_version(version),
      mods(mods),
      m_is_indexed(indexed && mods && mods->isIndexed())
{
    setStatusSubject(tr("Downloading mod"));

    if (!mods)
    {
        return;
    }

    const auto target_res = resolveTargetPath(mods->dir(), getFilename());
    if (!target_res)
    {
        return;
    }

    auto* network = APPLICATION ? APPLICATION->network() : nullptr;
    auto files_net_job =
        makeUniqueQObjectPtr<NetJob>(u"ModDownload"_s, network);
    files_net_job->setStatusSubject(tr("Downloading mod"));

    auto download = Net::Request::makeFile(QUrl(m_mod_version.downloadUrl),
                                           target_res.value());
    if (m_mod_version.fileSize > 0)
    {
        download->setExpectedSize(m_mod_version.fileSize);
        setExpectedSize(m_mod_version.fileSize);
    }
    if (const auto algo = checksumAlgorithmFor(m_mod_version.hash_type);
        algo && !m_mod_version.hash.isEmpty())
    {
        const QByteArray expected =
            QByteArray::fromHex(m_mod_version.hash.toLatin1());
        if (expected.size() == QCryptographicHash::hashLength(*algo))
        {
            download->addValidator(new Net::ChecksumValidator(*algo, expected));
        }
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
}

bool ModDownloadTask::wasCacheHit() const
{
    return m_download && m_download->wasCacheHit();
}

void ModDownloadTask::executeTask()
{
    if (!mods)
    {
        emitFailed(tr("Missing target content folder."));
        return;
    }

    const auto& file_name = getFilename();
    const auto target_res = resolveTargetPath(mods->dir(), file_name);
    if (!target_res)
    {
        emitFailed(target_res.error());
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
        if (mods->hasResourceFile(file_name))
        {
            emitFailed(
                tr("Cannot overwrite '%1' while the instance is running.")
                    .arg(file_name));
            return;
        }
        if (m_is_indexed &&
            indexedPackAlreadyInstalled(mods->indexDir(), m_mod))
        {
            emitFailed(
                tr("Cannot replace existing '%1' while the instance is "
                   "running.")
                    .arg(m_mod.name));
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
    if (!m_old_mod_name.isEmpty() &&
        m_old_mod_filename != m_mod_version.fileName)
    {
        mods->uninstallResource(m_old_mod_filename, true);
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
