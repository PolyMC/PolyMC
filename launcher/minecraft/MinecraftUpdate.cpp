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

#include "MinecraftUpdate.h"

#include "LauncherServices.h"
#include "BuildConfig.h"
#include "FileSystem.h"
#include "Logging.h"
#include "minecraft/AssetsUtils.h"
#include "minecraft/LaunchProfile.h"
#include "minecraft/Library.h"
#include "minecraft/MinecraftInstance.h"
#include "minecraft/PackProfile.h"
#include "net/ChecksumValidator.h"
#include "net/Request.h"

#include <QByteArray>
#include <QCryptographicHash>
#include <QDebug>
#include <QFile>
#include <QFileInfo>
#include <QStringList>
#include <QUrl>

#include <utility>

using namespace Qt::StringLiterals;

namespace
{
QStringList legacyFmlLibsForVersion(const QString& version)
{
    if (version == "1.3.2"_L1)
    {
        return {u"argo-2.25.jar"_s, u"guava-12.0.1.jar"_s, u"asm-all-4.0.jar"_s};
    }
    if (version == "1.4"_L1 || version == "1.4.1"_L1 ||
        version == "1.4.2"_L1 || version == "1.4.3"_L1 ||
        version == "1.4.4"_L1 || version == "1.4.5"_L1 ||
        version == "1.4.6"_L1 || version == "1.4.7"_L1)
    {
        return {u"argo-2.25.jar"_s, u"guava-12.0.1.jar"_s, u"asm-all-4.0.jar"_s,
                u"bcprov-jdk15on-147.jar"_s};
    }
    if (version == "1.5"_L1 || version == "1.5.1"_L1 || version == "1.5.2"_L1)
    {
        return {u"argo-small-3.2.jar"_s, u"guava-14.0-rc3.jar"_s,
                u"asm-all-4.1.jar"_s, u"bcprov-jdk15on-148.jar"_s,
                u"deobfuscation_data_"_s + version + u".zip"_s,
                u"scala-library.jar"_s};
    }
    return {};
}

bool assetIndexMatchesSha1(const QString& path, const QByteArray& sha1)
{
    QFile file(path);
    if (sha1.isEmpty() || !file.open(QIODevice::ReadOnly))
    {
        return false;
    }
    QCryptographicHash hash(QCryptographicHash::Sha1);
    return hash.addData(&file) && hash.result() == sha1;
}

bool appendArtifactPool(NetJob& job, const MinecraftInstance* instance,
                        HttpMetaCache* cache, const QList<LibraryPtr>& pool,
                        QStringList& errors, const QString& path)
{
    for (const auto& library : pool)
    {
        if (!library)
        {
            return false;
        }
        auto downloads = library->getDownloads(instance->runtimeContext(),
                                               cache, errors, path);
        for (auto& download : downloads)
        {
            job.addNetAction(std::move(download));
        }
    }
    return true;
}
}  // namespace

MinecraftUpdate::MinecraftUpdate(MinecraftInstance* instance, Part part,
                                 ComponentMode mode, QObject* parent)
    : Task(parent), m_inst(instance), m_part(part), m_component_mode(mode)
{
}

void MinecraftUpdate::executeTask()
{
    m_tried_online_fallback = false;
    m_abort = false;
    m_fml_libs_to_process.clear();
    clearCurrentTask();

    if (m_part != Part::Components &&
        !FS::ensureFolderPathExists(m_inst->gameRoot()))
    {
        emitFailed(tr("Failed to create folder for Minecraft binaries."));
        return;
    }

    if (m_part != Part::Files)
    {
        const Net::Mode initial_mode =
            m_component_mode == ComponentMode::Online ? Net::Mode::Online
                                                      : Net::Mode::Offline;
        startComponents(initial_mode);
        return;
    }

    startLibraries();
}

void MinecraftUpdate::clearCurrentTask()
{
    if (m_current_task)
    {
        disconnect(m_current_task.data(), nullptr, this, nullptr);
        m_current_task.clear();
    }
    m_owned_job.reset();
}

void MinecraftUpdate::runOwnedJob(Phase phase, NetJob::Ptr job)
{
    clearCurrentTask();
    m_owned_job = std::move(job);
    attachTask(phase, m_owned_job.get());
}

