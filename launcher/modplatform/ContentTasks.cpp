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

#include "ContentTasks.h"

#include <QSet>
#include <list>
#include <utility>

#include "Application.h"
#include "Version.h"
#include "minecraft/MinecraftInstance.h"
#include "minecraft/PackProfile.h"
#include "minecraft/mod/Mod.h"
#include "minecraft/mod/Resource.h"
#include "minecraft/mod/ResourceFolderModel.h"
#include "modplatform/ContentUtils.h"
#include "modplatform/EnsureMetadataTask.h"
#include "modplatform/flame/FlameAPI.h"
#include "modplatform/flame/FlameCheckUpdate.h"
#include "modplatform/modrinth/ModrinthAPI.h"
#include "modplatform/modrinth/ModrinthCheckUpdate.h"
#include "tasks/ConcurrentTask.h"
#include "tasks/SequentialTask.h"

using namespace Qt::StringLiterals;

namespace
{

ModPlatform::Provider otherProvider(ModPlatform::Provider provider) noexcept
{
    return provider == ModPlatform::Provider::MODRINTH
               ? ModPlatform::Provider::FLAME
               : ModPlatform::Provider::MODRINTH;
}

bool hasFlameSupport()
{
    const auto* app = qobject_cast<Application*>(QCoreApplication::instance());
    return app && (app->capabilities() & Application::SupportsFlame);
}

template <typename Ptr>
void abortSubtask(QObject* receiver, Ptr& ptr)
{
    if (ptr)
    {
        auto task = std::move(ptr);
        QObject::disconnect(task.get(), nullptr, receiver, nullptr);
        task->abort();
    }
}

}  // namespace

// --- ContentSearchTask ---

ContentSearchTask::ContentSearchTask(ModPlatform::Provider provider,
                                     Modrinth::Source source,
                                     ModAPI::SearchArgs args, QObject* parent)
    : Task(parent),
      m_provider(provider),
      m_source(std::move(source)),
      m_args(std::move(args))
{
}

ContentSearchTask::~ContentSearchTask()
{
    abortSubtask(this, m_job);
}

bool ContentSearchTask::abort()
{
    if (!isRunning())
    {
        return true;
    }
    abortSubtask(this, m_job);
    emitAborted();
    return true;
}

void ContentSearchTask::executeTask()
{
    m_results.clear();
    m_network_error = false;

    if (m_provider == ModPlatform::Provider::FLAME)
    {
        if (!hasFlameSupport())
        {
            emitFailed(tr("CurseForge requires an API key."));
            return;
        }
        const FlameAPI api;
        ModAPI::SearchArgs args = m_args;
        if (args.sorting.isEmpty())
        {
            args.sorting = u"Featured"_s;
        }
        m_job = api.searchMods(std::move(args), u"Flame"_s);
    }
    else
    {
        const ModrinthAPI api(m_source);
        ModAPI::SearchArgs args = m_args;
        if (args.sorting.isEmpty())
        {
            args.sorting = u"relevance"_s;
        }
        if (args.type == ModAPI::Mod && args.loaders != ModAPI::Unspecified &&
            ModPlatform::filterSupportedLoaders(args.loaders, api) ==
                ModAPI::Unspecified)
        {
            emitFailed(tr("Modrinth does not support the requested mod loader."));
            return;
        }
        m_job = api.searchMods(std::move(args), u"Modrinth"_s);
    }

    connect(m_job.get(), &Task::finished, this,
            &ContentSearchTask::onSearchFinished);
    m_job->start();
}

void ContentSearchTask::onSearchFinished()
{
    auto job = std::move(m_job);
    if (!isRunning())
    {
        return;
    }
    if (job && job->getState() == Task::State::AbortedByUser)
    {
        emitAborted();
        return;
    }
    if (!job || !job->wasSuccessful())
    {
        m_network_error = true;
        emitFailed(job ? job->failReason() : tr("Search request failed."));
        return;
    }

    const ModrinthAPI mr_api(m_source);
    auto parsed = ModPlatform::parseSearchResponse(
        m_provider, job->response(), m_args.type,
        m_provider == ModPlatform::Provider::MODRINTH ? &mr_api : nullptr);
    if (!parsed)
    {
        emitFailed(parsed.error());
        return;
    }

    m_results = std::move(parsed).value();
    emitSucceeded();
}

