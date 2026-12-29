#include "ConcurrentTask.h"
#include "Logging.h"
#include "MinMax.h"

#include "MMCStrings.h"

#include <QDebug>
#include <QStringList>

#include <algorithm>
#include <utility>

using namespace Qt::StringLiterals;

namespace
{
constexpr qint64 k_subtask_scale = 1000;
constexpr qint64 k_emit_interval_ms = 33;
constexpr qint64 k_speed_interval_ms = 250;
}  // namespace

ConcurrentTask::ConcurrentTask(QObject* parent, const QString& name,
                               int concurrency)
    : Task(parent), m_name(name), m_total_max_size(concurrency)
{
    setObjectName(name);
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
    if (!task)
    {
        return;
    }
    if (!isRunning())
    {
        Task* const raw_task = task.release();
        raw_task->setParent(this);
        m_queue.append(raw_task);
    }
    else
    {
        qCWarning(lcTask) << "Tried to add a task to a running concurrent task!";
    }
}

void ConcurrentTask::addRunningTask(Task::Ptr task)
{
    if (!task)
    {
        return;
    }
    Task* const raw_task = task.release();
    raw_task->setParent(this);
    m_queue.enqueue(raw_task);
    if (!isRunning())
    {
        return;
    }

    ++m_total_size;
    SubtaskProgress entry;
    const qint64 expected = raw_task->expectedSize();
    entry.knownsize = expected > 0;
    entry.tracksbytes = raw_task->reportsByteProgress();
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
    m_subtask_progress.insert(raw_task, entry);
    updateSummaryStatus();
    updateProgress();
}

void ConcurrentTask::requeueFailedTask(Task* task)
{
    if (!task)
    {
        return;
    }
    m_done.remove(task);

    auto it = m_subtask_progress.find(task);
    if (it != m_subtask_progress.end())
    {
        SubtaskProgress& entry = it.value();
        const qint64 remaining_weight = m_completed_weight - entry.weight;
        m_completed_weight = PMC_MAX(qint64{0}, remaining_weight);
        if (entry.tracksbytes)
        {
            const qint64 credited = PMC_MAX(entry.lastbytes, entry.totalbytes);
            const qint64 remaining_bytes = m_completed_bytes - credited;
            m_completed_bytes = PMC_MAX(qint64{0}, remaining_bytes);
        }
        entry.contributed = 0;
        entry.lastbytes = 0;
    }

    m_queue.enqueue(task);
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
    for (Task* task : std::as_const(m_doing))
    {
        disconnect(task, nullptr, this, nullptr);
    }
    m_doing.clear();
    m_done.clear();
    m_failed.clear();
    m_subtask_progress.clear();
    m_total_size = m_queue.size();

    bool all_known = m_total_size > 0;
    m_tracks_bytes = false;
    for (Task* task : std::as_const(m_queue))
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
    for (Task* task : std::as_const(m_queue))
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
        m_subtask_progress.insert(task, entry);
    }

    m_progress_timer.start();
    m_last_emit_ms = -k_emit_interval_ms;
    m_last_speed_ms = 0;
    m_last_speed_bytes = 0;
    m_smoothed_speed = 0;

    // Start the least amount of tasks needed, but at least one
    const quint64 generation = m_runGeneration;
    const int desired_starts = PMC_MIN(m_total_max_size, m_total_size);
    const int start_count = PMC_MAX(1, desired_starts);
    for (int i = 0; i < start_count; i++)
    {
        QMetaObject::invokeMethod(this, StartNextCall{this, generation},
                                  Qt::QueuedConnection);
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
            m_failReason = tr("Aborted.");
            Q_EMIT aborted();
            Q_EMIT finished();
        }

        return true;
    }

    bool succeeded = true;

    const QList<Task*> doing = m_doing.values();
    m_doing.clear();
    for (Task* task : doing)
    {
        disconnect(task, nullptr, this, nullptr);
        succeeded &= task->abort();
    }

    if (succeeded)
    {
        emitAborted();
    }
    else
    {
        emitFailed(tr("Failed to abort all running tasks."));
    }

    return succeeded;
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
            for (Task* task : std::as_const(m_failed))
            {
                if (!task->failReason().isEmpty())
                {
                    reasons.append(task->failReason());
                }
            }
            emitFailed(
                tr("One or more subtasks failed:\n%1").arg(reasons.join(u"\n"_s)));
        }
        return;
    }

    if (m_queue.isEmpty() || m_doing.count() >= m_total_max_size)
    {
        return;
    }

    Task* next = m_queue.dequeue();
    m_doing.insert(next);

    connect(next, &Task::succeeded, this, &ConcurrentTask::onSubTaskSucceeded);
    connect(next, &Task::failed, this, &ConcurrentTask::onSubTaskFailed);
    connect(next, &Task::aborted, this, &ConcurrentTask::onSubTaskAborted);

    connect(next, &Task::status, this, &ConcurrentTask::subTaskStatus);
    connect(next, &Task::stepStatus, this, &ConcurrentTask::subTaskStatus);

    connect(next, &Task::progress, this, &ConcurrentTask::subTaskProgress);
    connect(next, &Task::progressFormat, this,
            &ConcurrentTask::subTaskProgressFormat);
    connect(next, &Task::details, this, &ConcurrentTask::onSubTaskDetails);

    m_step_progress_format = next->isMultiStep() ? next->getStepProgressFormat()
                                                 : next->getProgressFormat();
    setStepStatus(next->isMultiStep() ? next->getStepStatus()
                                      : next->getStatus());
    updateState();

    // We may have been aborted before this gets to run, don't start anything
    // then
    const quint64 generation = m_runGeneration;
    QMetaObject::invokeMethod(
        this, StartQueuedTaskCall{this, QPointer<Task>(next), generation},
        Qt::QueuedConnection);
}

