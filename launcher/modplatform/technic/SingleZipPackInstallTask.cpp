/* Copyright 2013-2021 MultiMC Contributors
 *
 * Licensed under the Apache License, Version 2.0 (the "License");
 * you may not use this file except in compliance with the License.
 * You may obtain a copy of the License at
 *
 *     http://www.apache.org/licenses/LICENSE-2.0
 *
 * Unless required by applicable law or agreed to in writing, software
 * distributed under the License is distributed on an "AS IS" BASIS,
 * WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
 * See the License for the specific language governing permissions and
 * limitations under the License.
 */

#include "SingleZipPackInstallTask.h"
#include "Logging.h"

#include <QtConcurrentRun>
#include <QThreadPool>
#include <QDir>
#include <QDebug>
#include <QStringList>

#include "MMCZip.h"
#include "TechnicPackProcessor.h"
#include "FileSystem.h"
#include "QObjectPtr.h"
#include "net/Download.h"

#include "Application.h"

using namespace Qt::StringLiterals;

namespace
{
std::optional<QStringList> extractSingleZipSubDir(
    QuaZip* zip, QString target, std::shared_ptr<TransferProgress> progress)
{
    return MMCZip::extractSubDir(zip, QString(), target, std::move(progress));
}
}  // namespace

Technic::SingleZipPackInstallTask::SingleZipPackInstallTask(
    const QUrl& sourceUrl, const QString& minecraftVersion)
    : m_progress_reporter(this, this)
{
    m_sourceUrl = sourceUrl;
    m_minecraftVersion = minecraftVersion;
}

Technic::SingleZipPackInstallTask::~SingleZipPackInstallTask()
{
    m_progress_reporter.stop();
    disconnect(&m_extractFutureWatcher, nullptr, this, nullptr);
    if (m_extractFuture.isRunning())
    {
        m_extractFuture.waitForFinished();
    }
}

bool Technic::SingleZipPackInstallTask::abort()
{
    if (m_abortable && m_filesNetJob)
    {
        return m_filesNetJob->abort();
    }
    return false;
}

void Technic::SingleZipPackInstallTask::executeTask()
{
    setStatus(tr("Downloading modpack"));

    const QString path =
        FS::urlToSafeCachePath(m_sourceUrl, QStringLiteral("pack.zip"));
    auto entry = APPLICATION->metacache()->resolveEntry(u"general"_s, path);
    entry->setStale(true);
    m_filesNetJob.reset(
        new NetJob(tr("Modpack download"), APPLICATION->network()));
    m_filesNetJob->setStatusSubject(tr("Downloading modpack"));
    m_filesNetJob->addNetAction(Net::Download::makeCached(m_sourceUrl, entry));
    m_archivePath = entry->getFullPath();
    auto job = m_filesNetJob.get();
    connect(job, &NetJob::succeeded, this,
            &Technic::SingleZipPackInstallTask::downloadSucceeded);
    connect(job, &NetJob::status, this,
            &Technic::SingleZipPackInstallTask::setStatus);
    connect(job, &NetJob::progress, this,
            &Technic::SingleZipPackInstallTask::downloadProgressChanged);
    connect(job, &NetJob::progressFormat, this,
            &Technic::SingleZipPackInstallTask::setProgressFormat);
    connect(job, &NetJob::details, this, &Task::details);
    connect(job, &NetJob::failed, this,
            &Technic::SingleZipPackInstallTask::downloadFailed);
    connect(job, &NetJob::aborted, this,
            &Technic::SingleZipPackInstallTask::downloadAborted);
    m_abortable = true;
    m_filesNetJob->start();
}

void Technic::SingleZipPackInstallTask::downloadAborted()
{
    m_abortable = false;
    emitAborted();
    m_filesNetJob.reset();
}

void Technic::SingleZipPackInstallTask::downloadSucceeded()
{
    m_abortable = false;

    setStatus(tr("Extracting modpack"));
    setProgressFormat(QString());
    setProgress(0, 0);
    Q_EMIT details(QString());
    QDir extractDir(FS::pathCombine(m_stagingPath, u".minecraft"_s));
    qCDebug(lcModPlatform) << "Attempting to create instance from" << m_archivePath;

    // open the zip and find relevant files in it
    m_packZip.reset(new QuaZip(m_archivePath));
    if (!m_packZip->open(QuaZip::mdUnzip))
    {
        emitFailed(tr("Unable to open supplied modpack zip file."));
        return;
    }
    auto progress = std::make_shared<TransferProgress>();
    m_progress_reporter.start(progress, tr("Extracting modpack"));
    m_extractFuture = QtConcurrent::run(
        QThreadPool::globalInstance(), &extractSingleZipSubDir, m_packZip.get(),
        extractDir.absolutePath(), std::move(progress));
    connect(&m_extractFutureWatcher, &QFutureWatcherBase::finished, this,
            &Technic::SingleZipPackInstallTask::extractFinished);
    connect(&m_extractFutureWatcher, &QFutureWatcherBase::canceled, this,
            &Technic::SingleZipPackInstallTask::extractAborted);
    m_extractFutureWatcher.setFuture(m_extractFuture);
    m_filesNetJob.reset();
}

void Technic::SingleZipPackInstallTask::downloadFailed(QString reason)
{
    m_abortable = false;
    emitFailed(reason);
    m_filesNetJob.reset();
}

void Technic::SingleZipPackInstallTask::downloadProgressChanged(qint64 current,
                                                                qint64 total)
{
    m_abortable = true;
    setProgress(current, total);
}

void Technic::SingleZipPackInstallTask::extractFinished()
{
    m_progress_reporter.stop();
    m_packZip.reset();
    if (!m_extractFuture.result())
    {
        emitFailed(tr("Failed to extract modpack"));
        return;
    }
    auto packProcessor = makeUniqueQObjectPtr<Technic::TechnicPackProcessor>();
    connect(packProcessor.get(), &Technic::TechnicPackProcessor::succeeded,
            this, &Technic::SingleZipPackInstallTask::emitSucceeded);
    connect(packProcessor.get(), &Technic::TechnicPackProcessor::failed, this,
            &Technic::SingleZipPackInstallTask::emitFailed);
    packProcessor->run(m_globalSettings, name(), m_instIcon, m_stagingPath,
                       m_minecraftVersion);
}

void Technic::SingleZipPackInstallTask::extractAborted()
{
    m_progress_reporter.stop();
    emitFailed(tr("Instance import has been aborted."));
}

#include "moc_SingleZipPackInstallTask.cpp"