// --- ContentResolveTask ---

ContentResolveTask::ContentResolveTask(Request request,
                                       MinecraftInstance* instance,
                                       ResourceFolderModel* folder,
                                       QObject* parent)
    : Task(parent),
      m_request(std::move(request)),
      m_instance(instance),
      m_folder(folder)
{
}

ContentResolveTask::~ContentResolveTask()
{
    abortSubtask(this, m_net_job);
    abortSubtask(this, m_dep_task);
}

bool ContentResolveTask::abort()
{
    if (!isRunning())
    {
        return true;
    }
    abortSubtask(this, m_net_job);
    abortSubtask(this, m_dep_task);
    emitAborted();
    return true;
}

bool ContentResolveTask::jobHasNotFoundStatus(const NetJob* job)
{
    if (!job)
    {
        return false;
    }
    const auto failed = job->getFailedActions();
    for (const auto* action : failed)
    {
        if (action && action->httpStatusCode() == 404)
        {
            return true;
        }
    }
    return false;
}

void ContentResolveTask::startNetJob(NetJob::Ptr job,
                                     void (ContentResolveTask::*callback)())
{
    m_net_job = std::move(job);
    connect(m_net_job.get(), &Task::finished, this, callback);
    m_net_job->start();
}

void ContentResolveTask::executeTask()
{
    m_pack = {};
    m_selected_version = {};
    m_resolved_dependencies.clear();
    m_unresolved_dependencies.clear();
    m_not_found = false;
    m_blocked = false;
    m_ambiguous = false;
    m_network_error = false;
    m_blocked_recovery_url.clear();

    m_trimmed_id = m_request.identifier.trimmed();
    if (m_trimmed_id.isEmpty())
    {
        emitFailed(tr("Missing project ID or slug."));
        return;
    }

    if (m_request.provider == ModPlatform::Provider::FLAME)
    {
        if (!hasFlameSupport())
        {
            emitFailed(tr("CurseForge requires an API key."));
            return;
        }
        const FlameAPI api;
        if (ModPlatform::isNumericId(m_trimmed_id))
        {
            startNetJob(api.getProject(m_trimmed_id),
                        &ContentResolveTask::onProjectFinished);
        }
        else
        {
            startNetJob(api.getProjectBySlug(m_trimmed_id, m_request.type),
                        &ContentResolveTask::onFlameSlugFinished);
        }
        return;
    }

    const ModrinthAPI api(m_request.source);
    const QString ref = api.projectReference(m_trimmed_id);
    if (ref.isEmpty())
    {
        emitFailed(tr("Invalid Modrinth project ID or slug: %1")
                       .arg(m_trimmed_id));
        return;
    }
    m_trimmed_id = ref;
    startNetJob(api.getProject(m_trimmed_id),
                &ContentResolveTask::onProjectFinished);
}

NetJob::Ptr ContentResolveTask::takeSucceededNetJob(
    const QString& fallback_error, bool check_not_found)
{
    auto finished = std::move(m_net_job);
    if (!isRunning())
    {
        return nullptr;
    }
    if (finished && finished->getState() == Task::State::AbortedByUser)
    {
        emitAborted();
        return nullptr;
    }
    if (!finished || !finished->wasSuccessful())
    {
        if (check_not_found && jobHasNotFoundStatus(finished.get()))
        {
            m_not_found = true;
            emitFailed(tr("Project '%1' was not found.").arg(m_trimmed_id));
        }
        else
        {
            m_network_error = true;
            emitFailed(finished ? finished->failReason() : fallback_error);
        }
        return nullptr;
    }
    return finished;
}

