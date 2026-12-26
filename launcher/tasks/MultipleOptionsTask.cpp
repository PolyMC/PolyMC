#include "MultipleOptionsTask.h"
#include "Logging.h"

#include <QDebug>

MultipleOptionsTask::MultipleOptionsTask(QObject* parent,
                                         const QString& task_name)
    : SequentialTask(parent, task_name)
{
}

void MultipleOptionsTask::startNext()
{
    if (m_aborted)
    {
        return;
    }

    if (m_done.size() != m_failed.size())
    {
        emitSucceeded();
        return;
    }

    if (m_queue.isEmpty())
    {
        emitFailed(tr("All attempts have failed!"));
        qCWarning(lcTask) << "All attempts have failed!";
        return;
    }

    ConcurrentTask::startNext();
}

void MultipleOptionsTask::updateState()
{
    const qint64 elapsed =
        m_progress_timer.isValid() ? m_progress_timer.elapsed() : 0;
    m_last_emit_ms = elapsed;
    updateProgress();
    m_auto_status = tr("Attempting task %1 out of %2")
                        .arg(QString::number(m_doing.count() + m_done.count()),
                             QString::number(m_total_size));
    setStatus(m_auto_status);
    emitTransferDetails(true);
}

#include "moc_MultipleOptionsTask.cpp"
