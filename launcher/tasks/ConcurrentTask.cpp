#include "ConcurrentTask.h"

#include "MMCStrings.h"

#include <QDebug>
#include <QStringList>

#include <algorithm>
#include <utility>

namespace
{
constexpr qint64 k_subtask_scale = 1000;
constexpr qint64 k_emit_interval_ms = 33;
constexpr qint64 k_speed_interval_ms = 250;
}  // namespace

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

qint64 ConcurrentTask::expectedSize() const
{
    if (m_expected_size > 0)
    {
        return m_expected_size;
    }
    if (isRunning())
    {
        return m_unknown_size_count == 0 ? m_known_total_bytes : 0;
    }
    if (m_queue.isEmpty())
    {
        return 0;
    }
    qint64 sum = 0;
    for (const auto& task : m_queue)
    {
        const qint64 size = task->expectedSize();
        if (size <= 0)
        {
            return 0;
        }
        sum += size;
    }
    return sum;
}

bool ConcurrentTask::reportsByteProgress() const
{
    if (isRunning())
    {
        return m_tracks_bytes;
    }
    for (const auto& task : m_queue)
    {
        if (task->reportsByteProgress())
        {
            return true;
        }
    }
    return false;
}

void ConcurrentTask::setStatusSubject(const QString& action,
                                      const QString& singular,
                                      const QString& plural)
{
    m_status_action = action;
    m_status_singular = singular;
    m_status_plural = plural;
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

void ConcurrentTask::addRunningTask(Task::Ptr task)
{
    if (!task)
    {
        return;
    }
    m_queue.enqueue(task);
    if (!isRunning())
    {
        return;
    }

    ++m_total_size;
    SubtaskProgress entry;
    const qint64 expected = task->expectedSize();
    entry.knownsize = expected > 0;
    entry.tracksbytes = task->reportsByteProgress();
    if (entry.tracksbytes)
    {
        m_tracks_bytes = true;
    }
    if (m_use_byte_weights)
    {
        entry.weight = expected > 0 ? expected : k_subtask_scale;
    }
    else
    {
        entry.weight = k_subtask_scale;
    }
    entry.totalbytes = expected;
    m_total_weight += entry.weight;
    if (entry.tracksbytes)
    {
        if (expected > 0)
        {
            m_known_total_bytes += expected;
        }
        else
        {
            ++m_unknown_size_count;
        }
    }
    m_subtask_progress.insert(task.get(), entry);
    updateSummaryStatus();
    updateProgress();
}

void ConcurrentTask::requeueFailedTask(Task::Ptr task)
{
    if (!task)
    {
        return;
    }
    m_done.remove(task.get());

    auto it = m_subtask_progress.find(task.get());
    if (it != m_subtask_progress.end())
    {
        SubtaskProgress& entry = it.value();
        m_completed_weight =
            std::max<qint64>(0, m_completed_weight - entry.weight);
        if (entry.tracksbytes)
        {
            const qint64 credited = std::max(entry.lastbytes, entry.totalbytes);
            m_completed_bytes =
                std::max<qint64>(0, m_completed_bytes - credited);
        }
        entry.contributed = 0;
        entry.lastbytes = 0;
    }

    m_queue.enqueue(std::move(task));
}

void ConcurrentTask::executeTask()
{
    // Tasks can be started again after an abort, don't keep acting like we're
    // still aborted or carry over state from a previous run
    m_aborted = false;
    ++m_runGeneration;
    m_details_owner = nullptr;
    m_step_progress_format.clear();
    if (!m_status.isEmpty() && m_status != m_auto_status)
    {
        m_custom_status = m_status;
    }
    for (const auto& task : std::as_const(m_doing))
    {
        disconnect(task.get(), nullptr, this, nullptr);
    }
    m_doing.clear();
    m_done.clear();
    m_failed.clear();
    m_subtask_progress.clear();
    m_total_size = m_queue.size();

    bool all_known = m_total_size > 0;
    m_tracks_bytes = false;
    for (const auto& task : std::as_const(m_queue))
    {
        if (task->expectedSize() <= 0)
        {
            all_known = false;
        }
        if (task->reportsByteProgress())
        {
            m_tracks_bytes = true;
        }
    }

    m_use_byte_weights = (m_total_size > 1) && all_known;
    m_total_weight = 0;
    m_completed_weight = 0;
    m_active_weight = 0;
    m_known_total_bytes = 0;
    m_completed_bytes = 0;
    m_active_bytes = 0;
    m_network_bytes = 0;
    m_unknown_size_count = 0;

    m_subtask_progress.reserve(m_total_size);
    for (const auto& task : std::as_const(m_queue))
    {
        SubtaskProgress entry;
        const qint64 expected = task->expectedSize();
        entry.knownsize = expected > 0;
        entry.tracksbytes = task->reportsByteProgress();
        entry.weight = m_use_byte_weights ? expected : k_subtask_scale;
        entry.totalbytes = expected;
        m_total_weight += entry.weight;
        if (entry.tracksbytes)
        {
            if (expected > 0)
            {
                m_known_total_bytes += expected;
            }
            else
            {
                ++m_unknown_size_count;
            }
        }
        m_subtask_progress.insert(task.get(), entry);
    }

    m_progress_timer.start();
    m_last_emit_ms = -k_emit_interval_ms;
    m_last_speed_ms = 0;
    m_last_speed_bytes = 0;
    m_smoothed_speed = 0;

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
    connect(next.get(), &Task::progressFormat, this,
            &ConcurrentTask::subTaskProgressFormat);
    connect(next.get(), &Task::details, this,
            &ConcurrentTask::onSubTaskDetails);

    m_step_progress_format = next->isMultiStep() ? next->getStepProgressFormat()
                                                 : next->getProgressFormat();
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

void ConcurrentTask::finalizeSubtaskProgress(Task* task)
{
    auto it = m_subtask_progress.find(task);
    if (it == m_subtask_progress.end())
    {
        return;
    }

    SubtaskProgress& entry = it.value();
    m_active_weight -= entry.contributed;
    entry.contributed = 0;
    m_completed_weight += entry.weight;

    if (entry.tracksbytes)
    {
        m_active_bytes -= entry.lastbytes;
        qint64 final_bytes = std::max(entry.lastbytes, entry.totalbytes);
        if (task->wasCacheHit() && entry.totalbytes > 0)
        {
            final_bytes = entry.totalbytes;
        }
        if (final_bytes > entry.totalbytes)
        {
            m_known_total_bytes += (final_bytes - entry.totalbytes);
            entry.totalbytes = final_bytes;
        }
        if (!entry.knownsize)
        {
            entry.knownsize = true;
            if (m_unknown_size_count > 0)
            {
                --m_unknown_size_count;
            }
        }
        m_completed_bytes += final_bytes;
        entry.lastbytes = 0;
    }
}

void ConcurrentTask::subTaskSucceeded(Task::Ptr task)
{
    finalizeSubtaskProgress(task.get());

    m_done.insert(task.get(), task);
    m_doing.remove(task.get());

    disconnect(task.get(), nullptr, this, nullptr);
    if (m_details_owner == task.get())
    {
        m_details_owner = nullptr;
        if (!m_tracks_bytes)
        {
            emit details(QString());
        }
    }

    updateState();

    startNext();
}

void ConcurrentTask::subTaskFailed(Task::Ptr task, const QString& /*msg*/)
{
    finalizeSubtaskProgress(task.get());

    m_done.insert(task.get(), task);
    m_failed.insert(task.get(), task);
    m_doing.remove(task.get());

    disconnect(task.get(), nullptr, this, nullptr);
    if (m_details_owner == task.get())
    {
        m_details_owner = nullptr;
        if (!m_tracks_bytes)
        {
            emit details(QString());
        }
    }

    updateState();

    startNext();
}

void ConcurrentTask::subTaskStatus(const QString& msg)
{
    setStepStatus(msg);
}

void ConcurrentTask::subTaskProgressFormat(const QString& format)
{
    if (m_total_max_size == 1)
    {
        m_step_progress_format = format;
        if (m_total_size == 1)
        {
            setProgressFormat(format);
        }
        else
        {
            emit progressFormat(m_progress_format);
        }
    }
}

void ConcurrentTask::updateTransferSpeed(qint64 elapsed)
{
    if (!m_tracks_bytes)
    {
        return;
    }

    const qint64 delta_ms = elapsed - m_last_speed_ms;
    if (delta_ms >= k_speed_interval_ms)
    {
        const qint64 delta_bytes = m_network_bytes - m_last_speed_bytes;
        const qint64 instant = (delta_bytes * 1000) / delta_ms;
        if (m_smoothed_speed <= 0)
        {
            m_smoothed_speed = instant;
        }
        else
        {
            m_smoothed_speed = (instant * 35 + m_smoothed_speed * 65) / 100;
        }
        m_last_speed_ms = elapsed;
        m_last_speed_bytes = m_network_bytes;
    }
    else if (m_smoothed_speed <= 0 && elapsed >= 100 && m_network_bytes > 0)
    {
        m_smoothed_speed = (m_network_bytes * 1000) / elapsed;
    }
}

void ConcurrentTask::updateSummaryStatus()
{
    if (m_status_action.isEmpty())
    {
        return;
    }
    const qint64 capacity =
        (m_tracks_bytes && m_unknown_size_count == 0 && m_known_total_bytes > 0)
            ? m_known_total_bytes
            : 0;
    m_auto_status = Strings::formatTransferStatus(m_status_action, m_total_size,
                                                  m_status_singular,
                                                  m_status_plural, capacity);
    setStatus(m_auto_status);
}

void ConcurrentTask::updateProgress()
{
    if (m_total_size <= 0)
    {
        setProgressFormat(QString());
        setProgress(0, 0);
        return;
    }

    if (m_total_size == 1)
    {
        if (!m_doing.isEmpty())
        {
            const Task* active = m_doing.constBegin().key();
            const qint64 cur = active->getProgress();
            const qint64 tot = active->getTotalProgress();
            if (m_tracks_bytes && tot > 0)
            {
                setProgressFormat(Strings::formatByteProgress(cur, tot));
            }
            else
            {
                setProgressFormat(active->getProgressFormat());
            }
            setProgress(cur, tot);
            return;
        }
        if (!m_done.isEmpty())
        {
            const Task* finished = m_done.constBegin().key();
            const qint64 cur = finished->getProgress();
            const qint64 tot = finished->getTotalProgress();
            if (tot > 0)
            {
                if (m_tracks_bytes)
                {
                    setProgressFormat(Strings::formatByteProgress(cur, tot));
                }
                else
                {
                    setProgressFormat(finished->getProgressFormat());
                }
                setProgress(cur, tot);
            }
            else
            {
                setProgressFormat(QString());
                setProgress(1, 1);
            }
            return;
        }
        setProgressFormat(QString());
        setProgress(0, 0);
        return;
    }

    if (m_tracks_bytes)
    {
        if (m_unknown_size_count == 0 && m_known_total_bytes > 0)
        {
            const qint64 transferred =
                std::max<qint64>(0, m_completed_bytes + m_active_bytes);
            setProgressFormat(
                Strings::formatByteProgress(transferred, m_known_total_bytes));
        }
        else
        {
            setProgressFormat(
                Strings::formatItemProgress(m_done.count(), m_total_size));
        }
    }
    else
    {
        setProgressFormat(
            QStringLiteral("%1 / %2").arg(Strings::formatCount(m_done.count()),
                                          Strings::formatCount(m_total_size)));
    }

    const qint64 current = std::clamp<qint64>(
        m_completed_weight + m_active_weight, 0, m_total_weight);
    setProgress(current, m_total_weight);
}

void ConcurrentTask::emitTransferDetails(bool force)
{
    if (!m_tracks_bytes)
    {
        return;
    }

    const qint64 elapsed =
        m_progress_timer.isValid() ? m_progress_timer.elapsed() : 0;
    updateTransferSpeed(elapsed);

    if (!force && elapsed - m_last_emit_ms < k_emit_interval_ms)
    {
        return;
    }

    const qint64 transferred =
        std::max<qint64>(0, m_completed_bytes + m_active_bytes);
    const qint64 capacity = m_unknown_size_count == 0 ? m_known_total_bytes : 0;
    const QString text = Strings::formatTransferDetails(
        m_done.count(), m_total_size, transferred, capacity, m_smoothed_speed);
    emit details(text);
}

void ConcurrentTask::subTaskProgress(qint64 current, qint64 total)
{
    Task* task = qobject_cast<Task*>(sender());
    if (!task || !m_doing.contains(task))
    {
        return;
    }

    m_stepProgress = current;
    m_stepTotalProgress = total;
    bool total_changed = false;

    auto it = m_subtask_progress.find(task);
    if (it != m_subtask_progress.end())
    {
        SubtaskProgress& entry = it.value();
        qint64 contrib = 0;
        if (total > 0 && current > 0)
        {
            const qint64 clamped = std::min(current, total);
            if (m_use_byte_weights && total == entry.weight)
            {
                contrib = clamped;
            }
            else
            {
                contrib =
                    static_cast<qint64>((static_cast<double>(clamped) /
                                         static_cast<double>(total)) *
                                        static_cast<double>(entry.weight));
            }
        }
        m_active_weight += (contrib - entry.contributed);
        entry.contributed = contrib;

        if (entry.tracksbytes)
        {
            const qint64 clamped_bytes = std::max<qint64>(0, current);
            const qint64 delta = clamped_bytes - entry.lastbytes;
            m_active_bytes += delta;
            if (delta > 0 && !task->wasCacheHit())
            {
                m_network_bytes += delta;
            }
            entry.lastbytes = clamped_bytes;

            if (total > 0)
            {
                if (!entry.knownsize)
                {
                    entry.knownsize = true;
                    if (m_unknown_size_count > 0)
                    {
                        --m_unknown_size_count;
                        if (m_unknown_size_count == 0)
                        {
                            total_changed = true;
                        }
                    }
                }
                if (total != entry.totalbytes)
                {
                    m_known_total_bytes += (total - entry.totalbytes);
                    entry.totalbytes = total;
                    if (m_unknown_size_count == 0)
                    {
                        total_changed = true;
                    }
                }
            }
        }
    }

    if (total_changed)
    {
        updateSummaryStatus();
    }

    const qint64 elapsed =
        m_progress_timer.isValid() ? m_progress_timer.elapsed() : 0;
    const bool terminal_tick =
        (m_total_size == 1 && total > 0 && current >= total);
    if (!terminal_tick && !total_changed &&
        elapsed - m_last_emit_ms < k_emit_interval_ms)
    {
        return;
    }

    m_last_emit_ms = elapsed;
    updateProgress();
    emitTransferDetails(true);
}

void ConcurrentTask::subTaskDetails(Task* task, const QString& text)
{
    if (m_tracks_bytes)
    {
        return;
    }

    if (m_details_owner && m_details_owner != task)
    {
        return;
    }

    m_details_owner = text.isEmpty() ? nullptr : task;
    emit this->details(text);
}

void ConcurrentTask::updateState()
{
    const qint64 elapsed =
        m_progress_timer.isValid() ? m_progress_timer.elapsed() : 0;
    m_last_emit_ms = elapsed;
    updateProgress();
    if (!m_status_action.isEmpty())
    {
        updateSummaryStatus();
    }
    else if (!m_custom_status.isEmpty())
    {
        setStatus(m_custom_status);
    }
    else if (!m_name.isEmpty())
    {
        m_auto_status = m_name;
        setStatus(m_auto_status);
    }
    else
    {
        m_auto_status = tr("Executing %1 tasks, %2 of %3 done")
                            .arg(Strings::formatCount(m_doing.count()),
                                 Strings::formatCount(m_done.count()),
                                 Strings::formatCount(m_total_size));
        setStatus(m_auto_status);
    }
    emitTransferDetails(true);
}

#include "moc_ConcurrentTask.cpp"
