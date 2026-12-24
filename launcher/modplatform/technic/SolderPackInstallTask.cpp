// SPDX-License-Identifier: GPL-3.0-only
/*
 *  PolyMC - Minecraft Launcher
 *  Copyright (c) 2021-2022 Jamie Mansfield <jmansfield@cadixdev.org>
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

#include "SolderPackInstallTask.h"
#include "Logging.h"

#include <FileSystem.h>
#include <Json.h>
#include <QtConcurrentRun>
#include <QCryptographicHash>
#include <QDebug>
#include <QJsonDocument>
#include <QStringList>
#include <MMCZip.h>

#include <utility>

#include "TechnicPackProcessor.h"
#include "SolderPackManifest.h"
#include "net/ChecksumValidator.h"
#include "net/Download.h"

using namespace Qt::StringLiterals;

namespace
{

bool extractDownloadedModsWorker(QString staging, QString output, int count,
                                 std::shared_ptr<TransferProgress> progress)
{
    const QString extract_dir = FS::pathCombine(staging, u".minecraft"_s);
    FS::ensureFolderPathExists(extract_dir);

    if (progress)
    {
        progress->bar_total.store(count, std::memory_order_relaxed);
    }

    for (int i = 0; i < count; ++i)
    {
        const QString path = FS::pathCombine(output, u"%1"_s.arg(i));
        if (!MMCZip::extractDir(path, extract_dir, progress))
        {
            return false;
        }
        if (progress)
        {
            progress->bar_current.fetch_add(1, std::memory_order_relaxed);
        }
    }
    return true;
}

}  // namespace

Technic::SolderPackInstallTask::SolderPackInstallTask(
    QNetworkAccessManager* network, const QUrl& solder, const QString& pack,
    const QString& version, const QString& minecraft)
    : m_network(network),
      m_solderUrl(solder),
      m_pack(pack),
      m_version(version),
      m_minecraftVersion(minecraft),
      m_progress_reporter(this, this)
{
}

Technic::SolderPackInstallTask::~SolderPackInstallTask()
{
    m_progress_reporter.stop();
    disconnect(&m_extractFutureWatcher, nullptr, this, nullptr);
    if (m_extractFuture.isRunning())
    {
        m_extractFuture.waitForFinished();
    }
}

bool Technic::SolderPackInstallTask::abort()
{
    if (m_abortable && m_filesNetJob)
    {
        return m_filesNetJob->abort();
    }
    return false;
}

void Technic::SolderPackInstallTask::executeTask()
{
    setStatus(tr("Resolving modpack files"));
    setProgressFormat(QString());
    setProgress(0, 0);

    m_filesNetJob.reset(new NetJob(tr("Resolving modpack files"), m_network));
    const QString source_url = u"%1/modpack/%2/%3"_s.arg(
        m_solderUrl.toString(), m_pack, m_version);
    m_filesNetJob->addNetAction(
        Net::Download::makeByteArray(QUrl(source_url), &m_response));

    auto* job = m_filesNetJob.get();
    connect(job, &NetJob::succeeded, this,
            &Technic::SolderPackInstallTask::fileListSucceeded);
    connect(job, &NetJob::progress, this, &Task::setProgress);
    connect(job, &NetJob::progressFormat, this, &Task::setProgressFormat);
    connect(job, &NetJob::details, this, &Task::details);
    connect(job, &NetJob::failed, this,
            &Technic::SolderPackInstallTask::downloadFailed);
    connect(job, &NetJob::aborted, this,
            &Technic::SolderPackInstallTask::downloadAborted);
    m_abortable = true;
    m_filesNetJob->start();
}

void Technic::SolderPackInstallTask::fileListSucceeded()
{
    m_abortable = false;
    setStatus(tr("Downloading mods"));

    QJsonParseError parse_error{};
    const QJsonDocument document =
        QJsonDocument::fromJson(m_response, &parse_error);
    if (parse_error.error != QJsonParseError::NoError)
    {
        qCWarning(lcModPlatform)
            << "Error while parsing JSON response from Solder at "
            << parse_error.offset << " reason: " << parse_error.errorString();
        qCWarning(lcModPlatform) << m_response;
        m_filesNetJob.reset();
        emitFailed(parse_error.errorString());
        return;
    }
    const QJsonObject object = document.object();

    TechnicSolder::PackBuild build;
    auto build_res = TechnicSolder::loadPackBuild(build, object);
    if (!build_res)
    {
        emitFailed(tr("Could not understand pack manifest:\n") +
                   build_res.error());
        m_filesNetJob.reset();
        return;
    }

    if (!build.minecraft.isEmpty())
    {
        m_minecraftVersion = build.minecraft;
    }

    if (!m_outputDir.isValid())
    {
        m_filesNetJob.reset();
        emitFailed(
            tr("Failed to create temporary directory for modpack "
               "downloads."));
        return;
    }

    m_filesNetJob.reset(new NetJob(tr("Downloading modpack"), m_network));
    m_filesNetJob->setStatusSubject(tr("Downloading"), tr("mod"), tr("mods"));

    int index = 0;
    for (const auto& mod : std::as_const(build.mods))
    {
        const QString path =
            FS::pathCombine(m_outputDir.path(), u"%1"_s.arg(index));

        // Every mod is a zip that gets extracted into the game folder
        recordArchive(mod.url);
        auto download = Net::Download::makeFile(QUrl(mod.url), path);
        if (!mod.md5.isEmpty())
        {
            const QByteArray raw_md5 = QByteArray::fromHex(mod.md5.toLatin1());
            download->addValidator(
                new Net::ChecksumValidator(QCryptographicHash::Md5, raw_md5));
        }
        m_filesNetJob->addNetAction(std::move(download));

        ++index;
    }

    m_modCount = build.mods.size();

    auto* job = m_filesNetJob.get();
    connect(job, &NetJob::succeeded, this,
            &Technic::SolderPackInstallTask::downloadSucceeded);
    connect(job, &NetJob::status, this,
            &Technic::SolderPackInstallTask::setStatus);
    connect(job, &NetJob::progress, this,
            &Technic::SolderPackInstallTask::downloadProgressChanged);
    connect(job, &NetJob::progressFormat, this,
            &Technic::SolderPackInstallTask::setProgressFormat);
    connect(job, &NetJob::details, this, &Task::details);
    connect(job, &NetJob::failed, this,
            &Technic::SolderPackInstallTask::downloadFailed);
    connect(job, &NetJob::aborted, this,
            &Technic::SolderPackInstallTask::downloadAborted);
    m_abortable = true;
    m_filesNetJob->start();
}

void Technic::SolderPackInstallTask::downloadSucceeded()
{
    m_abortable = false;

    setStatus(tr("Extracting modpack"));
    setProgressFormat(QString());
    setProgress(0, 0);
    Q_EMIT details(QString());
    m_filesNetJob.reset();
    auto progress = std::make_shared<TransferProgress>();
    m_progress_reporter.start(progress, tr("Extracting modpack"));
    m_extractFuture =
        QtConcurrent::run(extractDownloadedModsWorker, m_stagingPath,
                          m_outputDir.path(), m_modCount, std::move(progress));
    connect(&m_extractFutureWatcher, &QFutureWatcher<bool>::finished, this,
            &Technic::SolderPackInstallTask::extractFinished);
    connect(&m_extractFutureWatcher, &QFutureWatcher<bool>::canceled, this,
            &Technic::SolderPackInstallTask::extractAborted);
    m_extractFutureWatcher.setFuture(m_extractFuture);
}

void Technic::SolderPackInstallTask::downloadFailed(QString reason)
{
    m_abortable = false;
    emitFailed(reason);
    m_filesNetJob.reset();
}

void Technic::SolderPackInstallTask::downloadProgressChanged(qint64 current,
                                                             qint64 total)
{
    m_abortable = true;
    setProgress(current, total);
}

void Technic::SolderPackInstallTask::downloadAborted()
{
    m_abortable = false;
    emitAborted();
    m_filesNetJob.reset();
}

void Technic::SolderPackInstallTask::extractFinished()
{
    m_progress_reporter.stop();
    if (!m_extractFuture.result())
    {
        emitFailed(tr("Failed to extract modpack"));
        return;
    }
    auto pack_processor =
        makeUniqueQObjectPtr<Technic::TechnicPackProcessor>();
    connect(pack_processor.get(), &Technic::TechnicPackProcessor::succeeded,
            this, &Technic::SolderPackInstallTask::emitSucceeded);
    connect(pack_processor.get(), &Technic::TechnicPackProcessor::failed, this,
            &Technic::SolderPackInstallTask::emitFailed);
    pack_processor->run(m_globalSettings, name(), m_instIcon, m_stagingPath,
                        m_minecraftVersion, true);
}

void Technic::SolderPackInstallTask::extractAborted()
{
    m_progress_reporter.stop();
    emitFailed(tr("Instance import has been aborted."));
}

#include "moc_SolderPackInstallTask.cpp"
