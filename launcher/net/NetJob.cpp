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

#include <algorithm>
#include <utility>

bool NetJob::addNetAction(NetAction::Ptr action)
{
    action->m_index_within_job = m_queue.size();
    m_queue.append(action);

    action->setNetwork(m_network);

    return true;
}

void NetJob::addRunningAction(NetAction::Ptr action)
{
    if (!action)
    {
        return;
    }
    action->m_index_within_job = size();
    action->setNetwork(m_network);
    addRunningTask(std::move(action));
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
        // We're finished, check for failures and retry if we can (up to 3
        // times)
        if (!m_failed.isEmpty() && m_try < 3)
        {
            m_try += 1;
            while (!m_failed.isEmpty())
            {
                auto task = m_failed.take(*m_failed.keyBegin());
                requeueFailedTask(task);
            }
            updateState();
            const int num_starts =
                std::min(m_total_max_size, static_cast<int>(m_queue.size()));
            for (int i = 0; i < num_starts; ++i)
            {
                ConcurrentTask::startNext();
            }
            return;
        }
        else if (!m_failed.isEmpty() && isRunning() && !m_aborted)
        {
            // Out of retries, tell everyone which files couldn't be downloaded
            emitFailed(tr("Job '%1' failed to process:\n%2")
                           .arg(objectName(), getFailedFiles().join("\n")));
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
    bool canFullyAbort = true;

    // can abort the downloads on the queue?
    for (const auto& part : m_queue)
    {
        canFullyAbort &= part->canAbort();
    }

    // can abort the active downloads?
    for (const auto& part : m_doing)
    {
        canFullyAbort &= part->canAbort();
    }

    return canFullyAbort;
}

bool NetJob::abort()
{
    bool fullyAborted = true;

    // Stop any startNext() calls that are still queued from starting more
    // downloads
    m_aborted = true;

    // fail all downloads on the queue
    for (const auto& task : std::as_const(m_queue))
    {
        m_failed.insert(task.get(), task);
    }
    m_queue.clear();

    // abort active downloads
    m_details_owner = nullptr;
    m_subtask_labels.clear();
    m_active_label.clear();
    auto toKill = m_doing.values();
    m_doing.clear();
    for (auto part : std::as_const(toKill))
    {
        disconnect(part.get(), nullptr, this, nullptr);
        m_failed.insert(part.get(), part);
        fullyAborted &= part->abort();
    }

    if (fullyAborted)
    {
        emitAborted();
    }
    else
    {
        emitFailed(tr("Failed to abort all tasks in the NetJob!"));
    }

    return fullyAborted;
}

QList<NetAction*> NetJob::getFailedActions()
{
    QList<NetAction*> failed;
    for (const auto& index : std::as_const(m_failed))
    {
        if (auto* action = dynamic_cast<NetAction*>(index.get()))
        {
            failed.push_back(action);
        }
    }
    return failed;
}

QList<QString> NetJob::getFailedFiles()
{
    QList<QString> failed;
    for (const auto& index : std::as_const(m_failed))
    {
        if (auto* action = dynamic_cast<NetAction*>(index.get()))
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
    if (!m_custom_status.isEmpty())
    {
        setStatus(m_custom_status);
    }
    else if (!m_name.isEmpty())
    {
        m_auto_status = m_name;
        setStatus(m_auto_status);
    }
    else
    {
        m_auto_status = tr("Executing %1 task(s) (%2 out of %3 are done)")
                            .arg(QString::number(m_doing.count()),
                                 QString::number(m_done.count()),
                                 QString::number(m_total_size));
        setStatus(m_auto_status);
    }
    emitTransferDetails(true);
}

#include "moc_NetJob.cpp"
