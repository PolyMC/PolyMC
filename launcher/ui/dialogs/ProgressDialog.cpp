/* Copyright 2013-2021 MultiMC Contributors
 *
 * Licensed under the Apache License, Version 2.0 (the "License");
 * you may not use this file except in compliance with the License.
 * You may obtain a copy of the License at
 *
 *     http://www.apache.org/licenses/LICENSE-2.0
 *
 * Unless required by applicable law or agreed to in writing, software
 * distributed under the License is distributed on an "AS IS" BASIS,
 * WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
 * See the License for the specific language governing permissions and
 * limitations under the License.
 */

#include "ProgressDialog.h"
#include "Logging.h"
#include "ui_ProgressDialog.h"

#include <QCloseEvent>
#include <QDebug>
#include <QKeyEvent>
#include <QProgressBar>
#include <QPushButton>
#include <QResizeEvent>
#include <QSize>

#include <algorithm>
#include <limits>

#include "tasks/Task.h"

namespace
{
constexpr int g_dialog_width = 480;
}

ProgressDialog::ProgressDialog(QWidget* parent)
    : QDialog(parent), ui(std::make_unique<Ui::ProgressDialog>())
{
    ui->setupUi(this);
    connect(ui->skipButton, &QAbstractButton::clicked, this,
            &ProgressDialog::onSkipButtonClicked);
    ui->globalStatusLabel->clear();
    ui->statusLabel->clear();
    ui->detailsLabel->setHidden(true);
    ui->detailsLabel->setMinimumHeight(
        ui->detailsLabel->fontMetrics().height());
    setSkipButton(false);
    changeProgress(0, 0);
}

void ProgressDialog::setSkipButton(bool present, const QString& label)
{
    m_skip_present = present;
    ui->skipButton->setAutoDefault(false);
    ui->skipButton->setDefault(false);
    ui->skipButton->setFocusPolicy(Qt::ClickFocus);
    ui->skipButton->setEnabled(present);
    ui->skipButton->setVisible(present);
    ui->skipButton->setText(label);
    updateSize(true);
}

void ProgressDialog::onSkipButtonClicked(bool /*checked*/)
{
    if (task)
    {
        task->abort();
    }
}

void ProgressDialog::onAbortStatusChanged(bool abortable)
{
    ui->skipButton->setEnabled(m_skip_present && abortable);
}

ProgressDialog::~ProgressDialog() = default;

void ProgressDialog::updateSize(bool shrink)
{
    const int needed = minimumSizeHint().height();
    const int target = shrink ? needed : qMax(m_min_height, needed);
    m_min_height = target;

    const QSize size(g_dialog_width, target);
    if (minimumSize() != size || maximumSize() != size || this->size() != size)
    {
        resize(size);
        setFixedSize(size);
    }
}

int ProgressDialog::execWithTask(Task* job)
{
    if (this->task)
    {
        disconnect(this->task, nullptr, this, nullptr);
        disconnect(this->task, nullptr, ui->skipButton, nullptr);
    }
    this->task = job;

    if (!task)
    {
        qCDebug(lcLauncher) << "Programmer error: Progress dialog created with null task.";
        return QDialog::DialogCode::Accepted;
    }

    QDialog::DialogCode result;
    if (handleImmediateResult(result))
    {
        return result;
    }

    // Connect signals.
    connect(task, &Task::started, this, &ProgressDialog::onTaskStarted);
    connect(task, &Task::failed, this, &ProgressDialog::onTaskFailed);
    connect(task, &Task::succeeded, this, &ProgressDialog::onTaskSucceeded);
    connect(task, &Task::status, this, &ProgressDialog::changeStatus);
    connect(task, &Task::stepStatus, this, &ProgressDialog::changeStatus);
    connect(task, &Task::progress, this, &ProgressDialog::changeProgress);
    connect(task, &Task::progressFormat, this,
            &ProgressDialog::changeProgressFormat);
    connect(task, &Task::details, this, &ProgressDialog::changeDetails);

    connect(task, &Task::aborted, this, &ProgressDialog::onTaskAborted);
    connect(task, &Task::abortStatusChanged, this,
            &ProgressDialog::onAbortStatusChanged);

    m_is_multi_step = task->isMultiStep();
    ui->globalStatusLabel->setHidden(!m_is_multi_step);
    ui->globalProgressBar->setHidden(!m_is_multi_step);
    m_details_text.clear();
    ui->detailsLabel->clear();
    ui->detailsLabel->setHidden(true);
    updateSize(true);

    // It's a good idea to start the task after we entered the dialog's event
    // loop :^)
    if (!task->isRunning())
    {
        if (!task->getStatus().isEmpty() || !task->getStepStatus().isEmpty())
        {
            changeStatus(task->getStatus());
        }
        changeProgress(0, 0);
        QMetaObject::invokeMethod(task, &Task::start, Qt::QueuedConnection);
    }
    else
    {
        changeStatus(task->getStatus());
        changeProgress(task->getProgress(), task->getTotalProgress());
    }

    return QDialog::exec();
}

