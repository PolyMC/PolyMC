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

#include "launch/LaunchTask.h"

void Update::executeTask()
{
    if (m_aborted)
    {
        emitFailed(QStringLiteral("Task aborted."));
        return;
    }
    m_update_task = std::move(m_task);
    if (m_update_task)
    {
        connect(m_update_task.get(), &Task::finished, this,
                &Update::updateFinished);
        connect(m_update_task.get(), &Task::progress, this, &Task::setProgress);
        connect(m_update_task.get(), &Task::progressFormat, this,
                &Task::setProgressFormat);
        connect(m_update_task.get(), &Task::status, this, &Task::setStatus);
        connect(m_update_task.get(), &Task::details, this, &Task::details);
        Q_EMIT progressReportingRequest();
        return;
    }
    emitSucceeded();
}

void Update::proceed()
{
    if (m_aborted || !m_update_task)
    {
        return;
    }
    m_update_task->start();
}

void Update::updateFinished()
{
    if (m_update_task->wasSuccessful())
    {
        m_update_task.reset();
        emitSucceeded();
    }
    else
    {
        const QString reason =
            QStringLiteral("Instance update failed because: %1")
                .arg(m_update_task->failReason());
        m_update_task.reset();
        Q_EMIT logLine(reason + QStringLiteral("\n\n"), MessageLevel::Fatal);
        emitFailed(reason);
    }
}

bool Update::canAbort() const
{
    if (m_update_task)
    {
        return m_update_task->canAbort();
    }
    return true;
}

bool Update::abort()
{
    if (m_update_task)
    {
        if (!m_update_task->canAbort())
        {
            return false;
        }
        m_aborted = true;
        return m_update_task->abort();
    }
    m_aborted = true;
    return true;
}

#include "moc_Update.cpp"