void MinecraftUpdate::attachTask(Phase phase, Task* task)
{
    m_phase = phase;
    m_current_task = task;
    if (!task)
    {
        return;
    }

    if (task->isFinished())
    {
        if (!task->wasSuccessful())
        {
            if (task->getState() == Task::State::AbortedByUser)
            {
                emitAborted();
            }
            else if (phase == Phase::Components)
            {
                handleComponentsFailure(task->failReason());
            }
            else
            {
                emitFailed(task->failReason());
            }
            return;
        }
        onSubtaskSucceeded();
        return;
    }

    setProgressFormat(QString());
    Q_EMIT details(QString());
    connect(task, &Task::succeeded, this, &MinecraftUpdate::onSubtaskSucceeded);
    connect(task, &Task::failed, this, &MinecraftUpdate::onSubtaskFailed);
    connect(task, &Task::aborted, this, &MinecraftUpdate::onSubtaskAborted);
    connect(task, &Task::progress, this, &MinecraftUpdate::setProgress);
    connect(task, &Task::progressFormat, this,
            &MinecraftUpdate::setProgressFormat);
    connect(task, &Task::status, this, &MinecraftUpdate::setStatus);
    connect(task, &Task::details, this, &Task::details);

    if (!task->isRunning())
    {
        task->start();
    }
    else
    {
        if (!task->getStatus().isEmpty())
        {
            setStatus(task->getStatus());
        }
        setProgressFormat(task->getProgressFormat());
        setProgress(task->getProgress(), task->getTotalProgress());
    }
}

void MinecraftUpdate::startComponents(Net::Mode mode)
{
    clearCurrentTask();
    auto* components = m_inst->getPackProfile();
    if (const auto reload_res = components->reload(mode); !reload_res)
    {
        handleComponentsFailure(reload_res.error());
        return;
    }
    if (Task* task = components->getCurrentTask())
    {
        attachTask(Phase::Components, task);
        return;
    }
    if (m_part == Part::Components)
    {
        emitSucceeded();
        return;
    }
    startLibraries();
}

void MinecraftUpdate::handleComponentsFailure(const QString& error)
{
    if (m_component_mode == ComponentMode::OfflineWithOnlineFallback &&
        !m_tried_online_fallback && !m_abort)
    {
        m_tried_online_fallback = true;
        qCDebug(lcMinecraft)
            << "Offline component load failed (" << error
            << "), retrying online to fetch missing metadata.";
        startComponents(Net::Mode::Online);
        return;
    }
    emitFailed(error);
}

void MinecraftUpdate::startLibraries()
{
    if (m_abort)
    {
        emitAborted();
        return;
    }

    setStatus(tr("Downloading libraries"));
    qCDebug(lcMinecraft) << m_inst->name() << ": downloading libraries";

    const auto profile = m_inst->getPackProfile()->getProfile();
    auto job = makeUniqueQObjectPtr<NetJob>(
        u"MinecraftUpdate::Libraries(%1)"_s.arg(m_inst->name()),
        LAUNCHER_SERVICES->network());
    job->setStatusSubject(tr("Downloading"), tr("library"), tr("libraries"));

    auto* metacache = LAUNCHER_SERVICES->metacache();
    QList<LibraryPtr> library_pool;
    library_pool.append(profile->getLibraries());
    library_pool.append(profile->getNativeLibraries());
    library_pool.append(profile->getMavenFiles());
    for (const auto& agent : profile->getAgents())
    {
        library_pool.append(agent->library());
    }
    library_pool.append(profile->getMainJar());

    QStringList failed_local_libraries;
    if (!appendArtifactPool(*job, m_inst, metacache, library_pool,
                            failed_local_libraries,
                            m_inst->getLocalLibraryPath()))
    {
        emitFailed(tr("Null jar is specified in the metadata, aborting."));
        return;
    }

    QStringList failed_local_jar_mods;
    if (!appendArtifactPool(*job, m_inst, metacache, profile->getJarMods(),
                            failed_local_jar_mods, m_inst->jarModsDir()))
    {
        emitFailed(tr("Null jar is specified in the metadata, aborting."));
        return;
    }

    if (!failed_local_jar_mods.empty() || !failed_local_libraries.empty())
    {
        const QString failed_all =
            (failed_local_libraries + failed_local_jar_mods).join(u"\n"_s);
        emitFailed(tr("Some artifacts marked as 'local' are missing their "
                      "files:\n%1\n\nYou need to either add the files, or "
                      "remove the packages that require them.\nYou'll have to "
                      "correct this problem manually.")
                       .arg(failed_all));
        return;
    }

    runOwnedJob(Phase::Libraries, std::move(job));
}

