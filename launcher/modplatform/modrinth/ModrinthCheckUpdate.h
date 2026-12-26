#pragma once

#include "Version.h"
#include "minecraft/mod/Resource.h"
#include "minecraft/mod/ResourceFolderModel.h"
#include "modplatform/CheckUpdateTask.h"
#include "modplatform/ModTypes.h"
#include "modplatform/helpers/HashUtils.h"
#include "modplatform/modrinth/ModrinthSource.h"
#include "tasks/Task.h"

#include <QByteArray>
#include <QHash>
#include <QList>
#include <QPair>
#include <QString>
#include <QStringList>

#include <list>
#include <memory>

class ModrinthCheckUpdate : public CheckUpdateTask
{
    Q_OBJECT

public:
    ModrinthCheckUpdate(const QList<Resource*>& resources,
                        const std::list<Version>& versions,
                        ModPlatform::ModLoaderTypes loaders,
                        ResourceFolderModel* folder,
                        ModPlatform::ResourceType type = ModPlatform::Mod)
        : CheckUpdateTask(resources, versions, loaders, folder, type)
    {
    }

    ~ModrinthCheckUpdate() override;

public Q_SLOTS:
    bool abort() override;

protected Q_SLOTS:
    void executeTask() override;

private:
    struct SourceBatch
    {
        Modrinth::Source source;
        QHash<QString, Resource*> mappings;
    };

    void clearState();
    void startSourceChecks();
    void checkNextSource();
    void onHashingFinished();
    void onHashingProgress(qint64 current, qint64 total);
    void onSourceJobFinished();
    void onSourceJobProgress(qint64 current, qint64 total);
    QString parseLatestVersions(const QByteArray& response,
                                const QHash<QString, Resource*>& mappings,
                                const QString& format,
                                const Modrinth::Source& source);

    Task::Ptr m_current_task;
    QList<QPair<Resource*, Hashing::Hasher*>> m_hashers;
    QHash<QString, Resource*> m_mappings;
    QString m_hash_format;
    QList<SourceBatch> m_pending_sources;
    std::shared_ptr<QByteArray> m_response;
    QStringList m_errors;
    bool m_had_hashing = false;
    int m_total_sources = 0;
    int m_done_sources = 0;
};
