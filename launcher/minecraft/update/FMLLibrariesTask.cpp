#include "FMLLibrariesTask.h"
#include "Logging.h"

#include <QDebug>
#include <QFile>
#include <QFileInfo>
#include <QStringList>
#include <QUrl>

#include "FileSystem.h"
#include "net/Download.h"
#include "minecraft/VersionFilterData.h"
#include "minecraft/LaunchProfile.h"
#include "minecraft/MinecraftInstance.h"
#include "minecraft/PackProfile.h"

#include "BuildConfig.h"
#include "Application.h"

using namespace Qt::StringLiterals;

FMLLibrariesTask::FMLLibrariesTask(MinecraftInstance* instance)
    : m_inst(instance)
{
}

void FMLLibrariesTask::executeTask()
{
    // Get the mod list
    const auto components = m_inst->getPackProfile();
    const auto profile = components->getProfile();

    if (!profile->hasTrait(u"legacyFML"_s))
    {
        emitSucceeded();
        return;
    }

    const QString version = components->getComponentVersion(u"net.minecraft"_s);
    const auto& fml_libs_mapping = g_version_filter_data.fmlLibsMapping;
    const auto libs_it = fml_libs_mapping.constFind(version);
    if (libs_it == fml_libs_mapping.cend())
    {
        emitSucceeded();
        return;
    }

    const auto& library_list = libs_it.value();

    // determine if we need some libs for FML or forge
    setStatus(tr("Checking for FML libraries"));
    if (!components->getComponent(u"net.minecraftforge"_s))
    {
        emitSucceeded();
        return;
    }

    // now check the lib folder inside the instance for files.
    for (const auto& library : library_list)
    {
        const QFileInfo library_info(
            FS::pathCombine(m_inst->libDir(), library.filename));
        if (library_info.exists())
        {
            continue;
        }
        fmlLibsToProcess.append(library);
    }

    // if everything is in place, there's nothing to do here...
    if (fmlLibsToProcess.isEmpty())
    {
        emitSucceeded();
        return;
    }

    // download missing libs to our place
    auto download_job = new NetJob(u"FML libraries"_s, APPLICATION->network());
    download_job->setStatusSubject(tr("Downloading"), tr("FML library"),
                                   tr("FML libraries"));
    auto metacache = APPLICATION->metacache();
    const Net::Download::Options options = Net::Download::Option::MakeEternal;
    for (const auto& library : fmlLibsToProcess)
    {
        const auto entry =
            metacache->resolveEntry(u"fmllibs"_s, library.filename);
        const QString url_string =
            BuildConfig.FMLLIBS_BASE_URL + library.filename;
        download_job->addNetAction(
            Net::Download::makeCached(QUrl(url_string), entry, options));
    }

    connect(download_job, &NetJob::succeeded, this,
            &FMLLibrariesTask::fmllibsFinished);
    connect(download_job, &NetJob::failed, this,
            &FMLLibrariesTask::fmllibsFailed);
    connect(download_job, &NetJob::aborted, this,
            &FMLLibrariesTask::downloadAborted);
    connect(download_job, &NetJob::status, this, &FMLLibrariesTask::setStatus);
    connect(download_job, &NetJob::progress, this,
            &FMLLibrariesTask::setProgress);
    connect(download_job, &NetJob::progressFormat, this,
            &FMLLibrariesTask::setProgressFormat);
    connect(download_job, &NetJob::details, this, &Task::details);
    downloadJob.reset(download_job);
    downloadJob->start();
}

void FMLLibrariesTask::downloadAborted()
{
    emitFailed(tr("Aborted"));
}

bool FMLLibrariesTask::canAbort() const
{
    return true;
}

void FMLLibrariesTask::fmllibsFinished()
{
    downloadJob.reset();
    if (!fmlLibsToProcess.isEmpty())
    {
        setStatus(tr("Copying FML libraries, %1 total files")
                      .arg(fmlLibsToProcess.size()));
        setProgressFormat(QString());
        Q_EMIT details(QString());
        auto metacache = APPLICATION->metacache();
        int index = 0;
        for (const auto& library : fmlLibsToProcess)
        {
            setProgress(index, fmlLibsToProcess.size());
            const auto entry =
                metacache->resolveEntry(u"fmllibs"_s, library.filename);
            const QString path =
                FS::pathCombine(m_inst->libDir(), library.filename);
            if (!FS::ensureFilePathExists(path))
            {
                emitFailed(tr(
                    "Failed creating FML library folder inside the instance."));
                return;
            }
            if (!QFile::copy(entry->getFullPath(), path))
            {
                emitFailed(tr("Failed copying Forge/FML library: %1.")
                               .arg(library.filename));
                return;
            }
            index++;
        }
        setProgress(index, fmlLibsToProcess.size());
    }
    emitSucceeded();
}

void FMLLibrariesTask::fmllibsFailed(QString reason)
{
    const QStringList failed = downloadJob->getFailedFiles();
    const QString failed_all = failed.join(u"\n"_s);
    emitFailed(tr("Failed to download the following "
                  "files:\n%1\n\nReason:%2\nPlease try again.")
                   .arg(failed_all, reason));
}

bool FMLLibrariesTask::abort()
{
    if (downloadJob)
    {
        return downloadJob->abort();
    }
    else
    {
        qCWarning(lcMinecraft) << "Prematurely aborted FMLLibrariesTask";
        if (isRunning())
        {
            emitAborted();
        }
    }
    return true;
}

#include "moc_FMLLibrariesTask.cpp"
