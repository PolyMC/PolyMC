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

#include <QCryptographicHash>
#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QRandomGenerator>

#include <optional>
#include <utility>

#include "Application.h"
#include "FileSystem.h"
#include "Logging.h"
#include "minecraft/mod/MetadataHandler.h"
#include "minecraft/mod/Resource.h"
#include "minecraft/mod/tasks/LocalModUpdateTask.h"
#include "net/ChecksumValidator.h"
#include "net/Request.h"

using namespace Qt::StringLiterals;

namespace
{
struct ExistingModFile
{
    QString file_name;
    QString file_path;
    bool preserve_disabled = false;
};

ExistingModFile findExistingModFile(
    const QDir& dir, const std::optional<Metadata::ModStruct>& old_metadata)
{
    ExistingModFile info;
    if (!old_metadata.has_value())
    {
        return info;
    }

    const QString old_base =
        Resource::stripDisabledSuffix(old_metadata->filename);
    if (old_base.isEmpty() || !FS::isSafeFileName(old_base))
    {
        return info;
    }

    const QString enabled_path = dir.absoluteFilePath(old_base);
    const QString disabled_name = Resource::withDisabledSuffix(old_base);
    const QString disabled_path = dir.absoluteFilePath(disabled_name);
    const bool has_enabled = QFileInfo::exists(enabled_path);
    const bool has_disabled = QFileInfo::exists(disabled_path);

    if (!has_enabled && has_disabled)
    {
        info.preserve_disabled = true;
        info.file_name = disabled_name;
        info.file_path = disabled_path;
    }
    else if (has_enabled)
    {
        info.file_name = old_base;
        info.file_path = enabled_path;
    }
    return info;
}

Result<> checkFolderAccess(const ResourceFolderModel& model,
                           const QString& file_name, const QString& mod_name,
                           bool has_existing_metadata)
{
    if (model.canInteract())
    {
        return {};
    }
    if (!model.canAdd())
    {
        return Unexpected(ModDownloadTask::tr(
            "Cannot modify files while the instance is running."));
    }
    if (model.hasResourceFile(file_name))
    {
        return Unexpected(
            ModDownloadTask::tr(
                "Cannot overwrite '%1' while the instance is running.")
                .arg(file_name));
    }
    if (has_existing_metadata)
    {
        return Unexpected(
            ModDownloadTask::tr(
                "Cannot replace existing '%1' while the instance is running.")
                .arg(mod_name));
    }
    return {};
}

void restoreBackupOrRemove(const QString& backup_path,
                           const QString& target_path)
{
    if (!backup_path.isEmpty())
    {
        if (!FS::replaceFile(backup_path, target_path))
        {
            qCCritical(lcLauncher) << "Failed to restore backup" << backup_path
                                   << "to" << target_path;
        }
    }
    else
    {
        QFile::remove(target_path);
    }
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

ModDownloadTask::ModDownloadTask(
    const ModPlatform::IndexedPack& mod,
    const ModPlatform::IndexedVersion& version, ResourceFolderModel* mods,
    bool indexed, QNetworkAccessManager* network)
    : m_mod(mod),
      m_mod_version(version),
      mods(mods),
      m_network(network),
      m_is_indexed(indexed && mods != nullptr && mods->isIndexed())
{
    if (m_mod_version.fileSize > 0)
    {
        setExpectedSize(m_mod_version.fileSize);
    }
    setStatusSubject(tr("Downloading mod"));
}

ModDownloadTask::~ModDownloadTask()
{
    cleanupStagedFile();
}

bool ModDownloadTask::wasCacheHit() const
{
    return m_download && m_download->wasCacheHit();
}

bool ModDownloadTask::abort()
{
    const bool result = SequentialTask::abort();
    cleanupStagedFile();
    return result;
}

void ModDownloadTask::cleanupStagedFile()
{
    if (!m_staged_path.isEmpty())
    {
        QFile::remove(m_staged_path);
        m_staged_path.clear();
    }
}

void ModDownloadTask::executeTask()
{
    cleanupStagedFile();
    m_download = nullptr;
    m_queue.clear();

    if (mods == nullptr)
    {
        emitFailed(tr("Target resource folder is unavailable."));
        return;
    }

    const auto& file_name = getFilename();
    if (!FS::isSafeFileName(file_name))
    {
        emitFailed(tr("Invalid file name: %1").arg(file_name));
        return;
    }

    const auto existing_metadata =
        m_is_indexed ? LocalModUpdateTask::findExisting(mods->indexDir(), m_mod)
                     : std::nullopt;

    if (const auto access = checkFolderAccess(*mods, file_name, m_mod.name,
                                              existing_metadata.has_value());
        !access)
    {
        emitFailed(access.error());
        return;
    }

    if (m_is_indexed)
    {
        // Validate metadata fields read-only before starting the download so
        // invalid metadata fails fast without creating .index or writing files.
        ModPlatform::IndexedPack preview_mod = m_mod;
        if (preview_mod.slug.isEmpty() && existing_metadata.has_value())
        {
            preview_mod.slug = existing_metadata->slug;
        }
        const auto preview =
            Metadata::create(mods->indexDir(), preview_mod, m_mod_version);
        if (!preview)
        {
            emitFailed(preview.error());
            return;
        }
        const QString preview_index_name =
            preview.value().slug.endsWith(".pw.toml"_L1, Qt::CaseInsensitive)
                ? preview.value().slug
                : preview.value().slug + u".pw.toml"_s;
        if (!FS::isSafeFileName(preview_index_name))
        {
            emitFailed(u"Refusing unsafe Packwiz index filename: "_s +
                       preview_index_name);
            return;
        }
    }

    const quint64 token = QRandomGenerator::global()->generate64();
    m_staged_path = mods->dir().absoluteFilePath(
        u".polymc-dl-%1.tmp"_s.arg(token, 16, 16, u'0'));

    QNetworkAccessManager* net = m_network;
    if (net == nullptr)
    {
        if (auto* app = qobject_cast<Application*>(QCoreApplication::instance()))
        {
            net = app->network();
        }
    }
    auto files_net_job = makeUniqueQObjectPtr<NetJob>(u"ModDownload"_s, net);
    files_net_job->setStatusSubject(tr("Downloading mod"));

    auto download = Net::Request::makeFile(QUrl(m_mod_version.downloadUrl),
                                           m_staged_path);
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

    // Task::start() transitions m_state to Running before executeTask(), so
    // enqueue directly before SequentialTask::executeTask() initializes the run.
    Task* const raw_job = files_net_job.release();
    raw_job->setParent(this);
    m_queue.append(raw_job);
    SequentialTask::executeTask();
}

void ModDownloadTask::startNext()
{
    if (m_aborted)
    {
        cleanupStagedFile();
        return;
    }

    if (m_last_failed != nullptr)
    {
        cleanupStagedFile();
        const QString reason = m_last_failed->failReason();
        emitFailed(reason.isEmpty() ? tr("One of the tasks failed!") : reason);
        return;
    }

    if (m_queue.isEmpty() && m_doing.isEmpty() && isRunning())
    {
        if (const auto res = commitDownload(); !res)
        {
            cleanupStagedFile();
            emitFailed(res.error());
            return;
        }
    }

    SequentialTask::startNext();
}

Result<> ModDownloadTask::commitDownload()
{
    if (m_staged_path.isEmpty() || !QFileInfo::exists(m_staged_path))
    {
        return Unexpected(
            tr("Downloaded file '%1' is missing.").arg(getFilename()));
    }

    const QString& file_name = getFilename();
    const QDir dir = mods->dir();
    const QDir index_dir = mods->indexDir();

    const auto old_metadata =
        m_is_indexed ? LocalModUpdateTask::findExisting(index_dir, m_mod)
                     : std::nullopt;

    PTRY(checkFolderAccess(*mods, file_name, m_mod.name,
                           old_metadata.has_value()));

    const ExistingModFile old_file = findExistingModFile(dir, old_metadata);
    const QString target_name = old_file.preserve_disabled
                                    ? Resource::withDisabledSuffix(file_name)
                                    : file_name;
    const QString target_path = dir.absoluteFilePath(target_name);

    if (QFileInfo(target_path).isDir())
    {
        return Unexpected(
            tr("Cannot overwrite existing directory '%1'.").arg(target_name));
    }

    const bool created_index_dir = m_is_indexed && !index_dir.exists();
    if (m_is_indexed && !FS::ensureFolderPathExists(index_dir.path()))
    {
        return Unexpected(
            tr("Unable to create index for mod %1!").arg(m_mod.name));
    }

    const bool target_existed = QFileInfo::exists(target_path);
    const QFile::Permissions old_permissions =
        target_existed ? QFile::permissions(target_path) : QFile::Permissions();

    QString backup_path;
    if (target_existed && m_is_indexed)
    {
        const quint64 bak_token = QRandomGenerator::global()->generate64();
        backup_path = dir.absoluteFilePath(
            u".polymc-bak-%1.tmp"_s.arg(bak_token, 16, 16, u'0'));
        if (!FS::replaceFile(target_path, backup_path))
        {
            if (created_index_dir)
            {
                QDir().rmdir(index_dir.path());
            }
            return Unexpected(
                tr("Failed to back up existing file '%1'.").arg(target_name));
        }
    }

    if (!FS::replaceFile(m_staged_path, target_path))
    {
        if (!backup_path.isEmpty())
        {
            restoreBackupOrRemove(backup_path, target_path);
        }
        if (created_index_dir)
        {
            QDir().rmdir(index_dir.path());
        }
        return Unexpected(
            tr("Failed to install downloaded file '%1'.").arg(target_name));
    }
    m_staged_path.clear();

    if (target_existed)
    {
        QFile::setPermissions(target_path, old_permissions);
    }

    if (m_is_indexed)
    {
        LocalModUpdateTask update_task(index_dir, m_mod, m_mod_version);
        update_task.start();
        if (!update_task.wasSuccessful())
        {
            restoreBackupOrRemove(backup_path, target_path);
            if (created_index_dir)
            {
                QDir().rmdir(index_dir.path());
            }
            return Unexpected(update_task.failReason());
        }
    }

    if (!backup_path.isEmpty())
    {
        QFile::remove(backup_path);
    }

    if (mods->canInteract() && !old_file.file_path.isEmpty() &&
        QFileInfo::exists(old_file.file_path) &&
        QFileInfo(old_file.file_path) != QFileInfo(target_path))
    {
        if (!mods->uninstallResource(old_file.file_name, true) &&
            QFileInfo::exists(old_file.file_path))
        {
            if (!FS::deletePath(old_file.file_path))
            {
                qCWarning(lcLauncher)
                    << "Failed to remove superseded resource file:"
                    << old_file.file_path;
            }
            else
            {
                mods->update();
            }
        }
    }

    return {};
}

#include "moc_ModDownloadTask.cpp"
