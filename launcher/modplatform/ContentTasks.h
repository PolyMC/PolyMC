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

#include <QList>
#include <QPointer>
#include <QSet>
#include <QString>
#include <QUrl>

#include <optional>
#include <vector>

#include "ModDownloadTask.h"
#include "QObjectPtr.h"
#include "modplatform/CheckUpdateTask.h"
#include "modplatform/ModAPI.h"
#include "modplatform/ModIndex.h"
#include "modplatform/ModTypes.h"
#include "modplatform/ResolveDependenciesTask.h"
#include "modplatform/modrinth/ModrinthSource.h"
#include "net/NetJob.h"
#include "tasks/Task.h"

class ConcurrentTask;
class FlameCheckUpdate;
class MinecraftInstance;
class ModrinthCheckUpdate;
class Resource;
class ResourceFolderModel;

class ContentSearchTask final : public Task
{
    Q_OBJECT
public:
    ContentSearchTask(ModPlatform::Provider provider, Modrinth::Source source,
                      ModAPI::SearchArgs args, QObject* parent = nullptr);
    ~ContentSearchTask() override;

    [[nodiscard]] const QList<ModPlatform::IndexedPack>& results() const noexcept
    {
        return m_results;
    }
    [[nodiscard]] bool isNetworkError() const noexcept
    {
        return m_network_error;
    }

    bool canAbort() const override
    {
        return true;
    }
    bool abort() override;

protected:
    void executeTask() override;

private Q_SLOTS:
    void onSearchFinished();

private:
    ModPlatform::Provider m_provider;
    Modrinth::Source m_source;
    ModAPI::SearchArgs m_args;
    NetJob::Ptr m_job;
    QList<ModPlatform::IndexedPack> m_results;
    bool m_network_error = false;
};

class ContentResolveTask final : public Task
{
    Q_OBJECT
public:
    struct Request
    {
        ModPlatform::Provider provider = ModPlatform::Provider::MODRINTH;
        Modrinth::Source source;
        ModPlatform::ResourceType type = ModPlatform::Mod;
        QString identifier;
        QString version;
        QString mc_version;
        ModPlatform::ModLoaderTypes loaders = ModPlatform::Unspecified;
        ModPlatform::ReleaseTypes release_types;
        bool resolve_dependencies = true;
    };

    ContentResolveTask(Request request, MinecraftInstance* instance,
                       ResourceFolderModel* folder, QObject* parent = nullptr);
    ~ContentResolveTask() override;

    [[nodiscard]] const ModPlatform::IndexedPack& pack() const noexcept
    {
        return m_pack;
    }
    [[nodiscard]] const ModPlatform::IndexedVersion& version() const noexcept
    {
        return m_selected_version;
    }
    [[nodiscard]] const QList<ResolveDependenciesTask::Resolved>&
    resolvedDependencies() const noexcept
    {
        return m_resolved_dependencies;
    }
    [[nodiscard]] const QList<ResolveDependenciesTask::Unresolved>&
    unresolvedDependencies() const noexcept
    {
        return m_unresolved_dependencies;
    }
    [[nodiscard]] bool isNotFound() const noexcept
    {
        return m_not_found;
    }
    [[nodiscard]] bool isBlocked() const noexcept
    {
        return m_blocked;
    }
    [[nodiscard]] bool isAmbiguous() const noexcept
    {
        return m_ambiguous;
    }
    [[nodiscard]] bool isNetworkError() const noexcept
    {
        return m_network_error;
    }
    [[nodiscard]] const QString& blockedRecoveryUrl() const noexcept
    {
        return m_blocked_recovery_url;
    }

    bool canAbort() const override
    {
        return true;
    }
    bool abort() override;

protected:
    void executeTask() override;

private Q_SLOTS:
    void onProjectFinished();
    void onFlameSlugFinished();
    void onVersionsFinished();
    void onDependenciesFinished();

private:
    void fetchVersions();
    void startNetJob(NetJob::Ptr job,
                     void (ContentResolveTask::*callback)());
    [[nodiscard]] NetJob::Ptr takeSucceededNetJob(
        const QString& fallback_error, bool check_not_found = false);
    [[nodiscard]] static bool jobHasNotFoundStatus(const NetJob* job);

    Request m_request;
    QPointer<MinecraftInstance> m_instance;
    QPointer<ResourceFolderModel> m_folder;
    QString m_trimmed_id;

    NetJob::Ptr m_net_job;
    unique_qobject_ptr<ResolveDependenciesTask> m_dep_task;

    ModPlatform::IndexedPack m_pack;
    ModPlatform::IndexedVersion m_selected_version;
    QList<ResolveDependenciesTask::Resolved> m_resolved_dependencies;
    QList<ResolveDependenciesTask::Unresolved> m_unresolved_dependencies;