void ContentResolveTask::onProjectFinished()
{
    auto job =
        takeSucceededNetJob(tr("Failed to fetch project information."), true);
    if (!job)
    {
        return;
    }

    const ModrinthAPI mr_api(m_request.source);
    auto pack_res = ModPlatform::parseProjectResponse(
        m_request.provider, job->response(), m_request.type,
        m_request.provider == ModPlatform::Provider::MODRINTH ? &mr_api
                                                              : nullptr);
    if (!pack_res)
    {
        emitFailed(pack_res.error());
        return;
    }

    m_pack = std::move(pack_res).value();
    fetchVersions();
}

void ContentResolveTask::onFlameSlugFinished()
{
    auto job = takeSucceededNetJob(tr("Failed to look up CurseForge project."));
    if (!job)
    {
        return;
    }

    bool not_found = false;
    auto pack_res = ModPlatform::parseFlameSlugResponse(
        job->response(), m_trimmed_id, m_request.type, &not_found);
    if (!pack_res)
    {
        m_not_found = not_found;
        emitFailed(pack_res.error());
        return;
    }

    m_pack = std::move(pack_res).value();
    fetchVersions();
}

void ContentResolveTask::fetchVersions()
{
    ModAPI::VersionSearchArgs args;
    args.addonId = m_pack.addonId.toString();
    args.type = m_request.type;
    if (m_request.version.trimmed().isEmpty())
    {
        if (!m_request.mc_version.isEmpty())
        {
            args.mcVersions.emplace_back(m_request.mc_version);
        }
        if (m_request.type == ModAPI::Mod)
        {
            args.loaders = m_request.loaders;
        }
    }

    if (m_request.provider == ModPlatform::Provider::FLAME)
    {
        const FlameAPI api;
        startNetJob(api.getVersions(std::move(args)),
                    &ContentResolveTask::onVersionsFinished);
    }
    else
    {
        const ModrinthAPI api(m_request.source);
        startNetJob(api.getVersions(std::move(args)),
                    &ContentResolveTask::onVersionsFinished);
    }
}

void ContentResolveTask::onVersionsFinished()
{
    auto job = takeSucceededNetJob(tr("Failed to fetch project versions."));
    if (!job)
    {
        return;
    }

    if (const auto res = ModPlatform::parseVersionsResponse(
            m_request.provider, job->response(), m_pack, m_instance.data());
        !res)
    {
        emitFailed(res.error());
        return;
    }

    const auto match = ModPlatform::selectBestVersion(
        m_pack, m_request.type, m_request.mc_version, m_request.loaders,
        m_request.version, m_request.release_types);
    if (!match.version)
    {
        if (match.blocked_by_author)
        {
            m_blocked = true;
            if (!m_pack.websiteUrl.isEmpty() && !match.blocked_file_id.isEmpty())
            {
                m_blocked_recovery_url =
                    u"%1/download/%2"_s.arg(m_pack.websiteUrl,
                                            match.blocked_file_id);
            }
        }
        else if (match.ambiguous)
        {
            m_ambiguous = true;
        }
        else
        {
            m_not_found = true;
        }
        emitFailed(match.error);
        return;
    }

    m_selected_version = *match.version;

    if (m_request.type == ModPlatform::Mod && m_request.resolve_dependencies &&
        m_instance)
    {
        if (auto* profile = m_instance->getPackProfile())
        {
            (void)profile->ensureLoaded();
        }
        QList<Mod*> installed;
        if (m_folder && m_folder->kind() == ResourceFolderModel::Kind::Mod)
        {
            installed = m_folder->allMods();
        }
        QList<ResolveDependenciesTask::Selected> selected;
        selected.append({m_pack, m_selected_version});
        m_dep_task = makeUniqueQObjectPtr<ResolveDependenciesTask>(
            std::move(selected), m_instance.data(), std::move(installed));
        m_dep_task->setTarget(m_request.mc_version, m_request.loaders);
        connect(m_dep_task.get(), &Task::finished, this,
                &ContentResolveTask::onDependenciesFinished);
        m_dep_task->start();
        return;
    }

    emitSucceeded();
}

