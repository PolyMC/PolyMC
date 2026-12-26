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

#include "Update.h"
#include <launch/LaunchTask.h>

void Update::executeTask()
{
    if (m_aborted)
    {
        emitFailed(tr("Task aborted."));
        return;
    }
    if (m_task)
    {
        m_updateTask = std::move(m_task);
    }
    else
    {
        m_updateTask = m_parent->instance()->createUpdateTask(m_mode);
    }
    if (m_updateTask)
    {
        connect(m_updateTask.get(), &Task::finished, this,
                &Update::updateFinished);
        connect(m_updateTask.get(), &Task::progress, this, &Task::setProgress);
        connect(m_updateTask.get(), &Task::progressFormat, this,
                &Task::setProgressFormat);
        connect(m_updateTask.get(), &Task::status, this, &Task::setStatus);
        connect(m_updateTask.get(), &Task::details, this, &Task::details);
        Q_EMIT progressReportingRequest();
        return;
    }
    emitSucceeded();
}

void Update::proceed()
{
    if (m_aborted || !m_updateTask)
    {
        return;
    }
    m_updateTask->start();
}

void Update::updateFinished()
{
    if (m_updateTask->wasSuccessful())
    {
        m_updateTask.reset();
        emitSucceeded();
    }
    else
    {
        QString reason = tr("Instance update failed because: %1\n\n")
                             .arg(m_updateTask->failReason());
        m_updateTask.reset();
        Q_EMIT logLine(reason, MessageLevel::Fatal);
        emitFailed(reason);
    }
}

bool Update::canAbort() const
{
    if (m_updateTask)
    {
        return m_updateTask->canAbort();
    }
    return true;
}

bool Update::abort()
{
    if (m_updateTask)
    {
        if (!m_updateTask->canAbort())
        {
            return false;
        }
        m_aborted = true;
        return m_updateTask->abort();
    }
    m_aborted = true;
    return true;
}

#include "moc_Update.cpp"
