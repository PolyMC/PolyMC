// SPDX-License-Identifier: GPL-3.0-only
/*
 *  PolyMC - Minecraft Launcher
 *  Copyright (C) 2022 Sefa Eyeoglu <contact@scrumplex.net>
 *  Copyright (c) 2022 flowln <flowlnlnln@gmail.com>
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

#include "InstanceImportTask.h"
#include "Logging.h"

#include "Application.h"
#include "ArchiveReader.h"
#include "FileSystem.h"
#include "InstanceCreationTask.h"
#include "InstanceList.h"
#include "MMCZip.h"
#include "minecraft/MinecraftInstance.h"
#include "QObjectPtr.h"

#include "net/Request.h"

#include "icons/IconList.h"
#include "icons/IconUtils.h"

#include "modplatform/helpers/OverrideUtils.h"
#include "modplatform/technic/TechnicPackProcessor.h"
#include "modplatform/modrinth/ModrinthInstanceCreationTask.h"
#include "modplatform/flame/FlameInstanceCreationTask.h"

#include "settings/SettingsObject.h"

#include <QDebug>
#include <QDir>
#include <QFile>
#include <QThreadPool>
#include <QtConcurrentRun>

#include <limits>
#include <memory>
#include <utility>

using namespace Qt::StringLiterals;

namespace
{
Result<> extractModpackSubDir(QString archive, QString root, QString target,
                              std::shared_ptr<TransferProgress> progress)
{
    return MMCZip::extractDirToStaging(std::move(archive), std::move(root),
                                       std::move(target), std::move(progress));
}

struct ModpackProbe
{
    bool m_modrinth_found = false;
    bool m_technic_found = false;
    QString m_root_directory;
    QString m_manifest_name;
};

Result<ModpackProbe> probeModpackArchive(const QString& archive)
{
    ModpackProbe result;
    Archive::Reader reader;
    PTRY(reader.open(archive, Archive::ReadMode::ZipOnly));

    int best_depth = std::numeric_limits<int>::max();
    Archive::EntryInfo info;
    while (true)
    {
        PTRY_VAR(const bool has_entry, reader.nextEntry(info));
        if (!has_entry)
        {
            break;
        }

        QString normalized;
        QStringView entry;
        if (info.m_name.contains(u'\\'))
        {
            normalized = info.m_name;
            normalized.replace(u'\\', u'/');
            entry = normalized;
        }
        else
        {
            entry = info.m_name;
        }
        while (entry.startsWith(u'/'))
        {
            entry = entry.sliced(1);
        }

        if (!entry.isEmpty() && !entry.endsWith(u'/'))
        {
            if (entry == "modrinth.index.json"_L1)
            {
                result.m_modrinth_found = true;
            }
            else if (entry == "bin/modpack.jar"_L1 ||
                     entry == "bin/version.json"_L1)
            {
                result.m_technic_found = true;
            }
            else
            {
                const qsizetype slash = entry.lastIndexOf(u'/');
                const QStringView file_view =
                    slash < 0 ? entry : entry.sliced(slash + 1);
                if (file_view == "manifest.json"_L1 ||
                    file_view == "instance.cfg"_L1)
                {
                    const QStringView folder =
                        slash < 0 ? QStringView() : entry.first(slash + 1);
                    const int depth = static_cast<int>(folder.count(u'/'));
                    if (depth < best_depth)
                    {
                        best_depth = depth;
                        result.m_root_directory = folder.toString();
                        result.m_manifest_name = file_view.toString();
                    }
                }
            }
        }

        PTRY(reader.skipEntry());
    }

    return result;
}
}  // namespace

InstanceImportTask::InstanceImportTask(const QUrl& url, QWidget* parent,
                                       bool trusted)
    : m_sourceUrl(url),
      m_progress_reporter(this, this),
      m_parent(parent),
      m_trusted_source(trusted)
{
}

InstanceImportTask::~InstanceImportTask()
{
    m_progress_reporter.stop();
    if (m_creation_task)
    {
        m_creation_task->disconnect(this);
        if (m_creation_task->isRunning())
        {
            m_creation_task->abort();
        }
        delete m_creation_task.release();
    }
    disconnect(&m_extractFutureWatcher, nullptr, this, nullptr);
    if (m_extractFuture.isRunning())
    {
        m_extractFuture.waitForFinished();
    }
}

bool InstanceImportTask::abort()
{
    requestAbort();
    if (m_creation_task && m_creation_task->isRunning())
    {
        return m_creation_task->abort();
    }
    if (!canAbort())
    {
        return false;
    }

    if (m_filesNetJob)
    {
        return m_filesNetJob->abort();
    }
    m_extractFuture.cancel();

    return Task::abort();
}

Result<> InstanceImportTask::applyPreCommitChanges()
{
    if (m_creation_task)
    {
        return m_creation_task->applyPreCommitChanges();
    }
    if (shouldOverride() && !m_pending_files_to_remove.isEmpty())
    {
        return removeScheduledFilesForCommit(m_pending_files_to_remove);
    }
    return {};
}

void InstanceImportTask::applyPostCommitChanges(MinecraftInstance* target)
{
    if (m_creation_task)
    {
        m_creation_task->applyPostCommitChanges(target);
        return;
    }
    if (!target || !m_pending_multimc_metadata)
    {
        return;
    }
    if (m_pending_rename)
    {
        target->setName(name());
    }
    target->setManagedPack(m_managed_multimc.type, m_managed_multimc.id,
                           m_managed_multimc.name, m_managed_multimc.version_id,
                           m_managed_multimc.version_id);
    target->setManagedPackSource(m_managed_multimc.source);
}

void InstanceImportTask::executeTask()
{
    setAbortable(true);

    if (m_sourceUrl.isLocalFile())
    {
        m_archivePath = m_sourceUrl.toLocalFile();
        processZipPack();
    }
    else
    {
        setStatus(tr("Downloading modpack"));
        m_downloadRequired = true;

        const QString path =
            FS::urlToSafeCachePath(m_sourceUrl, QStringLiteral("pack.zip"));

        auto entry = APPLICATION->metacache()->resolveEntry(u"general"_s, path);
        entry->setStale(true);
        m_archivePath = entry->getFullPath();

        m_filesNetJob.reset(new NetJob(u"InstanceImport::ModpackDownload"_s,
                                       APPLICATION->network()));
        m_filesNetJob->setStatusSubject(tr("Downloading modpack"));
        m_filesNetJob->addNetAction(
            Net::Request::makeCached(m_sourceUrl, entry));

        connect(m_filesNetJob.get(), &NetJob::succeeded, this,
                &InstanceImportTask::downloadSucceeded);
        connect(m_filesNetJob.get(), &NetJob::status, this,
                &InstanceImportTask::setStatus);
        connect(m_filesNetJob.get(), &NetJob::progress, this,
                &InstanceImportTask::downloadProgressChanged);
        connect(m_filesNetJob.get(), &NetJob::progressFormat, this,
                &InstanceImportTask::setProgressFormat);
        connect(m_filesNetJob.get(), &NetJob::details, this, &Task::details);
        connect(m_filesNetJob.get(), &NetJob::failed, this,
                &InstanceImportTask::downloadFailed);
        connect(m_filesNetJob.get(), &NetJob::aborted, this,
                &InstanceImportTask::downloadAborted);

        m_filesNetJob->start();
    }
}

void InstanceImportTask::downloadSucceeded()
{
    m_filesNetJob.reset();
    if (isAbortRequested())
    {
        emitAborted();
        return;
    }
    processZipPack();
}

void InstanceImportTask::downloadFailed(QString reason)
{
    bool not_found = false;
    if (m_filesNetJob)
    {
        for (const NetAction* action : m_filesNetJob->getFailedActions())
        {
            if (action &&
                (action->httpStatusCode() == 404 ||
                 action->httpStatusCode() == 410 ||
                 action->networkError() == QNetworkReply::ContentNotFoundError))
            {
                not_found = true;
                break;
            }
        }
    }
    m_filesNetJob.reset();
    if (not_found)
    {
        setNotFoundError(true);
    }
    else
    {
        setNetworkError(true);
    }
    emitFailed(reason);
}

void InstanceImportTask::downloadProgressChanged(qint64 current, qint64 total)
{
    setProgress(current, total);
}

void InstanceImportTask::downloadAborted()
{
    m_filesNetJob.reset();
    emitAborted();
}

void InstanceImportTask::processZipPack()
{
    setStatus(tr("Extracting modpack"));
    QDir extract_dir(m_stagingPath);
    qCDebug(lcLauncher) << "Attempting to create instance from"
                        << m_archivePath;

    QString root;
    if (m_force_technic)
    {
        if (!MMCZip::canOpenArchive(m_archivePath))
        {
            emitFailed(tr("Unable to open supplied modpack zip file."));
            return;
        }
        FS::ensureFolderPathExists(
            FS::pathCombine(extract_dir.path(), u".minecraft"_s));
        extract_dir.cd(u".minecraft"_s);
        m_modpackType = ModpackType::Technic;
    }
    else
    {
        // Stream archive entry names in O(1) memory to detect the modpack
        // format
        const auto probe_res = probeModpackArchive(m_archivePath);
        if (!probe_res)
        {
            emitFailed(tr("Unable to open supplied modpack zip file: %1")
                           .arg(probe_res.error()));
            return;
        }
        const ModpackProbe& probe = probe_res.value();

        // NOTE: Prioritize modpack platforms that aren't searched for
        // recursively. Especially Flame has a very common filename for its
        // manifest, which may appear inside overrides for example
        if (probe.m_modrinth_found)
        {
            qCDebug(lcLauncher) << "Modrinth:" << probe.m_modrinth_found;
            m_modpackType = ModpackType::Modrinth;
        }
        else if (probe.m_technic_found)
        {
            qCDebug(lcLauncher) << "Technic:" << probe.m_technic_found;
            FS::ensureFolderPathExists(
                FS::pathCombine(extract_dir.path(), u".minecraft"_s));
            extract_dir.cd(u".minecraft"_s);
            m_modpackType = ModpackType::Technic;
        }
        else if (probe.m_manifest_name == "manifest.json"_L1)
        {
            qCDebug(lcLauncher) << "Flame:" << probe.m_root_directory;
            root = probe.m_root_directory;
            m_modpackType = ModpackType::Flame;
        }
        else if (probe.m_manifest_name == "instance.cfg"_L1)
        {
            qCDebug(lcLauncher) << "MultiMC:" << probe.m_root_directory;
            root = probe.m_root_directory;
            m_modpackType = ModpackType::MultiMC;
        }
        if (m_modpackType == ModpackType::Unknown)
        {
            emitFailed(
                tr("Archive does not contain a recognized modpack type."));
            return;
        }
    }

    setAbortable(false);
    setProgressFormat(QString());
    setProgress(0, 0);
    Q_EMIT details(QString());

    auto progress = std::make_shared<TransferProgress>();
    m_progress_reporter.start(progress, tr("Extracting modpack"));

    // make sure we extract just the pack
    const QString target_path = extract_dir.absolutePath();
    m_extractFuture = QtConcurrent::run(QThreadPool::globalInstance(),
                                        &extractModpackSubDir, m_archivePath,
                                        root, target_path, std::move(progress));
    connect(&m_extractFutureWatcher, &QFutureWatcherBase::finished, this,
            &InstanceImportTask::extractFinished);
    connect(&m_extractFutureWatcher, &QFutureWatcherBase::canceled, this,
            &InstanceImportTask::extractAborted);
    m_extractFutureWatcher.setFuture(m_extractFuture);
}

void InstanceImportTask::extractFinished()
{
    m_progress_reporter.stop();
    setAbortable(true);
    if (m_extractFuture.isCanceled())
    {
        m_extractFuture = {};
        return;
    }
    const Result<> extracted = m_extractFuture.result();
    m_extractFuture = {};
    if (isAbortRequested())
    {
        emitAborted();
        return;
    }
    if (!extracted)
    {
        emitFailed(
            tr("Failed to extract modpack: %1").arg(extracted.error()));
        return;
    }
    switch (m_modpackType)
    {
        case ModpackType::MultiMC:
            processMultiMC();
            return;
        case ModpackType::Technic:
            processTechnic();
            return;
        case ModpackType::Flame:
            processFlame();
            return;
        case ModpackType::Modrinth:
            processModrinth();
            return;
        case ModpackType::Unknown:
            emitFailed(
                tr("Archive does not contain a recognized modpack type."));
            return;
    }
}

void InstanceImportTask::extractAborted()
{
    m_progress_reporter.stop();
    emitAborted();
}

void InstanceImportTask::onCreationTaskSucceeded()
{
    if (isAbortRequested())
    {
        m_creation_task.reset();
        emitAborted();
        return;
    }
    const bool override_existing =
        m_creation_task ? m_creation_task->shouldOverride() : false;
    const QString target_id =
        m_creation_task ? m_creation_task->targetInstanceId() : QString();
    if (m_creation_task)
    {
        m_creation_task->disconnect(this);
        m_action_required = m_creation_task->actionRequired();
        m_blocked_mods = m_creation_task->blockedMods();
        m_untrusted_mods = m_creation_task->untrustedMods();
    }
    setOverride(override_existing);
    if (!target_id.isEmpty())
    {
        setTargetInstanceId(target_id);
    }
    emitSucceeded();
}

void InstanceImportTask::onCreationTaskFailed(QString reason)
{
    if (m_creation_task)
    {
        m_action_required = m_creation_task->actionRequired();
        m_blocked_mods = m_creation_task->blockedMods();
        m_untrusted_mods = m_creation_task->untrustedMods();
        setNetworkError(m_creation_task->wasNetworkError());
        setNotFoundError(m_creation_task->wasNotFoundError());
        setAuthError(m_creation_task->wasAuthError());
    }
    m_creation_task.reset();
    emitFailed(reason);
}

void InstanceImportTask::onCreationTaskAborted()
{
    if (m_creation_task)
    {
        m_action_required = m_creation_task->actionRequired();
        m_blocked_mods = m_creation_task->blockedMods();
        m_untrusted_mods = m_creation_task->untrustedMods();
    }
    m_creation_task.reset();
    emitAborted();
}

void InstanceImportTask::runCreationTask(InstanceCreationTask* task)
{
    m_creation_task.reset(task);
    Q_EMIT details(QString());

    m_creation_task->setName(*this);
    m_creation_task->setIcon(m_instIcon);
    m_creation_task->setGroup(m_instGroup);
    m_creation_task->setTargetInstanceId(m_target_instance_id);
    m_creation_task->setInstallPolicy(m_install_policy);

    connect(m_creation_task.get(), &Task::succeeded, this,
            &InstanceImportTask::onCreationTaskSucceeded);
    connect(m_creation_task.get(), &Task::failed, this,
            &InstanceImportTask::onCreationTaskFailed);
    connect(m_creation_task.get(), &Task::aborted, this,
            &InstanceImportTask::onCreationTaskAborted);
    connect(m_creation_task.get(), &Task::progress, this,
            &InstanceImportTask::setProgress);
    connect(m_creation_task.get(), &Task::progressFormat, this,
            &InstanceImportTask::setProgressFormat);
    connect(m_creation_task.get(), &Task::status, this,
            &InstanceImportTask::setStatus);
    connect(m_creation_task.get(), &Task::details, this, &Task::details);
    connect(m_creation_task.get(), &Task::abortStatusChanged, this,
            &Task::setAbortable);

    m_creation_task->start();
}

void InstanceImportTask::processFlame()
{
    runCreationTask(new FlameCreationTask(m_stagingPath, m_globalSettings,
                                          m_parent, m_trusted_source,
                                          m_flame_project, m_flame_version_id));
}

void InstanceImportTask::alignStagedGameDir()
{
    if (m_target_instance_id.isEmpty())
    {
        return;
    }
    const auto target =
        APPLICATION->instances()->getInstanceById(m_target_instance_id);
    if (!target)
    {
        return;
    }

    const QString target_game_dir = QFileInfo(target->gameRoot()).fileName();
    if (target_game_dir.isEmpty())
    {
        return;
    }

    const QString expected_path =
        FS::pathCombine(m_stagingPath, target_game_dir);
    if (QFileInfo::exists(expected_path))
    {
        return;
    }

    const QString alternate_dir =
        target_game_dir == ".minecraft"_L1 ? u"minecraft"_s : u".minecraft"_s;
    const QString alternate_path =
        FS::pathCombine(m_stagingPath, alternate_dir);
    if (QFileInfo::exists(alternate_path))
    {
        FS::move(alternate_path, expected_path);
    }
}

void InstanceImportTask::processTechnic()
{
    if (isAbortRequested())
    {
        emitAborted();
        return;
    }
    if (const auto res = Technic::processPack(
            m_globalSettings, name(), m_instIcon, m_stagingPath,
            m_technic_minecraft_version);
        !res)
    {
        emitFailed(res.error());
        return;
    }
    if (!m_target_instance_id.isEmpty())
    {
        if (!APPLICATION->instances()->getInstanceById(m_target_instance_id))
        {
            emitFailed(tr("Target instance no longer exists."));
            return;
        }
        alignStagedGameDir();
        QFile::remove(FS::pathCombine(m_stagingPath, u"instance.cfg"_s));
        setOverride(true);
    }
    emitSucceeded();
}

void InstanceImportTask::processMultiMC()
{
    if (isAbortRequested())
    {
        emitAborted();
        return;
    }
    const bool explicit_target = !m_target_instance_id.isEmpty();
    if (!explicit_target && !m_managed_multimc.type.isEmpty())
    {
        if (auto existing = APPLICATION->instances()->findManagedPackInstance(
                m_managed_multimc.type, m_managed_multimc.id,
                {m_managed_multimc.name, originalName()}))
        {
            const auto action = promptExistingInstanceUpdate(
                m_parent, existing->getManagedPackVersionName());
            if (action == ExistingInstanceAction::Cancel)
            {
                emitAborted();
                return;
            }
            if (action == ExistingInstanceAction::UpdateExisting)
            {
                setTargetInstanceId(existing->id());
            }
        }
    }

    if (!m_target_instance_id.isEmpty())
    {
        const auto target =
            APPLICATION->instances()->getInstanceById(m_target_instance_id);
        if (!target)
        {
            emitFailed(tr("Target instance no longer exists."));
            return;
        }

        alignStagedGameDir();
        QFile::remove(FS::pathCombine(m_stagingPath, u"instance.cfg"_s));

        if (!m_managed_multimc.type.isEmpty())
        {
            const QString manifest_dir =
                FS::pathCombine(m_stagingPath, m_managed_multimc.type);
            Override::createOverrides(u"pack-files"_s, manifest_dir,
                                      m_stagingPath);

            const QStringList old_files = Override::readOverrides(
                u"pack-files"_s, FS::pathCombine(target->instanceRoot(),
                                                 m_managed_multimc.type));
            m_pending_files_to_remove.clear();
            for (const QString& entry : old_files)
            {
                if (entry == "instance.cfg"_L1 || entry == "mmc-pack.json"_L1)
                {
                    continue;
                }
                InstanceTask::schedulePackFileRemoval(
                    target->instanceRoot(), entry, m_pending_files_to_remove,
                    target->gameRoot());
            }

            const QString old_version = target->getManagedPackVersionName();
            m_pending_rename = false;
            if (!m_install_policy.isHeadless() && !explicit_target &&
                !old_version.isEmpty() && target->name().contains(old_version))
            {
                QPointer<InstanceImportTask> self(this);
                const auto change =
                    askForChangingInstanceName(m_parent, target->name(), name());
                if (!self || !isRunning())
                {
                    return;
                }
                if (isAbortRequested())
                {
                    emitAborted();
                    return;
                }
                if (change == InstanceNameChange::ShouldChange)
                {
                    m_pending_rename = true;
                }
            }
            m_pending_multimc_metadata = true;
        }

        setOverride(true);
        emitSucceeded();
        return;
    }

    const QString config_path =
        FS::pathCombine(m_stagingPath, u"instance.cfg"_s);
    const auto instance_settings =
        std::make_shared<SettingsObject>(config_path);

    MinecraftInstance instance(m_globalSettings, instance_settings,
                               m_stagingPath, false);

    // reset time played on import... because packs.
    instance.resetTimePlayed();

    // set a new nice name
    instance.setName(name());

    // if the icon was specified by user, use that. otherwise pull icon from the
    // pack
    if (m_instIcon != "default"_L1)
    {
        instance.setIconKey(m_instIcon);
    }
    else
    {
        m_instIcon = instance.iconKey();

        const QString import_icon_path =
            IconUtils::findBestIconIn(instance.instanceRoot(), m_instIcon);
        if (QFile::exists(import_icon_path))
        {
            // import icon
            auto* icon_list = APPLICATION->icons();
            if (icon_list->iconFileExists(m_instIcon))
            {
                icon_list->deleteIcon(m_instIcon);
            }
            icon_list->installIcons({import_icon_path});
        }
    }

    if (!m_managed_multimc.type.isEmpty())
    {
        const QString manifest_dir =
            FS::pathCombine(m_stagingPath, m_managed_multimc.type);
        Override::createOverrides(u"pack-files"_s, manifest_dir, m_stagingPath);
        instance.setManagedPack(m_managed_multimc.type, m_managed_multimc.id,
                                m_managed_multimc.name,
                                m_managed_multimc.version_id,
                                m_managed_multimc.version_id);
        instance.setManagedPackSource(m_managed_multimc.source);
        instance.saveNow();
    }
    emitSucceeded();
}

void InstanceImportTask::processModrinth()
{
    runCreationTask(new ModrinthCreationTask(
        m_stagingPath, m_globalSettings, m_parent, m_sourceUrl.toString(),
        m_modrinth_source, m_modrinth_project, m_trusted_source,
        m_modrinth_version_id));
}

#include "moc_InstanceImportTask.cpp"