void ContentResolveTask::onDependenciesFinished()
{
    auto dep = std::move(m_dep_task);
    if (!isRunning())
    {
        return;
    }
    if (dep && dep->getState() == Task::State::AbortedByUser)
    {
        emitAborted();
        return;
    }
    if (dep)
    {
        m_resolved_dependencies = dep->resolved();
        m_unresolved_dependencies = dep->unresolved();
    }
    emitSucceeded();
}

// --- ContentUpdateCheckTask ---

ContentUpdateCheckTask::ContentUpdateCheckTask(MinecraftInstance* instance,
                                               ResourceFolderModel* folder,
                                               QList<Resource*> candidates,
                                               Options options, QObject* parent)
    : Task(parent),
      m_instance(instance),
      m_folder(folder),
      m_candidates(std::move(candidates)),
      m_options(std::move(options))
{
}

ContentUpdateCheckTask::~ContentUpdateCheckTask()
{
    abortSubtask(this, m_active_task);
    abortSubtask(this, m_dep_task);
}

bool ContentUpdateCheckTask::hasBlockedUpdates() const noexcept
{
    for (const auto& failed : m_failed_checks)
    {
        if (!failed.recovery_url.isEmpty())
        {
            return true;
        }
    }
    return false;
}

bool ContentUpdateCheckTask::abort()
{
    if (!isRunning())
    {
        return true;
    }
    abortSubtask(this, m_active_task);
    abortSubtask(this, m_dep_task);
    emitAborted();
    return true;
}

void ContentUpdateCheckTask::executeTask()
{
    m_modrinth_to_update.clear();
    m_flame_to_update.clear();
    m_skipped_locked.clear();
    m_unindexed_resources.clear();
    m_failed_metadata.clear();
    m_failed_checks.clear();
    m_failed_checked_resources.clear();
    m_updatable.clear();
    m_unresolved_dependencies.clear();
    m_unresolved_dependencies_text.clear();
    m_checked_count = 0;
    m_network_error = false;

    if (!m_folder)
    {
        emitFailed(tr("Missing content folder model."));
        return;
    }

    QList<Resource*> needs_metadata;
    for (auto* candidate : std::as_const(m_candidates))
    {
        if (!candidate || (m_options.skip_not_installed &&
                           candidate->status() == ModStatus::NotInstalled))
        {
            continue;
        }
        if (!m_options.include_locked && candidate->metadata() &&
            candidate->metadata()->hasDoUpdates() &&
            candidate->metadata()->do_updates == "false"_L1)
        {
            m_skipped_locked.append(candidate);
            continue;
        }
        if (candidate->status() == ModStatus::NoMetadata)
        {
            if (m_options.metadata_provider)
            {
                needs_metadata.append(candidate);
            }
            else
            {
                m_unindexed_resources.append(candidate);
            }
            continue;
        }
        onMetadataEnsured(candidate);
    }

    if (needs_metadata.isEmpty())
    {
        startUpdateChecks();
        return;
    }

    const auto provider = *m_options.metadata_provider;
    if (provider == ModPlatform::Provider::FLAME && !hasFlameSupport())
    {
        emitFailed(tr("CurseForge requires an API key."));
        return;
    }

    auto sequence =
        makeUniqueQObjectPtr<SequentialTask>(nullptr, tr("Looking for metadata"));
    auto ensure_task = makeUniqueQObjectPtr<EnsureMetadataTask>(
        needs_metadata, m_folder->indexDir(), provider,
        provider == ModPlatform::Provider::MODRINTH ? m_options.metadata_source
                                                    : Modrinth::Source{},
        m_options.type);
    connect(ensure_task.get(), &EnsureMetadataTask::metadataReady, this,
            &ContentUpdateCheckTask::onMetadataEnsured);
    connect(ensure_task.get(), &EnsureMetadataTask::metadataFailed, this,
            &ContentUpdateCheckTask::onFirstMetadataFailed);

    sequence->addTask(ensure_task->takeHashingTask());
    sequence->addTask(std::move(ensure_task));

    auto second_try = makeUniqueQObjectPtr<ConcurrentTask>();
    m_second_try_metadata = second_try.get();
    sequence->addTask(std::move(second_try));

    m_active_task = std::move(sequence);
    forwardSubtaskSignals(m_active_task.get());
    connect(m_active_task.get(), &Task::finished, this,
            &ContentUpdateCheckTask::onMetadataPhaseFinished);
    m_active_task->start();
}

