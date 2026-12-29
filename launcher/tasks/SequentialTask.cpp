#include "SequentialTask.h"
#include "Logging.h"

#include <QDebug>

SequentialTask::SequentialTask(QObject* parent, const QString& name)
    : ConcurrentTask(parent, name, 1)
{
}

void SequentialTask::startNext()
{
    if (m_aborted)
    {
        return;
    }

    if (const auto it = m_failed.constBegin(); it != m_failed.constEnd())
    {
        emitFailed(tr("One of the tasks failed!"));
        const Task* failed = *it;
        qCWarning(lcTask) << failed->failReason();
        return;
    }

    ConcurrentTask::startNext();
}

void SequentialTask::updateState()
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
        m_auto_status =
            tr("%1, %2 of %3")
                .arg(m_name, QString::number(m_doing.count() + m_done.count()),
                     QString::number(m_total_size));
        setStatus(m_auto_status);
    }
    else
    {
        m_auto_status =
            tr("Executing task %1 of %2")
                .arg(QString::number(m_doing.count() + m_done.count()),
                     QString::number(m_total_size));
        setStatus(m_auto_status);
    }
    emitTransferDetails(true);
}

#include "moc_SequentialTask.cpp"
