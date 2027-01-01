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
#include "net/Request.h"

using namespace Qt::StringLiterals;

namespace
{

Result<> extractDownloadedModsWorker(QString staging, QString output, int count,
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
        PTRY(MMCZip::extractDir(path, extract_dir, progress));
        if (progress)
        {
            progress->bar_current.fetch_add(1, std::memory_order_relaxed);
        }
    }
    return {};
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
    requestAbort();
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

    m_filesNetJob.reset(new NetJob(u"Solder::FileList"_s, m_network));
    QString base_solder = m_solderUrl.toString();
    while (base_solder.endsWith(u'/'))
    {
        base_solder.chop(1);
    }
    const QString encoded_pack =
        QString::fromUtf8(QUrl::toPercentEncoding(m_pack));
    const QString encoded_version =
        QString::fromUtf8(QUrl::toPercentEncoding(m_version));
    const QString source_url =
        u"%1/modpack/%2/%3"_s.arg(base_solder, encoded_pack, encoded_version);
    m_filesNetJob->addNetAction(Net::Request::makeByteArray(QUrl(source_url)));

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
    if (isAbortRequested())
    {
        m_filesNetJob.reset();
        emitAborted();
        return;
    }
    setStatus(tr("Downloading mods"));

    auto files_job = std::move(m_filesNetJob);
    const QByteArray response = files_job->takeResponse();
    files_job.reset();

    QJsonParseError parse_error{};
    const QJsonDocument document =
        QJsonDocument::fromJson(response, &parse_error);
    if (parse_error.error != QJsonParseError::NoError)
    {
        qCWarning(lcModPlatform)
            << "Error while parsing JSON response from Solder at "
            << parse_error.offset << " reason: " << parse_error.errorString();
        qCWarning(lcModPlatform) << response;
        emitFailed(parse_error.errorString());
        return;
    }
    const QJsonObject object = document.object();

    TechnicSolder::PackBuild build;
    auto build_res = TechnicSolder::loadPackBuild(build, object);
    if (!build_res)
    {
        emitFailed(tr("Could not understand pack manifest:\n%1")
                       .arg(build_res.error()));
        return;
    }

    if (!build.minecraft.isEmpty())
    {
        m_minecraftVersion = build.minecraft;
    }

    if (!m_outputDir.isValid())
    {
        emitFailed(
            tr("Failed to create temporary directory for modpack "
               "downloads."));
        return;
    }

    m_filesNetJob.reset(new NetJob(u"Solder::ModDownload"_s, m_network));
    m_filesNetJob->setStatusSubject(tr("Downloading"), tr("mod"), tr("mods"));

    int index = 0;
    for (const auto& mod : std::as_const(build.mods))
    {
        const QUrl mod_url(mod.url, QUrl::TolerantMode);
        const QString scheme = mod_url.scheme().toLower();
        if (!mod_url.isValid() || mod_url.isLocalFile() ||
            (scheme != "http"_L1 && scheme != "https"_L1) ||
            mod_url.host().isEmpty())
        {
            m_filesNetJob.reset();
            emitFailed(
                tr("Refusing invalid or non-HTTP(S) Solder mod download URL."));
            return;
        }
        const QString path =
            FS::pathCombine(m_outputDir.path(), u"%1"_s.arg(index));

        auto download = Net::Request::makeFile(mod_url, path);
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
    m_filesNetJob.reset();
    if (isAbortRequested())
    {
        emitAborted();
        return;
    }

    setStatus(tr("Extracting modpack"));
    setProgressFormat(QString());
    setProgress(0, 0);
    Q_EMIT details(QString());
    auto progress = std::make_shared<TransferProgress>();
    m_progress_reporter.start(progress, tr("Extracting modpack"));
    m_extractFuture =
        QtConcurrent::run(extractDownloadedModsWorker, m_stagingPath,
                          m_outputDir.path(), m_modCount, std::move(progress));
    connect(&m_extractFutureWatcher, &QFutureWatcher<Result<>>::finished, this,
            &Technic::SolderPackInstallTask::extractFinished);
    connect(&m_extractFutureWatcher, &QFutureWatcher<Result<>>::canceled, this,
            &Technic::SolderPackInstallTask::extractAborted);
    m_extractFutureWatcher.setFuture(m_extractFuture);
}

void Technic::SolderPackInstallTask::downloadFailed(QString reason)
{
    m_abortable = false;
    m_filesNetJob.reset();
    setNetworkError(true);
    emitFailed(reason);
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
    m_filesNetJob.reset();
    emitAborted();
}

void Technic::SolderPackInstallTask::extractFinished()
{
    m_progress_reporter.stop();
    const auto res = m_extractFuture.result();
    m_extractFuture = {};
    if (isAbortRequested())
    {
        emitAborted();
        return;
    }
    if (!res)
    {
        emitFailed(tr("Failed to extract modpack: %1").arg(res.error()));
        return;
    }
    if (const auto process_res = Technic::processPack(
            m_globalSettings, name(), m_instIcon, m_stagingPath,
            m_minecraftVersion);
        !process_res)
    {
        emitFailed(process_res.error());
        return;
    }
    emitSucceeded();
}

void Technic::SolderPackInstallTask::extractAborted()
{
    m_progress_reporter.stop();
    emitFailed(tr("Instance import has been aborted."));
}

#include "moc_SolderPackInstallTask.cpp"