    bool m_not_found = false;
    bool m_blocked = false;
    bool m_ambiguous = false;
    bool m_network_error = false;
    QString m_blocked_recovery_url;
};

class ContentUpdateCheckTask final : public Task
{
    Q_OBJECT
public:
    struct Options
    {
        ModPlatform::ResourceType type = ModPlatform::Mod;
        std::optional<ModPlatform::Provider> metadata_provider;
        Modrinth::Source metadata_source;
        bool try_other_provider = false;
        bool resolve_dependencies = true;
        bool include_locked = false;
        bool skip_not_installed = false;
    };

    struct FailedCheck
    {
        Resource* resource = nullptr;
        QString reason;
        QUrl recovery_url;
    };

    struct FailedMetadata
    {
        Resource* resource = nullptr;
        QString reason;
    };

    ContentUpdateCheckTask(MinecraftInstance* instance,
                           ResourceFolderModel* folder,
                           QList<Resource*> candidates, Options options,
                           QObject* parent = nullptr);
    ~ContentUpdateCheckTask() override;

    [[nodiscard]] std::vector<CheckUpdateTask::UpdatableMod>&
    updatable() noexcept
    {
        return m_updatable;
    }
    [[nodiscard]] const std::vector<CheckUpdateTask::UpdatableMod>&
    updatable() const noexcept
    {
        return m_updatable;
    }
    [[nodiscard]] const QList<FailedCheck>& failedChecks() const noexcept
    {
        return m_failed_checks;
    }
    [[nodiscard]] const QList<FailedMetadata>& failedMetadata() const noexcept
    {
        return m_failed_metadata;
    }
    [[nodiscard]] const QList<Resource*>& skippedLocked() const noexcept
    {
        return m_skipped_locked;
    }
    [[nodiscard]] const QList<Resource*>& unindexedResources() const noexcept
    {
        return m_unindexed_resources;
    }
    [[nodiscard]] const QList<ResolveDependenciesTask::Unresolved>&
    unresolvedDependencies() const noexcept
    {
        return m_unresolved_dependencies;
    }
    [[nodiscard]] const QString& unresolvedDependenciesText() const noexcept
    {
        return m_unresolved_dependencies_text;
    }
    [[nodiscard]] qsizetype checkedCount() const noexcept
    {
        return m_checked_count;
    }
    [[nodiscard]] qsizetype succeededCheckCount() const noexcept
    {
        const qsizetype failed = m_failed_checked_resources.size();
        return m_checked_count > failed ? m_checked_count - failed : 0;
    }
    [[nodiscard]] bool isNetworkError() const noexcept
    {
        return m_network_error;
    }
    [[nodiscard]] bool hasBlockedUpdates() const noexcept;

    bool isMultiStep() const override;
    QString getStepStatus() const override;
    qint64 getStepProgress() const override;
    qint64 getStepTotalProgress() const override;
    QString getStepProgressFormat() const override;

    [[nodiscard]] unique_qobject_ptr<ResolveDependenciesTask>
    createDependencyTask() const;
    void applyResolvedDependencies(const ResolveDependenciesTask& dep);

    bool canAbort() const override
    {
        return true;
    }
    bool abort() override;

protected:
    void executeTask() override;

private Q_SLOTS:
    void onMetadataEnsured(Resource* resource);
    void onFirstMetadataFailed(Resource* resource);
    void onMetadataFailed(Resource* resource);
    void onMetadataPhaseFinished();
    void onCheckFailed(Resource* resource, QString reason, QUrl recovery_url);
    void onChecksFinished();
    void onDependenciesFinished();
    void onSubtaskProgressFormat(const QString& format);

private:
    [[nodiscard]] Task* activeProgressTask() const noexcept;
    void forwardSubtaskSignals(Task* sub);
    void startUpdateChecks();

    QPointer<MinecraftInstance> m_instance;
    QPointer<ResourceFolderModel> m_folder;
    QList<Resource*> m_candidates;
    Options m_options;

    QList<Resource*> m_modrinth_to_update;
    QList<Resource*> m_flame_to_update;
    QList<Resource*> m_skipped_locked;
    QList<Resource*> m_unindexed_resources;
    QList<FailedMetadata> m_failed_metadata;
    QList<FailedCheck> m_failed_checks;
    QSet<Resource*> m_failed_checked_resources;
    std::vector<CheckUpdateTask::UpdatableMod> m_updatable;
    QList<ResolveDependenciesTask::Unresolved> m_unresolved_dependencies;
    QString m_unresolved_dependencies_text;
    qsizetype m_checked_count = 0;
    bool m_network_error = false;

    Task::Ptr m_active_task;
    QPointer<ConcurrentTask> m_second_try_metadata;
    QPointer<ModrinthCheckUpdate> m_modrinth_check;
    QPointer<FlameCheckUpdate> m_flame_check;
    unique_qobject_ptr<ResolveDependenciesTask> m_dep_task;
};