Task* ContentUpdateCheckTask::activeProgressTask() const noexcept
{
    if (m_dep_task)
    {
        return m_dep_task.get();
    }
    return m_active_task.get();
}

bool ContentUpdateCheckTask::isMultiStep() const
{
    if (const Task* active = activeProgressTask())
    {
        return active->isMultiStep();
    }

    bool has_modrinth = false;
    bool has_flame = false;
    bool needs_metadata = false;
    for (const auto* candidate : m_candidates)
    {
        if (!candidate || (m_options.skip_not_installed &&
                           candidate->status() == ModStatus::NotInstalled))
        {
            continue;
        }
        if (!m_options.include_locked && candidate->metadata() &&
            candidate->metadata()->hasDoUpdates() &&
            candidate->metadata()->do_updates == "false"_L1)
        {
            continue;
        }
        if (candidate->status() == ModStatus::NoMetadata)
        {
            if (m_options.metadata_provider)
            {
                needs_metadata = true;
            }
            continue;
        }
        if (const auto meta = candidate->metadata())
        {
            if (meta->provider == ModPlatform::Provider::MODRINTH)
            {
                has_modrinth = true;
            }
            else if (meta->provider == ModPlatform::Provider::FLAME)
            {
                has_flame = true;
            }
        }
    }

    if (needs_metadata)
    {
        return true;
    }
    return has_modrinth && has_flame && hasFlameSupport();
}

QString ContentUpdateCheckTask::getStepStatus() const
{
    if (const Task* active = activeProgressTask())
    {
        return active->getStepStatus();
    }
    return Task::getStepStatus();
}

qint64 ContentUpdateCheckTask::getStepProgress() const
{
    if (const Task* active = activeProgressTask())
    {
        return active->getStepProgress();
    }
    return Task::getStepProgress();
}

qint64 ContentUpdateCheckTask::getStepTotalProgress() const
{
    if (const Task* active = activeProgressTask())
    {
        return active->getStepTotalProgress();
    }
    return Task::getStepTotalProgress();
}

QString ContentUpdateCheckTask::getStepProgressFormat() const
{
    if (const Task* active = activeProgressTask())
    {
        return active->getStepProgressFormat();
    }
    return Task::getStepProgressFormat();
}

void ContentUpdateCheckTask::onSubtaskProgressFormat(const QString& format)
{
    m_progress_format = format;
    Q_EMIT progressFormat(format);
}

void ContentUpdateCheckTask::forwardSubtaskSignals(Task* sub)
{
    connect(sub, &Task::status, this, &Task::setStatus);
    connect(sub, &Task::stepStatus, this, &Task::stepStatus);
    connect(sub, &Task::details, this, &Task::details);
    connect(sub, &Task::progress, this, &Task::setProgress);
    connect(sub, &Task::progressFormat, this,
            &ContentUpdateCheckTask::onSubtaskProgressFormat);
}

void ContentUpdateCheckTask::onMetadataEnsured(Resource* resource)
{
    if (!resource || !resource->metadata())
    {
        return;
    }
    switch (resource->metadata()->provider)
    {
        case ModPlatform::Provider::MODRINTH:
            m_modrinth_to_update.append(resource);
            break;
        case ModPlatform::Provider::FLAME:
            m_flame_to_update.append(resource);
            break;
    }
}

