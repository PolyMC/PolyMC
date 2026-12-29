#pragma once

#include <QElapsedTimer>
#include <QHash>
#include <QObject>
#include <QPointer>
#include <QQueue>
#include <QSet>
#include <QString>

#include "tasks/Task.h"

class ConcurrentTask : public Task
{
    Q_OBJECT
public:
    explicit ConcurrentTask(QObject* parent = nullptr,
                            const QString& name = QStringLiteral(""),
                            int concurrency = 6);
    ~ConcurrentTask() override = default;

    bool canAbort() const override
    {
        return true;
    }

    inline bool isMultiStep() const override
    {
        return m_total_max_size == 1 &&
               (isRunning() ? m_total_size : m_queue.size()) > 1;
    }
    qint64 getStepProgress() const override;
    qint64 getStepTotalProgress() const override;

    inline QString getStepStatus() const override
    {
        return m_total_max_size == 1 ? m_step_status : m_status;
    }
    QString getStepProgressFormat() const override
    {
        return m_total_max_size == 1 ? m_step_progress_format
                                     : m_progress_format;
    }

    qint64 expectedSize() const override;
    bool reportsByteProgress() const override;

    void setStatusSubject(const QString& action, const QString& singular = {},
                          const QString& plural = {});

    void addTask(Task::Ptr task);

public Q_SLOTS:
    bool abort() override;

protected Q_SLOTS:
    void executeTask() override;

    virtual void startNext();

    void subTaskSucceeded(Task* task);
    void subTaskFailed(Task* task, const QString& msg);
    void subTaskStatus(const QString& msg);
    void subTaskProgress(qint64 current, qint64 total);
    void subTaskProgressFormat(const QString& format);
    void subTaskDetails(Task* task, const QString& text);

protected:
    struct SubtaskProgress
    {
        qint64 weight = 1000;
        qint64 contributed = 0;
        qint64 lastbytes = 0;
        qint64 totalbytes = 0;
        bool knownsize = false;
        bool tracksbytes = false;
    };

    void setStepStatus(const QString& status)
    {
        m_step_status = status;
        Q_EMIT stepStatus(status);
    }

    virtual void updateState();
    void updateProgress();
    void updateSummaryStatus();
    void emitTransferDetails(bool force);
    void requeueFailedTask(Task* task);
    void addRunningTask(Task::Ptr task);
    void finalizeSubtaskProgress(Task* task);

protected:
    QString m_name;
    QString m_step_status;
    QString m_step_progress_format;
    QString m_custom_status;
    QString m_auto_status;
    QString m_status_action;
    QString m_status_singular;
    QString m_status_plural;

    QQueue<Task*> m_queue;

    QSet<Task*> m_doing;
    QSet<Task*> m_done;
    QSet<Task*> m_failed;
    QHash<Task*, SubtaskProgress> m_subtask_progress;

    int m_total_max_size;
    int m_total_size = 0;

    qint64 m_stepProgress = 0;
    qint64 m_stepTotalProgress = 100;

    bool m_aborted = false;
    bool m_use_byte_weights = false;
    bool m_tracks_bytes = false;

    qint64 m_total_weight = 0;
    qint64 m_completed_weight = 0;
    qint64 m_active_weight = 0;

    qint64 m_known_total_bytes = 0;
    qint64 m_completed_bytes = 0;
    qint64 m_active_bytes = 0;
    qint64 m_network_bytes = 0;
    int m_unknown_size_count = 0;

    QElapsedTimer m_progress_timer;
    qint64 m_last_emit_ms = -1000;
    qint64 m_last_speed_ms = 0;
    qint64 m_last_speed_bytes = 0;
    qint64 m_smoothed_speed = 0;

    Task* m_details_owner = nullptr;
    Task* m_single_task = nullptr;
    Task* m_last_failed = nullptr;

private Q_SLOTS:
    void onSubTaskSucceeded();
    void onSubTaskFailed(const QString& msg);
    void onSubTaskAborted();
    void onSubTaskDetails(const QString& details);

private:
    struct StartNextCall
    {
        ConcurrentTask* m_self;
        quint64 m_generation;
        void operator()() const
        {
            m_self->startNextForGeneration(m_generation);
        }
    };

    struct StartQueuedTaskCall
    {
        ConcurrentTask* m_self;
        QPointer<Task> m_task;
        quint64 m_generation;
        void operator()() const
        {
            m_self->startQueuedTask(m_task, m_generation);
        }
    };

    void startNextForGeneration(quint64 generation);
    void startQueuedTask(QPointer<Task> task, quint64 generation);
    void updateTransferSpeed(qint64 elapsed);

    quint64 m_runGeneration = 0;
};
