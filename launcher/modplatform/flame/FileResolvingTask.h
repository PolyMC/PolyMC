#pragma once

#include <QByteArray>
#include <QJsonArray>
#include <QJsonObject>
#include <QLatin1StringView>
#include <QNetworkAccessManager>
#include <QUrl>

#include <deque>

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
                               const Flame::Manifest& manifest,
                               bool resolve_modrinth_fallback = true);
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
    void startBatchPost(const QString& job_name, const QUrl& url,
                        QLatin1StringView array_key, const QJsonArray& items,
                        qsizetype limit, const QJsonObject& extra_fields,
                        void (FileResolvingTask::*on_finished)());
    void modrinthCheckFinished();
    void startProjectResolution();
    void onProjectsJobFinished();
    void onStageProgress(qint64 current, qint64 total);
    bool stageAborted();

    QNetworkAccessManager* m_network = nullptr;
    Flame::Manifest m_toProcess;
    bool m_resolve_modrinth_fallback = true;
    int m_stage = 0;
    std::deque<QByteArray> m_stage_responses;
    NetJob::Ptr m_dljob;
};
}  // namespace Flame
