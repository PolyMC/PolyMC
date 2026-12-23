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
#include "ui_ProgressDialog.h"

#include <QDebug>
#include <QCloseEvent>
#include <QKeyEvent>
#include <QProgressBar>
#include <QPushButton>
#include <QSize>

#include <algorithm>
#include <limits>

#include "tasks/Task.h"

ProgressDialog::ProgressDialog(QWidget* parent)
    : QDialog(parent), ui(new Ui::ProgressDialog)
{
    ui->setupUi(this);
    this->setWindowFlags(this->windowFlags() &
                         ~Qt::WindowContextHelpButtonHint);
    ui->detailsLabel->setHidden(true);
    ui->detailsLabel->setMinimumHeight(
        ui->detailsLabel->fontMetrics().height());
    setSkipButton(false);
    changeProgress(0, 100);
}

void ProgressDialog::setSkipButton(bool present, QString label)
{
    ui->skipButton->setAutoDefault(false);
    ui->skipButton->setDefault(false);
    ui->skipButton->setFocusPolicy(Qt::ClickFocus);
    ui->skipButton->setEnabled(present);
    ui->skipButton->setVisible(present);
    ui->skipButton->setText(label);
    updateSize();
}

void ProgressDialog::on_skipButton_clicked(bool checked)
{
    Q_UNUSED(checked);
    if (task)
    {
        task->abort();
    }
}

ProgressDialog::~ProgressDialog()
{
    delete ui;
}

void ProgressDialog::updateSize()
{
    QSize qSize = QSize(480, minimumSizeHint().height());
    resize(qSize);
    setFixedSize(qSize);
}

int ProgressDialog::execWithTask(Task* newTask)
{
    if (this->task)
    {
        disconnect(this->task, nullptr, this, nullptr);
        disconnect(this->task, nullptr, ui->skipButton, nullptr);
    }
    this->task = newTask;

    if (!task)
    {
        qDebug() << "Programmer error: Progress dialog created with null task.";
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
    connect(task, &Task::details, this, &ProgressDialog::changeDetails);

    connect(task, &Task::aborted, this, &ProgressDialog::onTaskAborted);
    connect(task, &Task::abortStatusChanged, ui->skipButton,
            &QPushButton::setEnabled);

    m_is_multi_step = task->isMultiStep();
    ui->globalStatusLabel->setHidden(!m_is_multi_step);
    ui->globalProgressBar->setHidden(!m_is_multi_step);

    // It's a good idea to start the task after we entered the dialog's event
    // loop :^)
    if (!task->isRunning())
    {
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
int ProgressDialog::execWithTask(std::unique_ptr<Task>&& newTask)
{
    if (newTask)
    {
        connect(this, &ProgressDialog::destroyed, newTask.get(),
                &Task::deleteLater);
    }
    return execWithTask(newTask.release());
}
int ProgressDialog::execWithTask(std::unique_ptr<Task>& newTask)
{
    if (newTask)
    {
        connect(this, &ProgressDialog::destroyed, newTask.get(),
                &Task::deleteLater);
    }
    return execWithTask(newTask.release());
}

void ProgressDialog::onTaskAborted()
{
    QDialog::reject();
}

bool ProgressDialog::handleImmediateResult(QDialog::DialogCode& result)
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

Task* ProgressDialog::getTask()
{
    return task;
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
    ui->globalStatusLabel->setText(task->getStatus());
    ui->statusLabel->setText(task->getStepStatus());

    updateSize();
}

void ProgressDialog::changeDetails(const QString& details)
{
    if (!details.isEmpty() && ui->detailsLabel->isHidden())
    {
        ui->detailsLabel->setHidden(false);
        updateSize();
    }

    ui->detailsLabel->setText(ui->detailsLabel->fontMetrics().elidedText(
        details, Qt::ElideRight, ui->taskProgressBar->width()));
}

// Progress bars only take ints, so scale byte counts of large downloads down
// instead of letting them overflow
static void setBarProgress(QProgressBar* bar, qint64 current, qint64 total)
{
    if (total <= 0)
    {
        bar->setRange(0, 0);
        bar->setValue(0);
        return;
    }

    current = std::clamp<qint64>(current, 0, total);
    while (total > std::numeric_limits<int>::max())
    {
        total /= 2;
        current /= 2;
    }
    bar->setRange(0, static_cast<int>(total));
    bar->setValue(static_cast<int>(current));
}

void ProgressDialog::changeProgress(qint64 current, qint64 total)
{
    setBarProgress(ui->globalProgressBar, current, total);

    if (!m_is_multi_step)
    {
        setBarProgress(ui->taskProgressBar, current, total);
    }
    else
    {
        setBarProgress(ui->taskProgressBar, task->getStepProgress(),
                       task->getStepTotalProgress());
    }
}

void ProgressDialog::keyPressEvent(QKeyEvent* e)
{
    if (ui->skipButton->isVisible() && ui->skipButton->isEnabled())
    {
        if (e->key() == Qt::Key_Escape)
        {
            on_skipButton_clicked(true);
            return;
        }
        else if (e->key() == Qt::Key_Tab)
        {
            ui->skipButton->setFocusPolicy(Qt::StrongFocus);
            ui->skipButton->setFocus();
            ui->skipButton->setAutoDefault(true);
            ui->skipButton->setDefault(true);
            return;
        }
    }
    else if (ui->skipButton->isVisible() && e->key() == Qt::Key_Escape)
    {
        return;
    }
    QDialog::keyPressEvent(e);
}

void ProgressDialog::reject()
{
    if (task && task->isRunning())
    {
        return;
    }
    QDialog::reject();
}

void ProgressDialog::closeEvent(QCloseEvent* e)
{
    if (task && task->isRunning())
    {
        e->ignore();
    }
    else
    {
        QDialog::closeEvent(e);
    }
}

#include "moc_ProgressDialog.cpp"
