#include "LibrariesTask.h"
#include "Logging.h"

#include <QDebug>
#include <utility>

#include "minecraft/LaunchProfile.h"
#include "minecraft/MinecraftInstance.h"
#include "minecraft/PackProfile.h"

#include "Application.h"

using namespace Qt::StringLiterals;

LibrariesTask::LibrariesTask(MinecraftInstance* instance) : m_inst(instance)
{
}

void LibrariesTask::executeTask()
{
    setStatus(tr("Downloading libraries"));
    qCDebug(lcMinecraft) << m_inst->name() << ": downloading libraries";

    // Build a list of URLs that will need to be downloaded.
    const auto* components = m_inst->getPackProfile();
    const auto profile = components->getProfile();

    auto job = new NetJob(tr("Libraries for instance %1").arg(m_inst->name()),
                          APPLICATION->network());
    job->setStatusSubject(tr("Downloading"), tr("library"), tr("libraries"));
    downloadJob.reset(job);

    auto metacache = APPLICATION->metacache();

    QStringList failed_local_libraries;
    QList<LibraryPtr> library_artifact_pool;
    library_artifact_pool.append(profile->getLibraries());
    library_artifact_pool.append(profile->getNativeLibraries());
    library_artifact_pool.append(profile->getMavenFiles());
    for (const auto& agent : profile->getAgents())
    {
        library_artifact_pool.append(agent->library());
    }
    library_artifact_pool.append(profile->getMainJar());
    if (!processArtifactPool(m_inst, metacache, library_artifact_pool,
                             failed_local_libraries,
                             m_inst->getLocalLibraryPath()))
    {
        return;
    }

    QStringList failed_local_jar_mods;
    if (!processArtifactPool(m_inst, metacache, profile->getJarMods(),
                             failed_local_jar_mods, m_inst->jarModsDir()))
    {
        return;
    }

    if (!failed_local_jar_mods.empty() || !failed_local_libraries.empty())
    {
        downloadJob.reset();
        const QString failed_all =
            (failed_local_libraries + failed_local_jar_mods).join(u"\n"_s);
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

bool LibrariesTask::processArtifactPool(const MinecraftInstance* instance,
                                        HttpMetaCache* cache,
                                        const QList<LibraryPtr>& pool,
                                        QStringList& errors,
                                        const QString& path)
{
    for (const auto& library : pool)
    {
        if (!library)
        {
            emitFailed(tr("Null jar is specified in the metadata, aborting."));
            return false;
        }
        auto downloads = library->getDownloads(instance->runtimeContext(),
                                               cache, errors, path);
        for (auto& download : downloads)
        {
            downloadJob->addNetAction(std::move(download));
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

    qCWarning(lcMinecraft) << "Prematurely aborted LibrariesTask";
    if (isRunning())
    {
        emitAborted();
    }
    return true;
}

#include "moc_LibrariesTask.cpp"
