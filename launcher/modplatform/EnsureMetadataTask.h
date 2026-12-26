#pragma once

#include <QByteArray>
#include <QDir>
#include <QHash>
#include <QList>
#include <QMultiHash>
#include <QString>

#include "ModIndex.h"
#include "ModTypes.h"
#include "QObjectPtr.h"
#include "net/NetJob.h"

#include "modplatform/helpers/HashUtils.h"
#include "modplatform/modrinth/ModrinthSource.h"

#include "tasks/ConcurrentTask.h"
#include "tasks/Task.h"

class Resource;
class QDir;

class EnsureMetadataTask : public Task
{
    Q_OBJECT

public:
    // The source is only used with Modrinth
    EnsureMetadataTask(Resource* resource, QDir dir,
                       ModPlatform::Provider provider =
                           ModPlatform::Provider::MODRINTH,
                       Modrinth::Source source = {},
                       ModPlatform::ResourceType type = ModPlatform::Mod);
    EnsureMetadataTask(QList<Resource*>& resources, QDir dir,
                       ModPlatform::Provider provider =
                           ModPlatform::Provider::MODRINTH,
                       Modrinth::Source source = {},
                       ModPlatform::ResourceType type = ModPlatform::Mod);

    ~EnsureMetadataTask() override;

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
    void emitReady(Resource* resource, const QString& key = {},
                   RemoveFromList remove = RemoveFromList::Yes);
    void emitFail(Resource* resource, const QString& key = {},
                  RemoveFromList remove = RemoveFromList::Yes);

    // Hashes and stuff
    Hashing::Hasher::Ptr createNewHash(Resource* resource) const;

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
                        ModPlatform::IndexedVersion& version,
                        Resource* resource, const QString& hash);

Q_SIGNALS:
    void metadataReady(Resource* resource);
    void metadataFailed(Resource* resource);

private:
    QHash<QString, Resource*> m_mods;
    QList<Resource*> m_failed_initial_mods;
    QHash<QObject*, Resource*> m_hash_mods;
    QDir m_index_dir;
    ModPlatform::Provider m_provider;
    Modrinth::Source m_source;
    ModPlatform::ResourceType m_resource_type = ModPlatform::Mod;

    QHash<QString, ModPlatform::IndexedVersion> m_temp_versions;
    unique_qobject_ptr<ConcurrentTask> m_hashing_task;
    NetJob::Ptr m_current_task;
    QByteArray m_response;
    QMultiHash<QString, QString> m_addon_ids;
};
