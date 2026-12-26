#include "LibrariesTask.h"
#include "Logging.h"

#include <QDebug>
#include <utility>

#include "minecraft/MinecraftInstance.h"
#include "minecraft/PackProfile.h"

#include "Application.h"

using namespace Qt::StringLiterals;

LibrariesTask::LibrariesTask(MinecraftInstance* inst)
{
    m_inst = inst;
}

void LibrariesTask::executeTask()
{
    setStatus(tr("Downloading libraries"));
    qCDebug(lcMinecraft) << m_inst->name() << ": downloading libraries";

    // Build a list of URLs that will need to be downloaded.
    auto components = m_inst->getPackProfile();
    auto profile = components->getProfile();

    auto job = new NetJob(tr("Libraries for instance %1").arg(m_inst->name()),
                          APPLICATION->network());
    job->setStatusSubject(tr("Downloading"), tr("library"), tr("libraries"));
    downloadJob.reset(job);

    auto metacache = APPLICATION->metacache();

    QStringList failedLocalLibraries;
    QList<LibraryPtr> libArtifactPool;
    libArtifactPool.append(profile->getLibraries());
    libArtifactPool.append(profile->getNativeLibraries());
    libArtifactPool.append(profile->getMavenFiles());
    for (auto agent : profile->getAgents())
    {
        libArtifactPool.append(agent->library());
    }
    libArtifactPool.append(profile->getMainJar());
    if (!processArtifactPool(m_inst, metacache, libArtifactPool,
                             failedLocalLibraries,
                             m_inst->getLocalLibraryPath()))
    {
        return;
    }

    QStringList failedLocalJarMods;
    if (!processArtifactPool(m_inst, metacache, profile->getJarMods(),
                             failedLocalJarMods, m_inst->jarModsDir()))
    {
        return;
    }

    if (!failedLocalJarMods.empty() || !failedLocalLibraries.empty())
    {
        downloadJob.reset();
        QString failed_all =
            (failedLocalLibraries + failedLocalJarMods).join(u"\n"_s);
        emitFailed(tr("Some artifacts marked as 'local' are missing their "
                      "files:\n%1\n\nYou need to either add the files, or "
                      "removed the packages that require them.\nYou'll have to "
                      "correct this problem manually.")
                       .arg(failed_all));
        return;
    }

    connect(downloadJob.get(), &NetJob::succeeded, this,
            &LibrariesTask::emitSucceeded);
    connect(downloadJob.get(), &NetJob::failed, this,
            &LibrariesTask::jarlibFailed);
    connect(downloadJob.get(), &NetJob::aborted, this,
            &LibrariesTask::downloadAborted);
    connect(downloadJob.get(), &NetJob::status, this,
            &LibrariesTask::setStatus);
    connect(downloadJob.get(), &NetJob::progress, this,
            &LibrariesTask::setProgress);
    connect(downloadJob.get(), &NetJob::progressFormat, this,
            &LibrariesTask::setProgressFormat);
    connect(downloadJob.get(), &NetJob::details, this, &Task::details);
    downloadJob->start();
}

bool LibrariesTask::processArtifactPool(MinecraftInstance* inst,
                                        HttpMetaCache* cache,
                                        const QList<LibraryPtr>& pool,
                                        QStringList& errors,
                                        const QString& path)
{
    for (const auto& lib : pool)
    {
        if (!lib)
        {
            emitFailed(tr("Null jar is specified in the metadata, aborting."));
            return false;
        }
        auto dls =
            lib->getDownloads(inst->runtimeContext(), cache, errors, path);
        for (auto& dl : dls)
        {
            downloadJob->addNetAction(std::move(dl));
        }
    }
    return true;
}

void LibrariesTask::downloadAborted()
{
    emitFailed(tr("Aborted"));
}

bool LibrariesTask::canAbort() const
{
    return true;
}

void LibrariesTask::jarlibFailed(QString reason)
{
    emitFailed(tr("Game update failed: it was impossible to fetch the required "
                  "libraries.\nReason:\n%1")
                   .arg(reason));
}

bool LibrariesTask::abort()
{
    if (downloadJob)
    {
        return downloadJob->abort();
    }
    else
    {
        qCWarning(lcMinecraft) << "Prematurely aborted LibrariesTask";
        if (isRunning())
        {
            emitAborted();
        }
    }
    return true;
}

#include "moc_LibrariesTask.cpp"
