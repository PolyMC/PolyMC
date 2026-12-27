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

#include "MinecraftUpdate.h"
#include "Logging.h"
#include "MinecraftInstance.h"

#include <QDebug>

#include "minecraft/PackProfile.h"
#include "net/Mode.h"

#include "update/FoldersTask.h"
#include "update/LibrariesTask.h"
#include "update/FMLLibrariesTask.h"
#include "update/AssetUpdateTask.h"

MinecraftUpdate::MinecraftUpdate(MinecraftInstance* instance, Part part,
                                 QObject* parent)
    : Task(parent), m_inst(instance), m_part(part)
{
}

void MinecraftUpdate::executeTask()
{
    m_tasks.clear();
    const bool with_components = m_part != Part::Files;
    const bool with_files = m_part != Part::Components;

    // create folders
    if (with_files)
    {
        auto* task = new FoldersTask(m_inst);
        m_tasks.push_back({Task::Ptr(task), task});
    }

    // add metadata update task if necessary
    if (with_components)
    {
        auto components = m_inst->getPackProfile();
        components->reload(Net::Mode::Online);
        if (Task* task = components->getCurrentTask())
        {
            m_tasks.push_back({nullptr, task});
        }
        else if (!components->lastUpdateSucceeded())
        {
            m_preFailure = components->lastUpdateError();
        }
    }

    // libraries download
    if (with_files)
    {
        auto* task = new LibrariesTask(m_inst);
        m_tasks.push_back({Task::Ptr(task), task});
    }

    // FML libraries download and copy into the instance
    if (with_files)
    {
        auto* task = new FMLLibrariesTask(m_inst);
        m_tasks.push_back({Task::Ptr(task), task});
    }

    // assets update
    if (with_files)
    {
        auto* task = new AssetUpdateTask(m_inst);
        m_tasks.push_back({Task::Ptr(task), task});
    }

    if (!m_preFailure.isEmpty())
    {
        emitFailed(m_preFailure);
        return;
    }
    next();
}

void MinecraftUpdate::next()
{
    if (m_abort)
    {
        emitFailed(tr("Aborted by user."));
        return;
    }
    if (m_failed_out_of_order)
    {
        emitFailed(m_fail_reason);
        return;
    }
    m_currentTask++;
    if (m_currentTask > 0)
    {
        if (Task* task = m_tasks[m_currentTask - 1].task)
        {
            disconnect(task, &Task::succeeded, this,
                       &MinecraftUpdate::subtaskSucceeded);
            disconnect(task, &Task::failed, this,
                       &MinecraftUpdate::subtaskFailed);
            disconnect(task, &Task::aborted, this,
                       &MinecraftUpdate::subtaskAborted);
            disconnect(task, &Task::progress, this,
                       &MinecraftUpdate::setProgress);
            disconnect(task, &Task::progressFormat, this,
                       &MinecraftUpdate::setProgressFormat);
            disconnect(task, &Task::status, this, &MinecraftUpdate::setStatus);
            disconnect(task, &Task::details, this, &Task::details);
        }
    }
    if (m_currentTask == static_cast<int>(m_tasks.size()))
    {
        emitSucceeded();
        return;
    }
    Task* task = m_tasks[m_currentTask].task;
    if (!task)
    {
        next();
        return;
    }
    // if the task is already finished by the time we look at it, propagate
    // failure or skip on success
    if (task->isFinished())
    {
        if (!task->wasSuccessful())
        {
            if (task->getState() == Task::State::AbortedByUser)
            {
                emitAborted();
            }
            else
            {
                emitFailed(task->failReason());
            }
            return;
        }
        qCDebug(lcMinecraft) << "MinecraftUpdate: Skipping finished subtask"
                 << m_currentTask << ":" << task;
        next();
        return;
    }
    setProgressFormat(QString());
    Q_EMIT details(QString());
    connect(task, &Task::succeeded, this, &MinecraftUpdate::subtaskSucceeded);
    connect(task, &Task::failed, this, &MinecraftUpdate::subtaskFailed);
    connect(task, &Task::aborted, this, &MinecraftUpdate::subtaskAborted);
    connect(task, &Task::progress, this, &MinecraftUpdate::setProgress);
    connect(task, &Task::progressFormat, this,
            &MinecraftUpdate::setProgressFormat);
    connect(task, &Task::status, this, &MinecraftUpdate::setStatus);
    connect(task, &Task::details, this, &Task::details);
    // if the task is already running, do not start it again
    if (!task->isRunning())
    {
        task->start();
    }
    else
    {
        if (!task->getStatus().isEmpty())
        {
            setStatus(task->getStatus());
        }
        setProgressFormat(task->getProgressFormat());
        setProgress(task->getProgress(), task->getTotalProgress());
    }
}

void MinecraftUpdate::subtaskSucceeded()
{
    if (isFinished())
    {
        qCCritical(lcMinecraft) << "MinecraftUpdate: Subtask" << sender()
                    << "succeeded, but work was already done!";
        return;
    }
    const auto* sender_task = QObject::sender();
    const Task* current_task = m_tasks[m_currentTask].task;
    if (sender_task != current_task)
    {
        qCDebug(lcMinecraft) << "MinecraftUpdate: Subtask" << sender()
                 << "succeeded out of order.";
        return;
    }
    next();
}

void MinecraftUpdate::subtaskFailed(QString error)
{
    if (isFinished())
    {
        qCCritical(lcMinecraft) << "MinecraftUpdate: Subtask" << sender()
                    << "failed, but work was already done!";
        return;
    }
    const auto* sender_task = QObject::sender();
    const Task* current_task = m_tasks[m_currentTask].task;
    if (sender_task != current_task)
    {
        qCDebug(lcMinecraft) << "MinecraftUpdate: Subtask" << sender()
                 << "failed out of order.";
        m_failed_out_of_order = true;
        m_fail_reason = error;
        return;
    }
    emitFailed(error);
}

void MinecraftUpdate::subtaskAborted()
{
    if (isFinished())
    {
        return;
    }
    emitAborted();
}

bool MinecraftUpdate::abort()
{
    if (!m_abort)
    {
        m_abort = true;
        if (m_currentTask >= 0 &&
            m_currentTask < static_cast<int>(m_tasks.size()))
        {
            if (Task* task = m_tasks[m_currentTask].task;
                task && task->canAbort())
            {
                return task->abort();
            }
        }
    }
    return true;
}

bool MinecraftUpdate::canAbort() const
{
    return true;
}

#include "moc_MinecraftUpdate.cpp"
