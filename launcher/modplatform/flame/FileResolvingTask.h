#pragma once

#include <QByteArray>
#include <QHash>
#include <QList>
#include <QMap>
#include <QNetworkAccessManager>
#include <QVector>

#include <memory>

#include "QObjectPtr.h"
#include "tasks/Task.h"
#include "net/NetJob.h"
#include "PackManifest.h"

namespace Flame
{
class FileResolvingTask : public Task
{
    Q_OBJECT
public:
    explicit FileResolvingTask(QNetworkAccessManager* network,
                               const Flame::Manifest& manifest);
    virtual ~FileResolvingTask();

    bool canAbort() const override
    {
        return true;
    }
    bool abort() override;

    const Flame::Manifest& getResults() const
    {
        return m_toProcess;
    }

protected:
    virtual void executeTask() override;

protected Q_SLOTS:
    void netJobFinished();

private: /* data */
    QNetworkAccessManager* m_network = nullptr;
    Flame::Manifest m_toProcess;
    std::shared_ptr<QByteArray> result;
    NetJob::Ptr m_dljob;

    void onModrinthDownloadSucceeded();
    void modrinthCheckFinished();
    void onSlugJobFinished();
    void onStageProgress(qint64 current, qint64 total);
    bool stageAborted();

    int m_stage = 0;
    QHash<QObject*, File*> m_modrinthDownloads;
    QMap<File*, std::shared_ptr<QByteArray>> blockedProjects;
    QList<File*> m_blocked;
    QVector<QByteArray> m_slugs;
};
}  // namespace Flame
