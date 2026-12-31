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

#include "PackInstallTask.h"
#include "Logging.h"

#include <QtConcurrentRun>
#include <QThreadPool>
#include <QDir>
#include <QFile>
#include <QJsonDocument>
#include <QJsonArray>
#include <QJsonObject>
#include <QJsonValue>
#include <QDebug>

#include <memory>
#include <utility>

#include "MMCZip.h"
#include "FileSystem.h"
#include "net/Request.h"
#include "settings/SettingsObject.h"
#include "minecraft/MinecraftInstance.h"
#include "minecraft/PackProfile.h"
#include "minecraft/GradleSpecifier.h"

#include "BuildConfig.h"
#include "Application.h"

using namespace Qt::StringLiterals;

namespace LegacyFTB
{

namespace
{
Result<> extractLegacyPackWorker(QString archive, QString target,
                                 std::shared_ptr<TransferProgress> progress)
{
    return MMCZip::extractDirToStaging(std::move(archive), std::move(target),
                                       std::move(progress));
}
}  // namespace

PackInstallTask::PackInstallTask(QNetworkAccessManager* network,
                                 const Modpack& pack, QString version)
    : m_network(network),
      m_progress_reporter(this, this),
      m_pack(pack),
      m_version(std::move(version))
{
}

PackInstallTask::~PackInstallTask()
{
    m_progress_reporter.stop();
    disconnect(&m_extractFutureWatcher, nullptr, this, nullptr);
    if (m_extractFuture.isRunning())
    {
        m_extractFuture.waitForFinished();
    }
}

void PackInstallTask::executeTask()
{
    downloadPack();
}

void PackInstallTask::downloadPack()
{
    setStatus(tr("Downloading modpack"));

    const QString pack_offset =
        u"%1/%2/%3"_s
            .arg(m_pack.dir, m_version.replace(u"."_s, u"_"_s), m_pack.file);
    auto entry =
        APPLICATION->metacache()->resolveEntry(u"FTBPacks"_s, pack_offset);
    netJobContainer.reset(
        new NetJob(u"LegacyFTB::PackDownload"_s, m_network));
    netJobContainer->setStatusSubject(tr("Downloading modpack"));

    entry->setStale(true);
    QString url;
    if (m_pack.type == PackType::Private)
    {
        url = QString(BuildConfig.LEGACY_FTB_CDN_BASE_URL + u"privatepacks/%1"_s)
                  .arg(pack_offset);
    }
    else
    {
        url = QString(BuildConfig.LEGACY_FTB_CDN_BASE_URL + u"modpacks/%1"_s)
                  .arg(pack_offset);
    }
    auto download = Net::Request::makeCached(QUrl(url), entry);
    netJobContainer->addNetAction(std::move(download));
    archivePath = entry->getFullPath();

    connect(netJobContainer.get(), &NetJob::succeeded, this,
            &PackInstallTask::onDownloadSucceeded);
    connect(netJobContainer.get(), &NetJob::failed, this,
            &PackInstallTask::onDownloadFailed);
    connect(netJobContainer.get(), &NetJob::status, this, &Task::setStatus);
    connect(netJobContainer.get(), &NetJob::progress, this,
            &PackInstallTask::onDownloadProgress);
    connect(netJobContainer.get(), &NetJob::progressFormat, this,
            &Task::setProgressFormat);
    connect(netJobContainer.get(), &NetJob::details, this, &Task::details);
    connect(netJobContainer.get(), &NetJob::aborted, this,
            &PackInstallTask::onDownloadAborted);
    abortable = true;
    setProgress(0, 0);
    netJobContainer->start();
}

void PackInstallTask::onDownloadSucceeded()
{
    abortable = false;
    if (isAbortRequested())
    {
        emitAborted();
        return;
    }
    unzip();
}

void PackInstallTask::onDownloadFailed(QString reason)
{
    abortable = false;
    emitFailed(reason);
}

void PackInstallTask::onDownloadProgress(qint64 current, qint64 total)
{
    abortable = true;
    setProgress(current, total);
}

void PackInstallTask::onDownloadAborted()
{
    abortable = false;
    emitAborted();
}

void PackInstallTask::unzip()
{
    setProgressFormat(QString());
    setProgress(0, 0);
    setStatus(tr("Extracting modpack"));
    Q_EMIT details(QString());
    const QDir extract_dir(m_stagingPath);

    if (!MMCZip::canOpenArchive(archivePath))
    {
        emitFailed(tr("Failed to open modpack file %1!").arg(archivePath));
        return;
    }

    auto progress = std::make_shared<TransferProgress>();
    m_progress_reporter.start(progress, tr("Extracting modpack"));

    m_extractFuture = QtConcurrent::run(
        QThreadPool::globalInstance(), &extractLegacyPackWorker, archivePath,
        FS::pathCombine(extract_dir.absolutePath(), u"unzip"_s),
        std::move(progress));
    connect(&m_extractFutureWatcher, &QFutureWatcherBase::finished, this,
            &PackInstallTask::onUnzipFinished);
    connect(&m_extractFutureWatcher, &QFutureWatcherBase::canceled, this,
            &PackInstallTask::onUnzipCanceled);
    m_extractFutureWatcher.setFuture(m_extractFuture);
}

void PackInstallTask::onUnzipFinished()
{
    m_progress_reporter.stop();
    const Result<> extracted = m_extractFuture.result();
    m_extractFuture = {};
    if (isAbortRequested())
    {
        emitAborted();
        return;
    }
    // Don't go on installing a pack that didn't extract
    if (!extracted)
    {
        emitFailed(
            tr("Failed to extract modpack: %1").arg(extracted.error()));
        return;
    }
    install();
}

void PackInstallTask::onUnzipCanceled()
{
    m_progress_reporter.stop();
    emitAborted();
}

void PackInstallTask::install()
{
    setProgressFormat(QString());
    setProgress(0, 0);
    setStatus(tr("Installing modpack"));
    Q_EMIT details(QString());
    const QDir unzip_mc_dir(m_stagingPath + u"/unzip/minecraft"_s);
    if (unzip_mc_dir.exists())
    {
        // ok, found minecraft dir, move contents to instance dir
        if (!FS::move(m_stagingPath + u"/unzip/minecraft"_s,
                      m_stagingPath + u"/.minecraft"_s))
        {
            emitFailed(tr("Failed to move unzipped Minecraft!"));
            return;
        }
    }

    const QString instance_config_path =
        FS::pathCombine(m_stagingPath, u"instance.cfg"_s);
    auto instance_settings =
        std::make_shared<SettingsObject>(instance_config_path);
    instance_settings->suspendSave();

    MinecraftInstance instance(m_globalSettings, instance_settings,
                               m_stagingPath);
    auto components = instance.getPackProfile();
    components->buildingFromScratch();
    components->setComponentVersion(u"net.minecraft"_s, m_pack.mcVersion, true);

    bool fallback = true;

    // handle different versions
    QFile pack_json(m_stagingPath + u"/.minecraft/pack.json"_s);
    if (pack_json.open(QIODevice::ReadOnly | QIODevice::Text))
    {
        const QJsonDocument doc = QJsonDocument::fromJson(pack_json.readAll());
        pack_json.close();

        // we only care about the libs
        const QJsonArray libs = doc.object().value("libraries"_L1).toArray();

        for (const QJsonValue& value : libs)
        {
            const QString name_value =
                value.toObject().value("name"_L1).toString();
            if (!name_value.startsWith("net.minecraftforge"_L1))
            {
                continue;
            }

            const GradleSpecifier forge_version(name_value);

            components->setComponentVersion(u"net.minecraftforge"_s,
                                            forge_version.version()
                                                .replace(m_pack.mcVersion, u""_s)
                                                .replace(u"-"_s, u""_s));
            pack_json.remove();
            fallback = false;
            break;
        }
    }

    const QDir jarmod_dir(m_stagingPath + u"/unzip/instMods"_s);
    if (jarmod_dir.exists())
    {
        qCDebug(lcModPlatform) << "Found jarmods, installing...";

        QStringList jarmods;
        for (const auto& info :
             jarmod_dir.entryInfoList(QDir::NoDotAndDotDot | QDir::Files))
        {
            qCDebug(lcModPlatform) << "Jarmod:" << info.fileName();
            jarmods.push_back(info.absoluteFilePath());
        }

        components->installJarMods(jarmods);
        fallback = false;
    }

    // just nuke unzip directory, it s not needed anymore
    FS::deletePath(m_stagingPath + u"/unzip"_s);

    if (fallback)
    {
        // TODO: Some fallback mechanism... or just keep failing!
        emitFailed(tr("No installation method found!"));
        return;
    }

    components->saveNow();

    setProgress(1, 1);

    instance.setName(name());
    if (m_instIcon == "default"_L1)
    {
        m_instIcon = u"ftb_logo"_s;
    }
    instance.setIconKey(m_instIcon);
    instance_settings->resumeSave();

    emitSucceeded();
}

bool PackInstallTask::abort()
{
    requestAbort();
    if (abortable && netJobContainer)
    {
        return netJobContainer->abort();
    }
    return false;
}

}  // namespace LegacyFTB

#include "moc_PackInstallTask.cpp"
