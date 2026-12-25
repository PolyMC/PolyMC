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
    explicit FileResolvingTask(
        const shared_qobject_ptr<QNetworkAccessManager>& network,
        Flame::Manifest& toProcess);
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

protected slots:
    void netJobFinished();

private: /* data */
    shared_qobject_ptr<QNetworkAccessManager> m_network;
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