void ContentUpdateCheckTask::onFirstMetadataFailed(Resource* resource)
{
    if (!resource || !m_options.try_other_provider || !m_options.metadata_provider ||
        !m_second_try_metadata || !m_folder)
    {
        onMetadataFailed(resource);
        return;
    }

    const auto fallback = otherProvider(*m_options.metadata_provider);
    if (fallback == ModPlatform::Provider::FLAME && !hasFlameSupport())
    {
        onMetadataFailed(resource);
        return;
    }

    auto task = makeUniqueQObjectPtr<EnsureMetadataTask>(
        resource, m_folder->indexDir(), fallback, Modrinth::Source{},
        m_options.type);
    connect(task.get(), &EnsureMetadataTask::metadataReady, this,
            &ContentUpdateCheckTask::onMetadataEnsured);
    connect(task.get(), &EnsureMetadataTask::metadataFailed, this,
            &ContentUpdateCheckTask::onMetadataFailed);
    m_second_try_metadata->addTask(std::move(task));
}

void ContentUpdateCheckTask::onMetadataFailed(Resource* resource)
{
    if (!resource)
    {
        return;
    }
    m_failed_metadata.append(
        {resource, tr("Could not find a matching project on the provider(s).")});
}

void ContentUpdateCheckTask::onMetadataPhaseFinished()
{
    auto task = std::move(m_active_task);
    m_second_try_metadata.clear();
    if (!isRunning())
    {
        return;
    }
    if (task && task->getState() == Task::State::AbortedByUser)
    {
        emitAborted();
        return;
    }
    startUpdateChecks();
}

void ContentUpdateCheckTask::startUpdateChecks()
{
    qsizetype skipped_flame_count = 0;
    if (!m_flame_to_update.isEmpty() && !hasFlameSupport())
    {
        skipped_flame_count = m_flame_to_update.size();
        for (auto* res : std::as_const(m_flame_to_update))
        {
            if (res)
            {
                m_failed_checked_resources.insert(res);
            }
            m_failed_checks.append(
                {res, tr("CurseForge requires an API key."), {}});
        }
        m_flame_to_update.clear();
    }

    if (m_modrinth_to_update.isEmpty() && m_flame_to_update.isEmpty())
    {
        m_checked_count = skipped_flame_count;
        emitSucceeded();
        return;
    }

    std::list<Version> versions;
    const QString mc_ver = ModPlatform::instanceMcVersion(m_instance.data());
    if (!mc_ver.isEmpty())
    {
        versions.emplace_back(mc_ver);
    }
    const auto loaders = m_options.type == ModPlatform::Mod
                             ? ModPlatform::instanceModLoaders(m_instance.data())
                             : ModPlatform::ModLoaderTypes();

    auto check_sequence =
        makeUniqueQObjectPtr<SequentialTask>(nullptr, tr("Checking for updates"));
    m_modrinth_check.clear();
    m_flame_check.clear();

    if (!m_modrinth_to_update.isEmpty())
    {
        auto task = makeUniqueQObjectPtr<ModrinthCheckUpdate>(
            m_modrinth_to_update, versions, loaders, m_folder.data(),
            m_options.type);
        m_modrinth_check = task.get();
        connect(task.get(), &CheckUpdateTask::checkFailed, this,
                &ContentUpdateCheckTask::onCheckFailed);
        check_sequence->addTask(std::move(task));
    }

    if (!m_flame_to_update.isEmpty())
    {
        auto task = makeUniqueQObjectPtr<FlameCheckUpdate>(
            m_flame_to_update, versions, loaders, m_folder.data(),
            m_options.type);
        m_flame_check = task.get();
        connect(task.get(), &CheckUpdateTask::checkFailed, this,
                &ContentUpdateCheckTask::onCheckFailed);
        check_sequence->addTask(std::move(task));
    }

    m_checked_count = m_modrinth_to_update.size() + m_flame_to_update.size() +
                      skipped_flame_count;
    m_active_task = std::move(check_sequence);
    forwardSubtaskSignals(m_active_task.get());
    connect(m_active_task.get(), &Task::finished, this,
            &ContentUpdateCheckTask::onChecksFinished);
    m_active_task->start();
}

void ContentUpdateCheckTask::onCheckFailed(Resource* resource, QString reason,
                                           QUrl recovery_url)
{
    if (resource)
    {
        m_failed_checked_resources.insert(resource);
    }
    m_failed_checks.append(
        {resource, std::move(reason), std::move(recovery_url)});
}

