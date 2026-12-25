#pragma once

#include "Version.h"
#include "minecraft/mod/Mod.h"
#include "minecraft/mod/ModFolderModel.h"
#include "modplatform/CheckUpdateTask.h"
#include "modplatform/ModAPI.h"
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
    ModrinthCheckUpdate(const QList<Mod*>& mods,
                        const std::list<Version>& mcVersions,
                        ModAPI::ModLoaderTypes loaders,
                        std::shared_ptr<ModFolderModel> mods_folder)
        : CheckUpdateTask(mods, mcVersions, loaders, std::move(mods_folder))
    {
    }

    ~ModrinthCheckUpdate() override;

public slots:
    bool abort() override;

protected slots:
    void executeTask() override;

private:
    struct SourceBatch
    {
        Modrinth::Source source;
        QHash<QString, Mod*> mappings;
    };

    void clearState();
    void startSourceChecks();
    void checkNextSource();
    void onHashingFinished();
    void onHashingProgress(qint64 current, qint64 total);
    void onSourceJobFinished();
    void onSourceJobProgress(qint64 current, qint64 total);
    QString parseLatestVersions(const QByteArray& response,
                                const QHash<QString, Mod*>& mappings,
                                const QString& format,
                                const Modrinth::Source& source);

    Task::Ptr m_current_task;
    QList<QPair<Mod*, Hashing::Hasher::Ptr>> m_hashers;
    QHash<QString, Mod*> m_mappings;
    QString m_hash_format;
    QList<SourceBatch> m_pending_sources;
    std::shared_ptr<QByteArray> m_response;
    QStringList m_errors;
    bool m_had_hashing = false;
    int m_total_sources = 0;
    int m_done_sources = 0;
};
