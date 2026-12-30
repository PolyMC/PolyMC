// Licensed under the Apache-2.0 license. See README.md for details.

#include "ProgressWidget.h"
#include <QLabel>
#include <QProgressBar>
#include <QVBoxLayout>
#include <algorithm>
#include <limits>

#include "tasks/Task.h"

ProgressWidget::ProgressWidget(QWidget* parent, bool labeled) : QWidget(parent)
{
    auto* layout = new QVBoxLayout(this);

    if (labeled)
    {
        m_label = new QLabel(this);
        m_label->setWordWrap(true);
        layout->addWidget(m_label);
    }

    m_bar = new QProgressBar(this);
    m_bar->setMinimum(0);
    m_bar->setMaximum(0);
    layout->addWidget(m_bar);

    setLayout(layout);
}

void ProgressWidget::reset()
{
    m_bar->reset();
}

void ProgressWidget::progressFormat(const QString& format)
{
    if (format.isEmpty())
    {
        m_bar->setTextVisible(false);
    }
    else
    {
        m_bar->setFormat(format);
        m_bar->setTextVisible(true);
    }
}

void ProgressWidget::watch(Task* task)
{
    if (!task)
    {
        if (m_hide_if_inactive)
        {
            hide();
        }
        return;
    }

    if (m_task)
    {
        disconnect(m_task, nullptr, this, nullptr);
    }

    m_task = task;

    if (m_task->isFinished())
    {
        handleTaskFinish();
        return;
    }

    connect(m_task, &Task::finished, this, &ProgressWidget::handleTaskFinish);
    connect(m_task, &Task::status, this, &ProgressWidget::handleTaskStatus);
    connect(m_task, &Task::stepStatus, this, &ProgressWidget::handleTaskStatus);
    connect(m_task, &Task::progress, this, &ProgressWidget::handleTaskProgress);
    connect(m_task, &Task::destroyed, this, &ProgressWidget::taskDestroyed);

    handleTaskStatus(m_task->isMultiStep() ? m_task->getStepStatus()
                                           : m_task->getStatus());
    if (m_task->isRunning())
    {
        handleTaskProgress(m_task->getProgress(), m_task->getTotalProgress());
    }
    else
    {
        handleTaskProgress(0, 0);
    }

    show();
}

void ProgressWidget::start(Task* task)
{
    if (!task)
    {
        return;
    }

    watch(task);
    if (!m_task->isRunning() && !m_task->isFinished())
    {
        QMetaObject::invokeMethod(m_task, &Task::start, Qt::QueuedConnection);
    }
}

void ProgressWidget::handleTaskFinish()
{
    if (m_task && !m_task->wasSuccessful() && m_label)
    {
        m_label->setText(m_task->failReason());
    }

    if (m_hide_if_inactive)
    {
        hide();
    }
}

void ProgressWidget::handleTaskStatus(const QString& status)
{
    if (m_label)
    {
        m_label->setText(status);
    }
}

void ProgressWidget::handleTaskProgress(qint64 current, qint64 total)
{
    if (total <= 0)
    {
        if (m_bar->minimum() != 0 || m_bar->maximum() != 0)
        {
            m_bar->setRange(0, 0);
        }
        return;
    }

    current = std::clamp<qint64>(current, 0, total);
    while (total > std::numeric_limits<int>::max())
    {
        total /= 2;
        current /= 2;
    }
    const int max_value = static_cast<int>(total);
    const int current_value = static_cast<int>(current);
    if (m_bar->minimum() != 0 || m_bar->maximum() != max_value)
    {
        m_bar->setRange(0, max_value);
    }
    if (m_bar->value() != current_value)
    {
        m_bar->setValue(current_value);
    }
}

void ProgressWidget::taskDestroyed()
{
    m_task = nullptr;
}

#include "moc_ProgressWidget.cpp"
