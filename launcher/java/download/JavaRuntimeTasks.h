// SPDX-License-Identifier: GPL-3.0-only
/*
 *  PolyMC - Minecraft Launcher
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

#pragma once

#include <QDateTime>
#include <QFutureWatcher>
#include <QPointer>
#include <QTemporaryDir>
#include <memory>

#include "JavaRuntime.h"
#include "Result.h"
#include "net/NetJob.h"
#include "tasks/Task.h"
#include "tasks/TransferProgress.h"

namespace JavaRuntime
{

/** One downloadable build of Java. */
struct Release
{
    Provider provider = Provider::Mojang;
    int major = 0;
    QString version;
    /** Vendor name of the build, e.g. the release tag or the Mojang component.
     */
    QString name;
    QDateTime released;
    /** "jre" or "jdk". */
    QString type;
    QString url;
    QByteArray sha256;
    QByteArray sha1;
    /** Only set for Mojang runtimes. */
    QString mojangComponent;
    /** A Mojang file manifest, downloaded file by file. Otherwise an archive.
     */
    bool manifest = false;
};

}  // namespace JavaRuntime

Q_DECLARE_TYPEINFO(JavaRuntime::Release, Q_RELOCATABLE_TYPE);

namespace JavaRuntime
{

/** Long-term support releases, the ones Minecraft targets. */
bool isLts(int major);

/** Shared metadata-index-first, provider-fallback base for Java list queries. */
class JavaMetadataTask : public Task
{
    Q_OBJECT
public:
    explicit JavaMetadataTask(Provider provider);

    Provider provider() const
    {
        return m_provider;
    }

    bool abort() override;

protected:
    void executeTask() override;
    void startProviderDownload(const QString& jobname, const QString& status,
                               const QUrl& url);

    virtual QString initialStatus() const = 0;
    virtual QString metaListStatus() const = 0;
    virtual void onMetaListLoaded() = 0;
    virtual void fetchFromProvider() = 0;
    virtual void parseProviderData(const QByteArray& data) = 0;

    Provider m_provider;
    NetJob::Ptr m_job;
    QPointer<Task> m_metaTask;
    QByteArray m_data;

private Q_SLOTS:
    void jobSucceeded();
    void jobFailed(QString reason);
    void metaIndexLoaded();
    void metaListLoaded();
};

/** Lists the major Java versions a provider offers for this platform, newest
 * first. */
class VersionListTask : public JavaMetadataTask
{
    Q_OBJECT
public:
    explicit VersionListTask(Provider provider);

    QList<int> majors() const
    {
        return m_majors;
    }

protected:
    QString initialStatus() const override;
    QString metaListStatus() const override;
    void onMetaListLoaded() override;
    void fetchFromProvider() override;
    void parseProviderData(const QByteArray& data) override;

private:
    QList<int> m_majors;
};

/** Lists the builds a provider offers for one major version on this platform,
 * newest first. */
class ReleaseListTask : public JavaMetadataTask
{
    Q_OBJECT
public:
    ReleaseListTask(Provider provider, int major);

    int majorVersion() const
    {
        return m_major;
    }
    QList<Release> releases() const
    {
        return m_releases;
    }

    /** The build the launcher installs on its own: the newest JRE, or the
     * newest JDK if there is no JRE. */
    std::optional<Release> recommended() const;

protected:
    QString initialStatus() const override;
    QString metaListStatus() const override;
    void onMetaListLoaded() override;
    void fetchFromProvider() override;
    void parseProviderData(const QByteArray& data) override;

private Q_SLOTS:
    void metaVersionLoaded();

private:
    int m_major;
    QList<Release> m_releases;
};

/** Downloads and installs a runtime. */
class InstallTask : public Task
{
    Q_OBJECT
public:
    /** Installs exactly this build. */
    explicit InstallTask(Release release);
    /** Installs the recommended build of the first major the provider has. */
    InstallTask(Provider provider, QList<int> majors);

    InstalledRuntime result() const
    {
        return m_result;
    }

    bool abort() override;

protected:
    void executeTask() override;

private Q_SLOTS:
    void jobSucceeded();
    void jobFailed(QString reason);
    void releaseListFinished();
    void extractFinished();
    void installFinished();

private:
    struct Link
    {
        QString path;
        QString target;
    };
    struct InstallOutcome
    {
        QString error;
        InstalledRuntime runtime;
    };

    static Result<> extractArchive(std::shared_ptr<QTemporaryDir> tempdir,
                                   QString archive, QString files,
                                   std::shared_ptr<TransferProgress> progress);
    static InstallOutcome installRuntimeFiles(
        std::shared_ptr<QTemporaryDir> tempdir, Provider provider,
        Release release, QString destination, QStringList executables,
        QList<Link> links);

    void resolveNext();
    void download();
    void downloadArchive();
    void extract();
    void downloadMojangFiles();
    void finishMojangFiles();
    void install();

    /** Runs a download job and calls next once it succeeds. */
    void runJob(NetJob::Ptr job, void (InstallTask::*next)());

    Provider m_provider;
    QList<int> m_majors;
    int m_majorIndex = 0;
    QString m_lastError;
    unique_qobject_ptr<ReleaseListTask> m_listTask;

    Release m_release;
    NetJob::Ptr m_job;
    void (InstallTask::*m_afterJob)() = nullptr;
    QByteArray m_data;
    std::shared_ptr<QTemporaryDir> m_tempDir;
    QList<Link> m_links;
    QStringList m_executables;
    QFutureWatcher<Result<>> m_extractWatcher;
    QFutureWatcher<InstallOutcome> m_installWatcher;
    TransferProgressReporter m_progress_reporter;
    bool m_aborted = false;

    InstalledRuntime m_result;
};

}  // namespace JavaRuntime
