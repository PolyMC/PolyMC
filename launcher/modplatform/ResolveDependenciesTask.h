// SPDX-License-Identifier: GPL-3.0-only

#pragma once

#include <QList>
#include <QPointer>
#include <QSet>
#include <QString>

#include <optional>

#include "Result.h"
#include "modplatform/ModIndex.h"
#include "modplatform/ModTypes.h"
#include "modplatform/modrinth/ModrinthSource.h"
#include "net/NetJob.h"
#include "tasks/Task.h"

class MinecraftInstance;
class Mod;

// Finds the required dependencies of mods about to be installed, and theirs in
// turn, that aren't installed or picked already. A dependency is looked up on
// the platform and Modrinth source of the mod needing it, or wherever a
// Modrinth-compatible source says it is.
class ResolveDependenciesTask : public Task
{
    Q_OBJECT

public:
    struct Selected
    {
        ModPlatform::IndexedPack pack;
        ModPlatform::IndexedVersion version;
    };

    struct Resolved
    {
        ModPlatform::IndexedPack pack;
        ModPlatform::IndexedVersion version;
        QString required_by;
    };

    // Dependencies to install by hand, if at all
    struct Unresolved
    {
        QString name;
        QString url;
        QString required_by;
        QString reason;
    };

    ResolveDependenciesTask(QList<Selected> selected,
                            MinecraftInstance* instance,
                            QList<Mod*> installed);
    ~ResolveDependenciesTask() override;

    void setTarget(QString mc_version, ModPlatform::ModLoaderTypes loaders);
    const QString& targetMcVersion() const
    {
        return m_minecraft_version;
    }
    ModPlatform::ModLoaderTypes targetLoaders() const
    {
        return m_loaders;
    }

    const QList<Resolved>& resolved() const
    {
        return m_resolved;
    }
    const QList<Unresolved>& unresolved() const
    {
        return m_unresolved;
    }
    // The unresolved dependencies as HTML, with their links
    QString unresolvedText() const;

    bool canAbort() const override
    {
        return true;
    }
    bool abort() override;

protected:
    void executeTask() override;

private:
    struct Pending
    {
        ModPlatform::Dependency dependency;
        ModPlatform::Provider provider;
        Modrinth::Source source;
        QString required_by;
        int depth;
    };

    struct Target
    {
        ModPlatform::Provider provider;
        Modrinth::Source source;
        QString project;
        QString version;
    };

    void queueDependencies(const ModPlatform::IndexedVersion& version,
                           ModPlatform::Provider provider,
                           const Modrinth::Source& source,
                           const QString& parent, int depth);
    [[nodiscard]] Result<Target> findTarget(const Pending& pending) const;
    void processNext();
    void fetchProject();
    void fetchVersions();
    void onVersionFetched();
    void onProjectFetched();
    void onVersionsFetched();
    void finishCurrent(const QString& error);
    void startJob(NetJob::Ptr job,
                  void (ResolveDependenciesTask::*callback)());
    NetJob::Ptr takeSucceededJob(const QString& error);
    QString activePlatform() const;
    bool isCompatible(const ModPlatform::IndexedVersion& version) const;
    void addUnresolved(const Pending& pending, const QString& reason);

    static QString projectKey(ModPlatform::Provider provider,
                              const QString& source, const QString& project);

    QList<Selected> m_selected;
    QPointer<MinecraftInstance> m_instance;
    QList<Mod*> m_installed;

    QString m_minecraft_version;
    ModPlatform::ModLoaderTypes m_loaders;
    QString m_target_mc_version;
    ModPlatform::ModLoaderTypes m_target_loaders = ModPlatform::Unspecified;
    bool m_has_target_override = false;

    QList<Pending> m_pending;
    // Projects installed, picked or looked at already
    QSet<QString> m_known;

    QList<Resolved> m_resolved;
    QList<Unresolved> m_unresolved;

    Pending m_active_pending;
    Target m_active_target;
    ModPlatform::IndexedPack m_active_pack;
    ModPlatform::IndexedVersion m_active_version;
    NetJob::Ptr m_current_job;
    int m_processed_count = 0;
};

Q_DECLARE_TYPEINFO(ResolveDependenciesTask::Selected, Q_RELOCATABLE_TYPE);
Q_DECLARE_TYPEINFO(ResolveDependenciesTask::Resolved, Q_RELOCATABLE_TYPE);
Q_DECLARE_TYPEINFO(ResolveDependenciesTask::Unresolved, Q_RELOCATABLE_TYPE);
