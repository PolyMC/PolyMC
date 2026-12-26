// SPDX-License-Identifier: GPL-3.0-only
/*
 *  PolyMC - Minecraft Launcher
 *  Copyright (C) 2022 flowln <flowlnlnln@gmail.com>
 *  Copyright (c) 2022 Jamie Mansfield <jmansfield@cadixdev.org>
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
 *      Copyright 2020-2021 Jamie Mansfield <jmansfield@cadixdev.org>
 *      Copyright 2020-2021 Petr Mrazek <peterix@gmail.com>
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

#include "FTBPackInstallTask.h"
#include "Logging.h"

#include "FileSystem.h"
#include "Json.h"
#include "minecraft/MinecraftInstance.h"
#include "minecraft/PackProfile.h"
#include "modplatform/flame/PackManifest.h"
#include "net/ChecksumValidator.h"
#include "net/Download.h"
#include "settings/INISettingsObject.h"

#include "Application.h"
#include "BuildConfig.h"
#include "ui/dialogs/BlockedModsDialog.h"

#include <QCryptographicHash>
#include <QDebug>
#include <QDialog>
#include <QDir>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonParseError>
#include <QPointer>
#include <QStringList>
#include <QThreadPool>
#include <QUrl>
#include <QtConcurrentRun>

#include <memory>
#include <utility>

using namespace Qt::StringLiterals;

namespace FTB
{

namespace
{

bool copyFilesWorker(QMap<QString, QString> filesToCopy,
                     std::shared_ptr<TransferProgress> progress)
{
    if (progress)
    {
        int64_t total_bytes = 0;
        for (auto iter = filesToCopy.constBegin();
             iter != filesToCopy.constEnd(); ++iter)
        {
            const qint64 size = QFileInfo(iter.value()).size();
            if (size > 0)
            {
                total_bytes += size;
            }
        }
        progress->total_items.store(filesToCopy.size(),
                                    std::memory_order_relaxed);
        progress->total_bytes.store(total_bytes, std::memory_order_relaxed);
    }

    for (auto iter = filesToCopy.constBegin(); iter != filesToCopy.constEnd();
         ++iter)
    {
        const auto& to = iter.key();
        const auto& from = iter.value();
        FS::copy fileCopyOperation(from, to);
        if (!fileCopyOperation.run())
        {
            qCWarning(lcModPlatform) << "Failed to copy" << from << "to" << to;
            return false;
        }
        if (progress)
        {
            const qint64 bytes = QFileInfo(to).size();
            progress->addProgress(1, bytes > 0 ? bytes : 0);
        }
    }
    return true;
}

}  // namespace

PackInstallTask::PackInstallTask(const Modpack& pack, QString version,
                                 QWidget* parent)
    : m_pack(pack),
      m_version_name(std::move(version)),
      m_progress_reporter(this, this),
      m_parent(parent)
{
}

PackInstallTask::~PackInstallTask()
{
    m_progress_reporter.stop();
    disconnect(&m_copy_future_watcher, nullptr, this, nullptr);
    if (m_copy_future.isRunning())
    {
        m_copy_future.waitForFinished();
    }
}

bool PackInstallTask::abort()
{
    bool aborted = true;

    if (m_net_job)
    {
        aborted &= m_net_job->abort();
    }
    if (m_mod_id_resolver_task)
    {
        aborted &= m_mod_id_resolver_task->abort();
    }

    if (aborted)
    {
        emitAborted();
    }

    return aborted;
}

void PackInstallTask::executeTask()
{
    setStatus(tr("Getting pack manifest"));
    setProgressFormat(QString());
    setProgress(0, 0);

    // Find pack version
    auto version_it = m_pack.versions.constBegin();
    while (version_it != m_pack.versions.constEnd() &&
           version_it->name != m_version_name)
    {
        ++version_it;
    }

    if (version_it == m_pack.versions.constEnd())
    {
        emitFailed(tr("Failed to find pack version %1").arg(m_version_name));
        return;
    }

    auto version = *version_it;

    auto* netJob = new NetJob(u"FTB::VersionFetch"_s, APPLICATION->network());

    auto searchUrl = QString(BuildConfig.FTB_API_BASE_URL + u"/modpack/%1/%2"_s)
                         .arg(m_pack.id)
                         .arg(version.id);
    netJob->addNetAction(
        Net::Download::makeByteArray(QUrl(searchUrl), &m_response));

    QObject::connect(netJob, &NetJob::succeeded, this,
                     &PackInstallTask::onManifestDownloadSucceeded);
    QObject::connect(netJob, &NetJob::failed, this,
                     &PackInstallTask::onManifestDownloadFailed);
    QObject::connect(netJob, &NetJob::progress, this,
                     &PackInstallTask::setProgress);
    QObject::connect(netJob, &NetJob::progressFormat, this,
                     &PackInstallTask::setProgressFormat);
    QObject::connect(netJob, &NetJob::details, this, &Task::details);

    m_net_job.reset(netJob);

    netJob->start();
}

void PackInstallTask::onManifestDownloadSucceeded()
{
    m_net_job.reset();

    QJsonParseError parse_error{};
    QJsonDocument doc = QJsonDocument::fromJson(m_response, &parse_error);
    if (parse_error.error != QJsonParseError::NoError)
    {
        qCWarning(lcModPlatform) << "Error while parsing JSON response from FTB at "
                   << parse_error.offset
                   << " reason: " << parse_error.errorString();
        qCWarning(lcModPlatform) << m_response;
        emitFailed(parse_error.errorString());
        return;
    }

    FTB::Version version;
    try
    {
        auto obj = Json::requireObject(doc);
        FTB::loadVersion(version, obj);
    }
    catch (const JSONValidationError& e)
    {
        emitFailed(tr("Could not understand pack manifest:\n") + e.cause());
        return;
    }

    m_version = version;

    resolveMods();
}

void PackInstallTask::resolveMods()
{
    setStatus(tr("Resolving mods"));
    setProgressFormat(QString());
    setProgress(0, 0);
    Q_EMIT details(QString());

    m_file_id_map.clear();

    Flame::Manifest manifest;
    for (auto const& file : std::as_const(m_version.files))
    {
        if (!file.serverOnly && file.url.isEmpty())
        {
            if (file.curseforge.file_id <= 0)
            {
                emitFailed(tr("Invalid manifest: There's no information "
                              "available to download the file '%1'!")
                               .arg(file.name));
                return;
            }

            Flame::File flame_file;
            flame_file.projectId = file.curseforge.project_id;
            flame_file.fileId = file.curseforge.file_id;
            flame_file.hash = file.sha1;

            manifest.files.insert(flame_file.fileId, flame_file);
            m_file_id_map.append(flame_file.fileId);
        }
        else
        {
            m_file_id_map.append(-1);
        }
    }

    // don't try to resolve mods if there aren't any curseforge IDs
    if (manifest.files.isEmpty())
    {
        downloadPack();
        return;
    }

    m_mod_id_resolver_task.reset(
        new Flame::FileResolvingTask(APPLICATION->network(), manifest));

    connect(m_mod_id_resolver_task.get(), &Flame::FileResolvingTask::succeeded,
            this, &PackInstallTask::onResolveModsSucceeded);
    connect(m_mod_id_resolver_task.get(), &Flame::FileResolvingTask::failed,
            this, &PackInstallTask::onResolveModsFailed);
    connect(m_mod_id_resolver_task.get(), &Flame::FileResolvingTask::progress,
            this, &PackInstallTask::setProgress);
    connect(m_mod_id_resolver_task.get(),
            &Flame::FileResolvingTask::progressFormat, this,
            &PackInstallTask::setProgressFormat);
    connect(m_mod_id_resolver_task.get(), &Flame::FileResolvingTask::status,
            this, &PackInstallTask::setStatus);
    connect(m_mod_id_resolver_task.get(), &Flame::FileResolvingTask::details,
            this, &Task::details);

    m_mod_id_resolver_task->start();
}

void PackInstallTask::onResolveModsSucceeded()
{
    m_abortable = false;

    QString text;
    QList<QUrl> urls;
    auto anyBlocked = false;

    Flame::Manifest results = m_mod_id_resolver_task->getResults();
    for (int index = 0; index < m_file_id_map.size(); index++)
    {
        auto const file_id = m_file_id_map.at(index);
        if (file_id < 0)
        {
            continue;
        }

        Flame::File results_file = results.files[file_id];
        VersionFile& local_file = m_version.files[index];

        // First check for blocked mods
        if (!results_file.resolved || results_file.url.isEmpty())
        {
            QString type(local_file.type);
            if (!type.isEmpty())
            {
                type[0] = type[0].toUpper();
            }
            text +=
                u"%1: %2 - <a href=\"%3\">%3</a><br/>"_s
                    .arg(type.toHtmlEscaped(), local_file.name.toHtmlEscaped(),
                         results_file.websiteUrl.toHtmlEscaped());
            urls.append(QUrl(results_file.websiteUrl));
            anyBlocked = true;
        }
        else
        {
            local_file.url = results_file.url.toString();
        }
    }

    m_mod_id_resolver_task.reset();

    if (anyBlocked)
    {
        qCDebug(lcModPlatform) << "Blocked files found, displaying file list";

        QPointer<PackInstallTask> self(this);
        QPointer<BlockedModsDialog> message_dialog = new BlockedModsDialog(
            m_parent, tr("Blocked files found"),
            tr("The following files are not available for download in third "
               "party launchers.<br/>"
               "You will need to manually download them and add them to the "
               "instance."),
            text, urls);

        auto result = message_dialog->exec();
        delete message_dialog;
        if (!self)
        {
            return;
        }

        if (result == QDialog::Accepted)
        {
            downloadPack();
        }
        else
        {
            abort();
        }
    }
    else
    {
        downloadPack();
    }
}

void PackInstallTask::downloadPack()
{
    auto* jobPtr = new NetJob(tr("Mod download"), APPLICATION->network());
    jobPtr->setStatusSubject(tr("Downloading"), tr("mod"), tr("mods"));
    for (auto const& file : std::as_const(m_version.files))
    {
        if (file.serverOnly || file.url.isEmpty())
        {
            continue;
        }

        QFileInfo file_info(file.name);
        QString cacheName = file_info.completeBaseName() + u"-"_s + file.sha1 +
                            u"."_s + file_info.suffix();
        if (!FS::isSafeFileName(cacheName))
        {
            cacheName = FS::removeInvalidFilenameChars(cacheName);
        }

        auto entry =
            APPLICATION->metacache()->resolveEntry(u"FTBPacks"_s, cacheName);
        if (file.sha1.isEmpty())
        {
            entry->setStale(true);
        }

        const QString minecraft_dir =
            FS::pathCombine(m_stagingPath, u"minecraft"_s);
        const auto resolved =
            (file.path.isEmpty() || FS::isSafeRelativePath(file.path)) &&
                    FS::isSafeRelativePath(file.name)
                ? FS::resolvePathInside(minecraft_dir,
                                        FS::pathCombine(file.path, file.name))
                : std::nullopt;
        if (!resolved)
        {
            delete jobPtr;
            emitFailed(
                tr("File %1 tries to place itself outside of the instance")
                    .arg(file.name));
            return;
        }
        const QString path = *resolved;

        if (m_files_to_copy.contains(path))
        {
            qCWarning(lcModPlatform) << "Ignoring" << file.url
                       << "as a file of that path is already downloading.";
            continue;
        }

        qCDebug(lcModPlatform) << "Will download" << file.url << "to" << path;
        m_files_to_copy[path] = entry->getFullPath();

        auto dl = Net::Download::makeCached(QUrl(file.url), entry);
        if (file.size > 0)
        {
            dl->setExpectedSize(file.size);
        }
        if (!file.sha1.isEmpty())
        {
            auto rawSha1 = QByteArray::fromHex(file.sha1.toLatin1());
            dl->addValidator(
                new Net::ChecksumValidator(QCryptographicHash::Sha1, rawSha1));
        }

        jobPtr->addNetAction(std::move(dl));
    }

    connect(jobPtr, &NetJob::succeeded, this,
            &PackInstallTask::onModDownloadSucceeded);
    connect(jobPtr, &NetJob::failed, this,
            &PackInstallTask::onModDownloadFailed);
    connect(jobPtr, &NetJob::status, this, &PackInstallTask::setStatus);
    connect(jobPtr, &NetJob::progress, this, &PackInstallTask::setProgress);
    connect(jobPtr, &NetJob::progressFormat, this,
            &PackInstallTask::setProgressFormat);
    connect(jobPtr, &NetJob::details, this, &Task::details);

    m_net_job.reset(jobPtr);
    jobPtr->start();

    m_abortable = true;
}

void PackInstallTask::onModDownloadSucceeded()
{
    m_net_job.reset();
    install();
}

void PackInstallTask::install()
{
    setStatus(tr("Copying modpack files"));
    setProgressFormat(QString());
    setProgress(0, 0);
    Q_EMIT details(QString());

    m_abortable = false;

    if (m_files_to_copy.isEmpty())
    {
        finishInstall();
        return;
    }

    auto progress = std::make_shared<TransferProgress>();
    m_progress_reporter.start(progress, tr("Copying modpack files"));

    m_copy_future =
        QtConcurrent::run(QThreadPool::globalInstance(), copyFilesWorker,
                          m_files_to_copy, std::move(progress));
    connect(&m_copy_future_watcher, &QFutureWatcher<bool>::finished, this,
            &PackInstallTask::onFilesCopied);
    m_copy_future_watcher.setFuture(m_copy_future);
}

void PackInstallTask::onFilesCopied()
{
    m_progress_reporter.stop();
    disconnect(&m_copy_future_watcher, nullptr, this, nullptr);
    if (!m_copy_future.result())
    {
        emitFailed(tr("Failed to copy files"));
        return;
    }

    finishInstall();
}

void PackInstallTask::finishInstall()
{
    setStatus(tr("Installing modpack"));
    setProgressFormat(QString());
    Q_EMIT details(QString());

    auto instanceConfigPath = FS::pathCombine(m_stagingPath, u"instance.cfg"_s);
    auto instanceSettings =
        std::make_shared<INISettingsObject>(instanceConfigPath);
    instanceSettings->suspendSave();

    MinecraftInstance instance(m_globalSettings, instanceSettings,
                               m_stagingPath);
    auto components = instance.getPackProfile();
    components->buildingFromScratch();

    for (const auto& target : std::as_const(m_version.targets))
    {
        if (target.type == "game"_L1 && target.name == "minecraft"_L1)
        {
            components->setComponentVersion(u"net.minecraft"_s, target.version,
                                            true);
            break;
        }
    }

    for (const auto& target : std::as_const(m_version.targets))
    {
        if (target.type != "modloader"_L1)
        {
            continue;
        }

        if (target.name == "forge"_L1)
        {
            components->setComponentVersion(u"net.minecraftforge"_s,
                                            target.version);
        }
        else if (target.name == "fabric"_L1)
        {
            components->setComponentVersion(u"net.fabricmc.fabric-loader"_s,
                                            target.version);
        }
        else if (target.name == "neoforge"_L1)
        {
            components->setComponentVersion(u"net.neoforged.neoforge"_s,
                                            target.version);
        }
    }

    // install any jar mods
    QDir jarModsDir(FS::pathCombine(m_stagingPath, u"minecraft"_s, u"jarmods"_s));
    if (jarModsDir.exists())
    {
        QStringList jarMods;

        for (const auto& info :
             jarModsDir.entryInfoList(QDir::NoDotAndDotDot | QDir::Files))
        {
            jarMods.push_back(info.absoluteFilePath());
        }

        components->installJarMods(jarMods);
    }

    components->saveNow();

    instance.setName(name());
    instance.setIconKey(m_instIcon);
    instance.setManagedPack(u"ftb"_s, QString::number(m_pack.id), m_pack.name,
                            QString::number(m_version.id), m_version.name);
    instanceSettings->resumeSave();

    emitSucceeded();
}

void PackInstallTask::onManifestDownloadFailed(QString reason)
{
    m_net_job.reset();
    emitFailed(reason);
}
void PackInstallTask::onResolveModsFailed(QString reason)
{
    m_mod_id_resolver_task.reset();
    emitFailed(reason);
}
void PackInstallTask::onModDownloadFailed(QString reason)
{
    m_net_job.reset();
    emitFailed(reason);
}

}  // namespace FTB

#include "moc_FTBPackInstallTask.cpp"