void ContentUpdateCheckTask::onChecksFinished()
{
    auto task = std::move(m_active_task);
    if (!isRunning())
    {
        return;
    }
    if (task && task->getState() == Task::State::AbortedByUser)
    {
        emitAborted();
        return;
    }
    if (task && !task->wasSuccessful())
    {
        m_network_error = true;
        emitFailed(task->failReason());
        return;
    }

    if (task)
    {
        for (const QString& warning : task->warnings())
        {
            logWarning(warning);
        }
    }

    if (m_modrinth_check)
    {
        auto updates = m_modrinth_check->getUpdatable();
        for (auto& item : updates)
        {
            m_updatable.push_back(std::move(item));
        }
    }
    if (m_flame_check)
    {
        auto updates = m_flame_check->getUpdatable();
        for (auto& item : updates)
        {
            m_updatable.push_back(std::move(item));
        }
    }
    m_modrinth_check.clear();
    m_flame_check.clear();

    if (m_options.resolve_dependencies)
    {
        if (auto dep = createDependencyTask())
        {
            m_dep_task = std::move(dep);
            forwardSubtaskSignals(m_dep_task.get());
            connect(m_dep_task.get(), &Task::finished, this,
                    &ContentUpdateCheckTask::onDependenciesFinished);
            m_dep_task->start();
            return;
        }
    }

    emitSucceeded();
}

unique_qobject_ptr<ResolveDependenciesTask>
ContentUpdateCheckTask::createDependencyTask() const
{
    if (m_options.type != ModPlatform::Mod || m_updatable.empty() ||
        !m_instance || !m_folder ||
        m_folder->kind() != ResourceFolderModel::Kind::Mod)
    {
        return nullptr;
    }

    QList<ResolveDependenciesTask::Selected> selected;
    for (const auto& item : m_updatable)
    {
        if (item.download)
        {
            selected.append(
                {item.download->getPack(), item.download->getVersion()});
        }
    }
    if (selected.isEmpty())
    {
        return nullptr;
    }
    return makeUniqueQObjectPtr<ResolveDependenciesTask>(
        std::move(selected), m_instance.data(), m_folder->allMods());
}

void ContentUpdateCheckTask::applyResolvedDependencies(
    const ResolveDependenciesTask& dep)
{
    if (!m_folder)
    {
        return;
    }

    QSet<QString> existing;
    for (const auto& item : m_updatable)
    {
        if (item.download)
        {
            existing.insert(ModPlatform::projectDedupKey(item.download->getPack()));
        }
    }

    for (const auto& dependency : dep.resolved())
    {
        const QString key = ModPlatform::projectDedupKey(dependency.pack);
        if (existing.contains(key))
        {
            continue;
        }
        existing.insert(key);

        auto download = makeUniqueQObjectPtr<ModDownloadTask>(
            dependency.pack, dependency.version, m_folder.data());
        const QString version = dependency.version.version_number.isEmpty()
                                    ? dependency.version.version
                                    : dependency.version.version_number;
        CheckUpdateTask::UpdatableMod info(
            dependency.pack.name, {}, {}, version, dependency.version.changelog,
            dependency.pack.provider, std::move(download));
        info.required_by = dependency.required_by;
        if (!dependency.pack.apiUrl.isEmpty())
        {
            const auto source = Modrinth::findSource(dependency.pack.apiUrl);
            info.source_name =
                source ? source->displayName() : dependency.pack.apiUrl;
        }
        m_updatable.push_back(std::move(info));
    }

    m_unresolved_dependencies = dep.unresolved();
    m_unresolved_dependencies_text = dep.unresolvedText();
}

void ContentUpdateCheckTask::onDependenciesFinished()
{
    auto dep = std::move(m_dep_task);
    if (!isRunning())
    {
        return;
    }
    if (dep && dep->getState() == Task::State::AbortedByUser)
    {
        emitAborted();
        return;
    }
    if (dep)
    {
        applyResolvedDependencies(*dep);
    }

    emitSucceeded();
}

#include "moc_ContentTasks.cpp"
