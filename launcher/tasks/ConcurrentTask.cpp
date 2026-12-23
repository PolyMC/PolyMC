#include "ConcurrentTask.h"

#include <QDebug>
#include <QStringList>

#include <algorithm>
#include <utility>

ConcurrentTask::ConcurrentTask(QObject* parent, QString task_name,
                               int max_concurrent)
    : Task(parent), m_name(task_name), m_total_max_size(max_concurrent)
{
    setObjectName(task_name);
}

qint64 ConcurrentTask::getStepProgress() const
{
    return m_stepProgress;
}

qint64 ConcurrentTask::getStepTotalProgress() const
{
    return m_stepTotalProgress;
}

void ConcurrentTask::addTask(Task::Ptr task)
{
    if (!isRunning())
    {
        m_queue.append(task);
    }
    else
    {
        qWarning() << "Tried to add a task to a running concurrent task!";
    }
}

void ConcurrentTask::executeTask()
{
    // Tasks can be started again after an abort, don't keep acting like we're
    // still aborted or carry over state from a previous run
    m_aborted = false;
    ++m_runGeneration;
    m_details_owner = nullptr;
    for (const auto& task : std::as_const(m_doing))
    {
        disconnect(task.get(), nullptr, this, nullptr);
    }
    m_doing.clear();
    m_done.clear();
    m_failed.clear();
    m_total_size = m_queue.size();

    // Start the least amount of tasks needed, but at least one
    const quint64 generation = m_runGeneration;
    int num_starts = std::max(1, std::min(m_total_max_size, m_total_size));
    for (int i = 0; i < num_starts; i++)
    {
        QMetaObject::invokeMethod(this, &ConcurrentTask::startNextForGeneration,
                                  Qt::QueuedConnection, generation);
    }
}

bool ConcurrentTask::abort()
{
    if (isFinished())
    {
        return true;
    }

    m_queue.clear();
    m_aborted = true;
    ++m_runGeneration;
    m_details_owner = nullptr;

    if (m_doing.isEmpty())
    {
        if (isRunning())
        {
            // Nothing got started yet (that happens later, in a queued call),
            // so we're done right away. This also takes care of leaving the
            // running state, which the signals below don't do.
            emitAborted();
        }
        else
        {
            // Transition out of Inactive before emitting terminal signals.
            m_state = State::AbortedByUser;
            m_failReason = "Aborted.";
            emit aborted();
            emit finished();
        }

        return true;
    }

    bool suceedeed = true;

    const QList<Task::Ptr> doing = m_doing.values();
    m_doing.clear();
    for (const Task::Ptr& task : doing)
    {
        disconnect(task.get(), nullptr, this, nullptr);
        suceedeed &= task->abort();
    }

    if (suceedeed)
    {
        emitAborted();
    }
    else
    {
        emitFailed(tr("Failed to abort all running tasks."));
    }

    return suceedeed;
}

void ConcurrentTask::startNext()
{
    if (m_aborted)
    {
        return;
    }

    if (m_queue.isEmpty() && m_doing.isEmpty() && isRunning())
    {
        if (m_failed.isEmpty())
        {
            emitSucceeded();
        }
        else
        {
            QStringList reasons;
            for (const auto& task : std::as_const(m_failed))
            {
                if (!task->failReason().isEmpty())
                {
                    reasons.append(task->failReason());
                }
            }
            emitFailed(
                tr("One or more subtasks failed:\n%1").arg(reasons.join("\n")));
        }
        return;
    }

    if (m_queue.isEmpty() || m_doing.count() >= m_total_max_size)
    {
        return;
    }

    Task::Ptr next = m_queue.dequeue();
    m_doing.insert(next.get(), next);

    connect(next.get(), &Task::succeeded, this,
            &ConcurrentTask::onSubTaskSucceeded);
    connect(next.get(), &Task::failed, this, &ConcurrentTask::onSubTaskFailed);
    connect(next.get(), &Task::aborted, this,
            &ConcurrentTask::onSubTaskAborted);

    connect(next.get(), &Task::status, this, &ConcurrentTask::subTaskStatus);
    connect(next.get(), &Task::stepStatus, this,
            &ConcurrentTask::subTaskStatus);

    connect(next.get(), &Task::progress, this,
            &ConcurrentTask::subTaskProgress);
    connect(next.get(), &Task::details, this,
            &ConcurrentTask::onSubTaskDetails);

    setStepStatus(next->isMultiStep() ? next->getStepStatus()
                                      : next->getStatus());
    updateState();

    // We may have been aborted before this gets to run, don't start anything
    // then
    const quint64 generation = m_runGeneration;
    QMetaObject::invokeMethod(this, &ConcurrentTask::startQueuedTask,
                              Qt::QueuedConnection, next, generation);
}

