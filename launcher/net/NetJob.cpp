// SPDX-License-Identifier: GPL-3.0-only
/*
 *  PolyMC - Minecraft Launcher
 *  Copyright (c) 2022 flowln <flowlnlnln@gmail.com>
 *  Copyright (C) 2022 Sefa Eyeoglu <contact@scrumplex.net>
 *
 *  This program is free software: you can redistribute it and/or modify
 *  it under the terms of the GNU General Public License as published by
 *  the Free Software Foundation, version 3.
 *
 *  This program is distributed in the hope that it will be useful,
 *  but WITHOUT ANY WARRANTY; without even the implied warranty of
 *  MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 *  GNU General Public License for more details.
 *
 *  You should have received a copy of the GNU General Public License
 *  along with this program.  If not, see <https://www.gnu.org/licenses/>.
 *
 * This file incorporates work covered by the following copyright and
 * permission notice:
 *
 *      Copyright 2013-2021 MultiMC Contributors
 *
 *      Licensed under the Apache License, Version 2.0 (the "License");
 *      you may not use this file except in compliance with the License.
 *      You may obtain a copy of the License at
 *
 *          http://www.apache.org/licenses/LICENSE-2.0
 *
 *      Unless required by applicable law or agreed to in writing, software
 *      distributed under the License is distributed on an "AS IS" BASIS,
 *      WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
 *      See the License for the specific language governing permissions and
 *      limitations under the License.
 */

#include "NetJob.h"

#include <utility>

using namespace Qt::StringLiterals;

NetAction* NetJob::addNetAction(NetAction::Ptr action)
{
    if (!action)
    {
        return nullptr;
    }
    action->setNetwork(m_network);
    NetAction* const raw_action = action.release();
    raw_action->setParent(this);
    m_actions.append(raw_action);
    m_queue.append(raw_action);
    return raw_action;
}

void NetJob::addRunningAction(NetAction::Ptr action)
{
    if (!action)
    {
        return;
    }
    action->setNetwork(m_network);
    m_actions.append(action.get());
    addRunningTask(std::move(action));
}

const QByteArray& NetJob::response() const noexcept
{
    static const QByteArray empty;
    return m_actions.isEmpty() ? empty : m_actions.constFirst()->response();
}

QByteArray NetJob::takeResponse() noexcept
{
    return m_actions.isEmpty() ? QByteArray()
                               : m_actions.constFirst()->takeResponse();
}

void NetJob::executeTask()
{
    m_try = 1;
    ConcurrentTask::executeTask();
}

void NetJob::startNext()
{
    // Don't retry the downloads abort() moved into m_failed
    if (m_aborted)
    {
        return;
    }

    if (m_queue.isEmpty() && m_doing.isEmpty())
    {
        // We're finished, check for failures and retry retryable actions (up to
        // 3 attempts total)
        if (!m_failed.isEmpty() && m_try < 3)
        {
            QList<Task*> retryable;
            for (Task* task : std::as_const(m_failed))
            {
                const auto* action = qobject_cast<NetAction*>(task);
                if (action != nullptr && !action->shouldRetry())
                {
                    continue;
                }
                retryable.append(task);
            }
            if (!retryable.isEmpty())
            {
                m_try += 1;
                for (Task* task : retryable)
                {
                    m_failed.remove(task);
                    requeueFailedTask(task);
                }
                updateState();
                const int queued = static_cast<int>(m_queue.size());
                const int num_starts = qMin(m_total_max_size, queued);
                for (int i = 0; i < num_starts; ++i)
                {
                    ConcurrentTask::startNext();
                }
                return;
            }
        }
        if (!m_failed.isEmpty() && isRunning() && !m_aborted)
        {
            // Out of retries (or only non-retryable failures remain)
            QList<QString> failures;
            for (Task* task : std::as_const(m_failed))
            {
                const auto* action = qobject_cast<NetAction*>(task);
                const QString label =
                    action != nullptr
                        ? action->url().toString(QUrl::RemoveUserInfo |
                                                 QUrl::RemoveQuery |
                                                 QUrl::RemoveFragment)
                        : QString();
                const QString reason = task->failReason();
                if (!label.isEmpty() && !reason.isEmpty())
                {
                    failures.append(u"%1 (%2)"_s.arg(label, reason));
                }
                else if (!reason.isEmpty())
                {
                    failures.append(reason);
                }
                else if (!label.isEmpty())
                {
                    failures.append(label);
                }
            }
            emitFailed(tr("Failed to download:\n%1")
                           .arg(failures.join(u"\n"_s)));
            return;
        }
    }

    ConcurrentTask::startNext();
}

int NetJob::size() const
{
    return m_queue.size() + m_doing.size() + m_done.size();
}

bool NetJob::canAbort() const
{
    bool can_fully_abort = true;

    // can abort the downloads on the queue?
    for (const Task* task : m_queue)
    {
        can_fully_abort &= task->canAbort();
    }

    // can abort the active downloads?
    for (const Task* task : m_doing)
    {
        can_fully_abort &= task->canAbort();
    }

    return can_fully_abort;
}

bool NetJob::abort()
{
    if (isFinished())
    {
        return true;
    }

    for (Task* task : std::as_const(m_queue))
    {
        m_failed.insert(task);
    }
    for (Task* task : std::as_const(m_doing))
    {
        m_failed.insert(task);
    }
    return ConcurrentTask::abort();
}

QList<NetAction*> NetJob::getFailedActions() const
{
    QList<NetAction*> failed;
    for (Task* task : m_failed)
    {
        if (auto* action = qobject_cast<NetAction*>(task))
        {
            failed.push_back(action);
        }
    }
    return failed;
}

QList<QString> NetJob::getFailedFiles() const
{
    QList<QString> failed;
    for (Task* task : m_failed)
    {
        if (auto* action = qobject_cast<NetAction*>(task))
        {
            failed.append(action->url().toString());
        }
    }
    return failed;
}

void NetJob::updateState()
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
    else
    {
        m_auto_status = tr("Downloading");
        setStatus(m_auto_status);
    }
    emitTransferDetails(true);
}

#include "moc_NetJob.cpp"