void MinecraftUpdate::startFmlLibraries()
{
    if (m_abort)
    {
        emitAborted();
        return;
    }

    m_fml_libs_to_process.clear();
    const auto* components = m_inst->getPackProfile();
    const auto profile = components->getProfile();

    if (!profile->hasTrait(u"legacyFML"_s) ||
        !components->getComponent(u"net.minecraftforge"_s))
    {
        startAssetIndex();
        return;
    }

    const QString version = components->getComponentVersion(u"net.minecraft"_s);
    const QStringList required_libs = legacyFmlLibsForVersion(version);
    if (required_libs.isEmpty())
    {
        startAssetIndex();
        return;
    }

    setStatus(tr("Checking for FML libraries"));
    for (const QString& filename : required_libs)
    {
        if (!QFileInfo::exists(FS::pathCombine(m_inst->libDir(), filename)))
        {
            m_fml_libs_to_process.append(filename);
        }
    }

    if (m_fml_libs_to_process.isEmpty())
    {
        startAssetIndex();
        return;
    }

    auto job = makeUniqueQObjectPtr<NetJob>(u"MinecraftUpdate::FmlLibraries"_s,
                                            LAUNCHER_SERVICES->network());
    job->setStatusSubject(tr("Downloading"), tr("FML library"),
                          tr("FML libraries"));
    auto* metacache = LAUNCHER_SERVICES->metacache();
    const Net::Request::Options options = Net::Request::Option::MakeEternal;
    for (const QString& filename : std::as_const(m_fml_libs_to_process))
    {
        const auto entry = metacache->resolveEntry(u"fmllibs"_s, filename);
        job->addNetAction(Net::Request::makeCached(
            QUrl(QString::fromUtf8(BuildConfig.FMLLIBS_BASE_URL) + filename), entry, options));
    }

    runOwnedJob(Phase::FmlLibraries, std::move(job));
}

void MinecraftUpdate::finishFmlLibraries()
{
    clearCurrentTask();
    if (!m_fml_libs_to_process.isEmpty())
    {
        setStatus(tr("Copying FML libraries, %1 total files")
                      .arg(m_fml_libs_to_process.size()));
        setProgressFormat(QString());
        Q_EMIT details(QString());
        auto* metacache = LAUNCHER_SERVICES->metacache();
        int index = 0;
        for (const QString& filename : std::as_const(m_fml_libs_to_process))
        {
            setProgress(index, m_fml_libs_to_process.size());
            const auto entry = metacache->resolveEntry(u"fmllibs"_s, filename);
            const QString path = FS::pathCombine(m_inst->libDir(), filename);
            if (!FS::ensureFilePathExists(path))
            {
                emitFailed(tr(
                    "Failed creating FML library folder inside the instance."));
                return;
            }
            if (!QFile::copy(entry->getFullPath(), path))
            {
                emitFailed(
                    tr("Failed copying Forge/FML library: %1.").arg(filename));
                return;
            }
            ++index;
        }
        setProgress(index, m_fml_libs_to_process.size());
    }
    startAssetIndex();
}

void MinecraftUpdate::startAssetIndex()
{
    if (m_abort)
    {
        emitAborted();
        return;
    }

    setStatus(tr("Updating assets index"));
    const auto assets =
        m_inst->getPackProfile()->getProfile()->getMinecraftAssets();
    if (!AssetsUtils::isValidAssetsId(assets->id))
    {
        emitFailed(tr("Invalid assets index ID: %1").arg(assets->id));
        return;
    }

    auto job = makeUniqueQObjectPtr<NetJob>(
        u"MinecraftUpdate::AssetIndex(%1)"_s.arg(m_inst->name()),
        LAUNCHER_SERVICES->network());
    job->setStatusSubject(tr("Updating assets index"));

    auto* metacache = LAUNCHER_SERVICES->metacache();
    const auto entry =
        metacache->resolveEntry(u"asset_indexes"_s, assets->id + u".json"_s);
    QByteArray raw_sha1;
    if (!assets->sha1.isEmpty())
    {
        qCDebug(lcMinecraft) << "Asset index SHA1:" << assets->sha1;
        auto raw_res = Net::ChecksumValidator::parseHex(
            QCryptographicHash::Sha1, assets->sha1);
        if (!raw_res)
        {
            emitFailed(
                tr("Invalid asset index checksum: %1").arg(raw_res.error()));
            return;
        }
        raw_sha1 = std::move(raw_res).value();
        entry->setStale(!assetIndexMatchesSha1(entry->getFullPath(), raw_sha1));
    }
    else
    {
        entry->setStale(true);
    }

    auto download = Net::Request::makeCached(QUrl(assets->url), entry);
    if (assets->size > 0)
    {
        download->setExpectedSize(assets->size);
    }
    if (!raw_sha1.isEmpty())
    {
        download->addValidator(
            new Net::ChecksumValidator(QCryptographicHash::Sha1, raw_sha1));
    }
    job->addNetAction(std::move(download));

    qCDebug(lcMinecraft) << m_inst->name() << ": Starting asset index download";
    runOwnedJob(Phase::AssetIndex, std::move(job));
}