// TODO: only provide the unique_ptr overloads
int ProgressDialog::execWithTask(std::unique_ptr<Task>&& job)
{
    if (job)
    {
        connect(this, &ProgressDialog::destroyed, job.get(),
                &Task::deleteLater);
    }
    return execWithTask(job.release());
}
int ProgressDialog::execWithTask(std::unique_ptr<Task>& job)
{
    if (job)
    {
        connect(this, &ProgressDialog::destroyed, job.get(),
                &Task::deleteLater);
    }
    return execWithTask(job.release());
}

void ProgressDialog::onTaskAborted()
{
    QDialog::reject();
}

bool ProgressDialog::handleImmediateResult(QDialog::DialogCode& result) const
{
    if (task->isFinished())
    {
        if (task->wasSuccessful())
        {
            result = QDialog::Accepted;
        }
        else
        {
            result = QDialog::Rejected;
        }
        return true;
    }
    return false;
}

void ProgressDialog::onTaskStarted()
{
}

void ProgressDialog::onTaskFailed(QString /*failure*/)
{
    reject();
}

void ProgressDialog::onTaskSucceeded()
{
    accept();
}

void ProgressDialog::changeStatus(const QString& /*status*/)
{
    if (!task)
    {
        return;
    }
    ui->globalStatusLabel->setText(task->getStatus());
    ui->statusLabel->setText(task->getStepStatus());

    updateSize(false);
}

void ProgressDialog::updateDetailsLabel()
{
    if (m_details_text.isEmpty())
    {
        ui->detailsLabel->clear();
        return;
    }
    const int available_width = ui->taskProgressBar->width() > 100
                                    ? ui->taskProgressBar->width()
                                    : (g_dialog_width - 24);
    ui->detailsLabel->setText(ui->detailsLabel->fontMetrics().elidedText(
        m_details_text, Qt::ElideRight, available_width));
}

void ProgressDialog::changeDetails(const QString& details)
{
    m_details_text = details;
    if (!details.isEmpty() && ui->detailsLabel->isHidden())
    {
        ui->detailsLabel->setHidden(false);
        updateSize(false);
    }

    updateDetailsLabel();
}

// Progress bars only take ints, so scale byte counts of large downloads down
// instead of letting them overflow
static void setBarProgress(QProgressBar* bar, qint64 current, qint64 total,
                           const QString& format)
{
    if (total <= 0)
    {
        if (bar->isTextVisible())
        {
            bar->setTextVisible(false);
        }
        if (bar->minimum() != 0 || bar->maximum() != 0)
        {
            bar->setRange(0, 0);
        }
        return;
    }

    current = qBound<qint64>(0, current, total);
    while (total > std::numeric_limits<int>::max())
    {
        total /= 2;
        current /= 2;
    }
    const int max_value = static_cast<int>(total);
    const int current_value = static_cast<int>(current);
    const QString target_format =
        format.isEmpty() ? QStringLiteral("%p%") : format;
    if (bar->format() != target_format)
    {
        bar->setFormat(target_format);
    }
    if (!bar->isTextVisible())
    {
        bar->setTextVisible(true);
    }
    if (bar->minimum() != 0 || bar->maximum() != max_value)
    {
        bar->setRange(0, max_value);
    }
    if (bar->value() != current_value)
    {
        bar->setValue(current_value);
    }
}

void ProgressDialog::changeProgress(qint64 current, qint64 total)
{
    const QString global_format = task ? task->getProgressFormat() : QString();
    setBarProgress(ui->globalProgressBar, current, total, global_format);

    if (!m_is_multi_step)
    {
        setBarProgress(ui->taskProgressBar, current, total, global_format);
    }
    else if (task)
    {
        setBarProgress(ui->taskProgressBar, task->getStepProgress(),
                       task->getStepTotalProgress(),
                       task->getStepProgressFormat());
    }
}

void ProgressDialog::changeProgressFormat(const QString& /*format*/)
{
    if (!task)
    {
        return;
    }
    changeProgress(task->getProgress(), task->getTotalProgress());
}

void ProgressDialog::resizeEvent(QResizeEvent* event)
{
    QDialog::resizeEvent(event);
    updateDetailsLabel();
}

void ProgressDialog::keyPressEvent(QKeyEvent* event)
{
    if (ui->skipButton->isVisible() && ui->skipButton->isEnabled())
    {
        if (event->key() == Qt::Key_Escape)
        {
            onSkipButtonClicked(true);
            return;
        }
        else if (event->key() == Qt::Key_Tab)
        {
            ui->skipButton->setFocusPolicy(Qt::StrongFocus);
            ui->skipButton->setFocus();
            ui->skipButton->setAutoDefault(true);
            ui->skipButton->setDefault(true);
            return;
        }
    }
    else if (ui->skipButton->isVisible() && event->key() == Qt::Key_Escape)
    {
        return;
    }
    QDialog::keyPressEvent(event);
}

void ProgressDialog::reject()
{
    if (task && task->isRunning())
    {
        return;
    }
    QDialog::reject();
}

void ProgressDialog::closeEvent(QCloseEvent* event)
{
    if (task && task->isRunning())
    {
        event->ignore();
    }
    else
    {
        QDialog::closeEvent(event);
    }
}

#include "moc_ProgressDialog.cpp"
