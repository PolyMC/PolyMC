#pragma once

#include "net/Mode.h"
#include "tasks/Task.h"

#include <QHash>
#include <QPointer>
#include <QString>

#include <cstddef>
#include <vector>

class PackProfile;

class ComponentUpdateTask : public Task
{
    Q_OBJECT
public:
    explicit ComponentUpdateTask(Net::Mode netmode, PackProfile* profile,
                                 QObject* parent = nullptr);
    ~ComponentUpdateTask() override;

protected:
    void executeTask() override;

private Q_SLOTS:
    void onRemoteLoadSucceeded();
    void onRemoteLoadFailed(const QString& msg);
    void onRemoteLoadAborted();
    void onRemoteLoadProgress(qint64 current, qint64 total);

private:
    enum class Phase
    {
        RefreshIndex,
        LoadComponents,
        Resolve
    };

    struct WatchedLoad
    {
        QPointer<Task> m_task;
        QString m_uid;
        QString m_error;
        bool m_finished = false;
        bool m_succeeded = false;
    };

    void advance();
    bool startIndexRefresh();
    bool startComponentLoads();
    bool runResolutionStep();

    void watchRemoteLoad(Task* task, const QString& uid);
    void clearWatchedLoads();
    void updateRemoteProgress();
    void finishWatchedLoad(size_t index, bool succeeded, const QString& error,
                           bool fallback);

    PackProfile* m_profile = nullptr;
    Net::Mode m_netmode = Net::Mode::Offline;
    Phase m_phase = Phase::RefreshIndex;
    int m_resolution_rounds = 0;

    std::vector<WatchedLoad> m_watched;
    QHash<const QObject*, size_t> m_task_to_watched;
    size_t m_pending_loads = 0;
};