void MinecraftUpdate::startAssets()
{
    if (m_abort)
    {
        emitAborted();
        return;
    }

    qCDebug(lcMinecraft) << m_inst->name() << ": Finished asset index download";
    const auto assets =
        m_inst->getPackProfile()->getProfile()->getMinecraftAssets();
    if (!AssetsUtils::isValidAssetsId(assets->id))
    {
        emitFailed(tr("Invalid assets index ID: %1").arg(assets->id));
        return;
    }

    auto* metacache = LAUNCHER_SERVICES->metacache();
    const auto entry =
        metacache->resolveEntry(u"asset_indexes"_s, assets->id + u".json"_s);
    const auto index_res =
        AssetsUtils::loadAssetsIndexJson(assets->id, entry->getFullPath());
    if (!index_res)
    {
        metacache->evictEntry(entry);
        emitFailed(
            tr("Failed to read the assets index: %1").arg(index_res.error()));
        return;
    }

    auto job = index_res.value().getDownloadJob();
    if (!job)
    {
        emitSucceeded();
        return;
    }

    job->setStatusSubject(tr("Downloading"), tr("asset"), tr("assets"));
    runOwnedJob(Phase::Assets, std::move(job));
}

void MinecraftUpdate::onSubtaskSucceeded()
{
    if (isFinished())
    {
        return;
    }
    if (sender() && m_current_task && sender() != m_current_task.data())
    {
        return;
    }

    switch (m_phase)
    {
        case Phase::Components:
            clearCurrentTask();
            if (m_part == Part::Components)
            {
                emitSucceeded();
            }
            else
            {
                startLibraries();
            }
            return;
        case Phase::Libraries:
            clearCurrentTask();
            startFmlLibraries();
            return;
        case Phase::FmlLibraries:
            finishFmlLibraries();
            return;
        case Phase::AssetIndex:
            clearCurrentTask();
            startAssets();
            return;
        case Phase::Assets:
            clearCurrentTask();
            emitSucceeded();
            return;
    }
}

void MinecraftUpdate::onSubtaskFailed(QString error)
{
    if (isFinished())
    {
        return;
    }
    if (sender() && m_current_task && sender() != m_current_task.data())
    {
        return;
    }

    switch (m_phase)
    {
        case Phase::Components:
            clearCurrentTask();
            handleComponentsFailure(error);
            return;
        case Phase::Libraries:
            clearCurrentTask();
            emitFailed(tr("Game update failed: it was impossible to fetch the "
                          "required libraries.\nReason:\n%1")
                           .arg(error));
            return;
        case Phase::FmlLibraries:
        {
            const QString failed_all =
                m_owned_job ? m_owned_job->getFailedFiles().join(u"\n"_s)
                            : QString();
            clearCurrentTask();
            emitFailed(tr("Failed to download the following "
                          "files:\n%1\n\nReason:%2\nPlease try again.")
                           .arg(failed_all, error));
            return;
        }
        case Phase::AssetIndex:
            qCDebug(lcMinecraft)
                << m_inst->name() << ": Failed asset index download";
            clearCurrentTask();
            // Keep going with the local index we already have, if any.
            logWarning(
                tr("Failed to download the assets index:\n%1").arg(error));
            startAssets();
            return;
        case Phase::Assets:
            clearCurrentTask();
            // Missing assets only mean missing sounds/translations; don't block
            // launch.
            logWarning(tr("Failed to download assets:\n%1").arg(error));
            emitSucceeded();
            return;
    }
}

void MinecraftUpdate::onSubtaskAborted()
{
    if (isFinished())
    {
        return;
    }
    if (sender() && m_current_task && sender() != m_current_task.data())
    {
        return;
    }
    m_abort = true;
    clearCurrentTask();
    emitAborted();
}

bool MinecraftUpdate::abort()
{
    if (m_abort)
    {
        return true;
    }
    m_abort = true;
    if (m_current_task && m_current_task->canAbort())
    {
        return m_current_task->abort();
    }
    if (isRunning())
    {
        clearCurrentTask();
        emitAborted();
    }
    return true;
}

bool MinecraftUpdate::canAbort() const
{
    return true;
}

#include "moc_MinecraftUpdate.cpp"
