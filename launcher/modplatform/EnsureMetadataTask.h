#pragma once

#include <QByteArray>
#include <QDir>
#include <QHash>
#include <QList>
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

    Task::Ptr getHashingTask()
    {
        return m_hashing_task;
    }

public slots:
    bool abort() override;
protected slots:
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
    QString getExistingHash(Mod*);

    void onHashSucceeded();
    void onHashFailed();
    void invalidateLeftover();
    void onVersionTaskFinished();
    void onProjectTaskFinished();
    void onModrinthVersionsReceived();
    void onModrinthProjectsReceived();
    void onFlameVersionsReceived();
    void onFlameProjectsReceived();

private slots:
    void modrinthCallback(ModPlatform::IndexedPack& pack,
                          ModPlatform::IndexedVersion& ver, Mod*);
    void flameCallback(ModPlatform::IndexedPack& pack,
                       ModPlatform::IndexedVersion& ver, Mod*);

signals:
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
    shared_qobject_ptr<ConcurrentTask> m_hashing_task;
    NetJob::Ptr m_current_task;
    QByteArray m_response;
    QHash<QString, QString> m_addon_ids;
};