void ConcurrentTask::startNextForGeneration(quint64 generation)
{
    if (generation == m_runGeneration)
    {
        startNext();
    }
}

void ConcurrentTask::startQueuedTask(Task::Ptr task, quint64 generation)
{
    if (!m_aborted && generation == m_runGeneration)
    {
        task->start();
    }
}

void ConcurrentTask::onSubTaskSucceeded()
{
    Task* taskPtr = qobject_cast<Task*>(sender());
    Task::Ptr task = m_doing.value(taskPtr);
    if (!task)
    {
        return;
    }
    subTaskSucceeded(task);
}

void ConcurrentTask::onSubTaskFailed(const QString& msg)
{
    Task* taskPtr = qobject_cast<Task*>(sender());
    Task::Ptr task = m_doing.value(taskPtr);
    if (!task)
    {
        return;
    }
    subTaskFailed(task, msg);
}

void ConcurrentTask::onSubTaskAborted()
{
    Task* taskPtr = qobject_cast<Task*>(sender());
    Task::Ptr task = m_doing.value(taskPtr);
    if (!task)
    {
        return;
    }
    subTaskFailed(task, tr("Aborted"));
}

void ConcurrentTask::onSubTaskDetails(const QString& details)
{
    Task* taskPtr = qobject_cast<Task*>(sender());
    if (!taskPtr)
    {
        return;
    }
    subTaskDetails(taskPtr, details);
}

void ConcurrentTask::subTaskSucceeded(Task::Ptr task)
{
    m_done.insert(task.get(), task);
    m_doing.remove(task.get());

    disconnect(task.get(), 0, this, 0);
    if (m_details_owner == task.get())
    {
        subTaskDetails(task.get(), QString());
    }

    updateState();

    startNext();
}

void ConcurrentTask::subTaskFailed(Task::Ptr task, const QString& /*msg*/)
{
    m_done.insert(task.get(), task);
    m_failed.insert(task.get(), task);

    m_doing.remove(task.get());

    disconnect(task.get(), 0, this, 0);
    if (m_details_owner == task.get())
    {
        subTaskDetails(task.get(), QString());
    }

    updateState();

    startNext();
}

void ConcurrentTask::subTaskStatus(const QString& msg)
{
    setStepStatus(msg);
}

void ConcurrentTask::subTaskProgress(qint64 current, qint64 total)
{
    m_stepProgress = current;
    m_stepTotalProgress = total;

    if (m_total_max_size != 1)
    {
        return;
    }

    if (m_total_size == 1)
    {
        setProgress(current, total);
    }
    else
    {
        emit progress(m_progress, m_progressTotal);
    }
}

void ConcurrentTask::subTaskDetails(Task* task, const QString& details)
{
    if (m_details_owner && m_details_owner != task)
    {
        return;
    }

    m_details_owner = details.isEmpty() ? nullptr : task;
    emit this->details(details);
}

void ConcurrentTask::updateState()
{
    setProgress(m_done.count(), m_total_size);
    setStatus(tr("Executing %1 task(s) (%2 out of %3 are done)")
                  .arg(QString::number(m_doing.count()),
                       QString::number(m_done.count()),
                       QString::number(m_total_size)));
}

#include "moc_ConcurrentTask.cpp"
