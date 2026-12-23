#pragma once

#include <QHash>
#include <QObject>
#include <QQueue>
#include <QString>

#include "tasks/Task.h"

class ConcurrentTask : public Task
{
    Q_OBJECT
public:
    explicit ConcurrentTask(QObject* parent = nullptr, QString task_name = "",
                            int max_concurrent = 6);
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

    void addTask(Task::Ptr task);

public slots:
    bool abort() override;

protected slots:
    void executeTask() override;

    virtual void startNext();

    void subTaskSucceeded(Task::Ptr);
    void subTaskFailed(Task::Ptr, const QString& msg);
    void subTaskStatus(const QString& msg);
    void subTaskProgress(qint64 current, qint64 total);
    void subTaskDetails(Task* task, const QString& details);

protected:
    void setStepStatus(QString status)
    {
        m_step_status = status;
        emit stepStatus(status);
    };

    virtual void updateState();

protected:
    QString m_name;
    QString m_step_status;

    QQueue<Task::Ptr> m_queue;

    QHash<Task*, Task::Ptr> m_doing;
    QHash<Task*, Task::Ptr> m_done;
    QHash<Task*, Task::Ptr> m_failed;

    int m_total_max_size;
    int m_total_size = 0;

    qint64 m_stepProgress = 0;
    qint64 m_stepTotalProgress = 100;

    bool m_aborted = false;

    Task* m_details_owner = nullptr;

private slots:
    void onSubTaskSucceeded();
    void onSubTaskFailed(const QString& msg);
    void onSubTaskAborted();
    void onSubTaskDetails(const QString& details);

private:
    void startNextForGeneration(quint64 generation);
    void startQueuedTask(Task::Ptr task, quint64 generation);

    quint64 m_runGeneration = 0;
};
