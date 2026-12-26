#pragma once

#include <QByteArray>
#include <QDir>
#include <QHash>
#include <QList>
#include <QMultiHash>
#include <QString>

#include "ModIndex.h"
#include "QObjectPtr.h"
#include "net/NetJob.h"

#include "modplatform/helpers/HashUtils.h"
#include "modplatform/modrinth/ModrinthSource.h"

#include "tasks/ConcurrentTask.h"
#include "tasks/Task.h"

class Mod;
class QDir;

class EnsureMetadataTask : public Task
{
    Q_OBJECT

public:
    // The source is only used with Modrinth
    EnsureMetadataTask(Mod*, QDir,
                       ModPlatform::Provider = ModPlatform::Provider::MODRINTH,
                       Modrinth::Source = {});
    EnsureMetadataTask(QList<Mod*>&, QDir,
                       ModPlatform::Provider = ModPlatform::Provider::MODRINTH,
                       Modrinth::Source = {});

    ~EnsureMetadataTask();

    Task::Ptr takeHashingTask()
    {
        return std::move(m_hashing_task);
    }

public Q_SLOTS:
    bool abort() override;
protected Q_SLOTS:
    void executeTask() override;

private:
    // FIXME: Move to their own namespace
    NetJob::Ptr modrinthVersionsTask();
    NetJob::Ptr modrinthProjectsTask();

    NetJob::Ptr flameVersionsTask();
    NetJob::Ptr flameProjectsTask();

    // Helpers
    enum class RemoveFromList
    {
        Yes,
        No
    };
    void emitReady(Mod*, QString key = {},
                   RemoveFromList = RemoveFromList::Yes);
    void emitFail(Mod*, QString key = {}, RemoveFromList = RemoveFromList::Yes);

    // Hashes and stuff
    Hashing::Hasher::Ptr createNewHash(Mod*);

    void onHashSucceeded();
    void onHashFailed();
    void invalidateLeftover();
    void onVersionTaskFinished();
    void onProjectTaskFinished();
    void onVersionTaskProgress(qint64 current, qint64 total);
    void onProjectTaskProgress(qint64 current, qint64 total);
    void onModrinthVersionsReceived();
    void onModrinthProjectsReceived();
    void onFlameVersionsReceived();
    void onFlameProjectsReceived();

    void updateMetadata(ModPlatform::IndexedPack& pack,
                        ModPlatform::IndexedVersion& ver, Mod* mod,
                        const QString& hash);

Q_SIGNALS:
    void metadataReady(Mod*);
    void metadataFailed(Mod*);

private:
    QHash<QString, Mod*> m_mods;
    QList<Mod*> m_failed_initial_mods;
    QHash<QObject*, Mod*> m_hash_mods;
    QDir m_index_dir;
    ModPlatform::Provider m_provider;
    Modrinth::Source m_source;

    QHash<QString, ModPlatform::IndexedVersion> m_temp_versions;
    unique_qobject_ptr<ConcurrentTask> m_hashing_task;
    NetJob::Ptr m_current_task;
    QByteArray m_response;
    QMultiHash<QString, QString> m_addon_ids;
};