void ConcurrentTask::startNextForGeneration(quint64 generation)
{
    if (generation == m_runGeneration)
    {
        startNext();
    }
}

void ConcurrentTask::startQueuedTask(QPointer<Task> task, quint64 generation)
{
    if (task && !m_aborted && generation == m_runGeneration)
    {
        task->start();
    }
}

void ConcurrentTask::onSubTaskSucceeded()
{
    Task* task = qobject_cast<Task*>(sender());
    if (!task || !m_doing.contains(task))
    {
        return;
    }
    subTaskSucceeded(task);
}

void ConcurrentTask::onSubTaskFailed(const QString& msg)
{
    Task* task = qobject_cast<Task*>(sender());
    if (!task || !m_doing.contains(task))
    {
        return;
    }
    subTaskFailed(task, msg);
}

void ConcurrentTask::onSubTaskAborted()
{
    Task* task = qobject_cast<Task*>(sender());
    if (!task || !m_doing.contains(task))
    {
        return;
    }
    subTaskFailed(task, {});
}

void ConcurrentTask::onSubTaskDetails(const QString& details)
{
    Task* task = qobject_cast<Task*>(sender());
    if (!task)
    {
        return;
    }
    subTaskDetails(task, details);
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
        qint64 final_bytes = PMC_MAX(entry.lastbytes, entry.totalbytes);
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

void ConcurrentTask::subTaskSucceeded(Task* task)
{
    finalizeSubtaskProgress(task);

    m_done.insert(task);
    m_doing.remove(task);

    disconnect(task, nullptr, this, nullptr);
    if (m_details_owner == task)
    {
        m_details_owner = nullptr;
        if (!m_tracks_bytes)
        {
            Q_EMIT details(QString());
        }
    }

    updateState();

    startNext();
}

void ConcurrentTask::subTaskFailed(Task* task, const QString& /*msg*/)
{
    finalizeSubtaskProgress(task);

    m_done.insert(task);
    m_failed.insert(task);
    m_doing.remove(task);

    disconnect(task, nullptr, this, nullptr);
    if (m_details_owner == task)
    {
        m_details_owner = nullptr;
        if (!m_tracks_bytes)
        {
            Q_EMIT details(QString());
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
            Q_EMIT progressFormat(m_progress_format);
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
        const qint64 instant_speed = (delta_bytes * 1000) / delta_ms;
        if (m_smoothed_speed <= 0)
        {
            m_smoothed_speed = instant_speed;
        }
        else
        {
            m_smoothed_speed =
                (instant_speed * 35 + m_smoothed_speed * 65) / 100;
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
        if (const auto it = m_doing.constBegin(); it != m_doing.constEnd())
        {
            const Task* active_task = *it;
            const qint64 current = active_task->getProgress();
            const qint64 total = active_task->getTotalProgress();
            if (m_tracks_bytes && total > 0)
            {
                setProgressFormat(Strings::formatByteProgress(current, total));
            }
            else
            {
                setProgressFormat(active_task->getProgressFormat());
            }
            setProgress(current, total);
            return;
        }
        if (const auto it = m_done.constBegin(); it != m_done.constEnd())
        {
            const Task* finished_task = *it;
            const qint64 current = finished_task->getProgress();
            const qint64 total = finished_task->getTotalProgress();
            if (total > 0)
            {
                if (m_tracks_bytes)
                {
                    setProgressFormat(
                        Strings::formatByteProgress(current, total));
                }
                else
                {
                    setProgressFormat(finished_task->getProgressFormat());
                }
                setProgress(current, total);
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
            const qint64 total_bytes = m_completed_bytes + m_active_bytes;
            const qint64 transferred = PMC_MAX(qint64{0}, total_bytes);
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

    const qint64 total_bytes = m_completed_bytes + m_active_bytes;
    const qint64 transferred = PMC_MAX(qint64{0}, total_bytes);
    const qint64 capacity = m_unknown_size_count == 0 ? m_known_total_bytes : 0;
    const QString text = Strings::formatTransferDetails(
        m_done.count(), m_total_size, transferred, capacity, m_smoothed_speed);
    Q_EMIT details(text);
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
        qint64 contribution = 0;
        if (total > 0 && current > 0)
        {
            const qint64 clamped = PMC_MIN(current, total);
            if (m_use_byte_weights && total == entry.weight)
            {
                contribution = clamped;
            }
            else
            {
                contribution =
                    static_cast<qint64>((static_cast<double>(clamped) /
                                         static_cast<double>(total)) *
                                        static_cast<double>(entry.weight));
            }
        }
        m_active_weight += (contribution - entry.contributed);
        entry.contributed = contribution;

        if (entry.tracksbytes)
        {
            const qint64 clamped_bytes = PMC_MAX(qint64{0}, current);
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
    Q_EMIT this->details(text);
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
