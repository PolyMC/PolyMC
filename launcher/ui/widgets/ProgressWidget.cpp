// Licensed under the Apache-2.0 license. See README.md for details.

#include "ProgressWidget.h"
#include <QEventLoop>
#include <QLabel>
#include <QProgressBar>
#include <QVBoxLayout>
#include <limits>

#include "tasks/Task.h"

ProgressWidget::ProgressWidget(QWidget* parent, bool show_label)
    : QWidget(parent)
{
    auto* layout = new QVBoxLayout(this);

    if (show_label)
    {
        m_label = new QLabel(this);
        m_label->setWordWrap(true);
        layout->addWidget(m_label);
    }

    m_bar = new QProgressBar(this);
    m_bar->setMinimum(0);
    m_bar->setMaximum(100);
    layout->addWidget(m_bar);

    setLayout(layout);
}

void ProgressWidget::reset()
{
    m_bar->reset();
}

void ProgressWidget::progressFormat(QString format)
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
        return;
    }

    if (m_task)
    {
        disconnect(m_task, nullptr, this, nullptr);
    }

    m_task = task;

    connect(m_task, &Task::finished, this, &ProgressWidget::handleTaskFinish);
    connect(m_task, &Task::status, this, &ProgressWidget::handleTaskStatus);
    connect(m_task, &Task::progress, this, &ProgressWidget::handleTaskProgress);
    connect(m_task, &Task::destroyed, this, &ProgressWidget::taskDestroyed);

    show();
}

void ProgressWidget::start(Task* task)
{
    if (!task)
    {
        return;
    }

    watch(task);
    if (!m_task->isRunning())
    {
        QMetaObject::invokeMethod(m_task, &Task::start, Qt::QueuedConnection);
    }
}

bool ProgressWidget::exec(std::shared_ptr<Task> task)
{
    if (!task)
    {
        return false;
    }

    if (task->isFinished())
    {
        return task->wasSuccessful();
    }

    QEventLoop loop;

    connect(task.get(), &Task::finished, &loop, &QEventLoop::quit);

    start(task.get());

    loop.exec();

    return task->wasSuccessful();
}

void ProgressWidget::show()
{
    setHidden(false);
}
void ProgressWidget::hide()
{
    setHidden(true);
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
    while (total > std::numeric_limits<int>::max() ||
           current > std::numeric_limits<int>::max())
    {
        total /= 2;
        current /= 2;
    }
    m_bar->setMaximum(static_cast<int>(total));
    m_bar->setValue(static_cast<int>(current));
}
void ProgressWidget::taskDestroyed()
{
    m_task = nullptr;
}

#include "moc_ProgressWidget.cpp"
