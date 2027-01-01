// SPDX-License-Identifier: GPL-3.0-only
/*
 *  PolyMC - Minecraft Launcher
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

#include "InstanceStaging.h"
#include "Logging.h"

#include <QDebug>
#include <QUuid>

#include <utility>

#include "FileSystem.h"
#include "InstanceList.h"

#ifdef Q_OS_WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#endif

using namespace Qt::StringLiterals;

namespace
{
constexpr unsigned k_max_backoff = 16;
}  // namespace

InstanceStaging::InstanceStaging(InstanceList* parent, InstanceTask* child,
                                 QString path, const InstanceName& name,
                                 QString group)
    : m_parent(parent),
      m_staging_path(std::move(path)),
      m_child(child),
      m_instance_name(name),
      m_group_name(std::move(group))
{
    connect(child, &Task::succeeded, this, &InstanceStaging::childSucceeded);
    connect(child, &Task::failed, this, &InstanceStaging::childFailed);
    connect(child, &Task::aborted, this, &InstanceStaging::childAborted);
    connect(child, &Task::abortStatusChanged, this,
            &InstanceStaging::setAbortable);
    connect(child, &Task::status, this, &InstanceStaging::setStatus);
    connect(child, &Task::progress, this, &InstanceStaging::setProgress);
    connect(child, &Task::progressFormat, this,
            &InstanceStaging::setProgressFormat);
    connect(child, &Task::details, this, &Task::details);

    m_backoff_timer.setSingleShot(true);
    connect(&m_backoff_timer, &QTimer::timeout, this,
            &InstanceStaging::childSucceeded);
}

QString InstanceStaging::createStagingPath(const QString& root)
{
    const QString key = QUuid::createUuid().toString();
    const QString temp_dir = u".LAUNCHER_TEMP/"_s;
    const QString relative_path = FS::pathCombine(temp_dir, key);
    const QString path = FS::pathCombine(root, relative_path);
    if (!FS::ensureFolderPathExists(path))
    {
        return QString();
    }
#ifdef Q_OS_WIN32
    const QString temp_path = FS::pathCombine(root, temp_dir);
    SetFileAttributesW(
        temp_path.toStdWString().c_str(),
        FILE_ATTRIBUTE_HIDDEN | FILE_ATTRIBUTE_NOT_CONTENT_INDEXED);
#endif
    return path;
}

bool InstanceStaging::destroyStagingPath(const QString& path)
{
    return FS::deletePath(path);
}

bool InstanceStaging::abort()
{
    if (!canAbort())
    {
        return false;
    }
    return m_child->abort();
}

bool InstanceStaging::canAbort() const
{
    return m_child && m_child->canAbort();
}

void InstanceStaging::cancelAndDestroyStaging()
{
    m_cancelled = true;
    m_backoff_timer.stop();
    if (m_child)
    {
        disconnect(m_child.get(), nullptr, this, nullptr);
        if (m_child->isRunning() && m_child->canAbort())
        {
            m_child->abort();
        }
        // Delete synchronously (rather than deleteLater()) so background copy
        // workers (e.g. InstanceCopyTask::m_copyFuture) finish and join before
        // we remove the staging directory or exit the event loop.
        delete m_child.release();
    }
    if (!m_staging_path.isEmpty() && m_committed_id.isEmpty())
    {
        destroyStagingPath(m_staging_path);
        m_staging_path.clear();
    }
}

void InstanceStaging::executeTask()
{
    if (m_staging_path.isEmpty())
    {
        emitFailed(
            tr("Failed to create a temporary folder for the instance in "
               "the instances folder."));
        return;
    }
    m_child->start();
}

QStringList InstanceStaging::warnings() const
{
    return m_child->warnings();
}

void InstanceStaging::childSucceeded()
{
    if (m_cancelled)
    {
        return;
    }
    const unsigned sleep_time = m_backoff;
    const unsigned next_backoff = m_backoff * 2;
    m_backoff = qMin(next_backoff, k_max_backoff);
    bool permanent_failure = false;
    bool group_saved = true;
    if (m_parent->commitStagedInstance(
            m_staging_path, m_instance_name, m_group_name,
            m_child->shouldOverride(), m_child->targetInstanceId(),
            &permanent_failure, &m_worlds_preserved, &m_committed_id,
            &group_saved))
    {
        if (!group_saved)
        {
            emitFailed(
                m_group_name.isEmpty()
                    ? tr("Instance '%1' was created, but its group assignment "
                         "could not be saved.")
                          .arg(m_committed_id)
                    : tr("Instance '%1' was created, but its group '%2' could "
                         "not be saved.")
                          .arg(m_committed_id, m_group_name));
            return;
        }
        emitSucceeded();
        return;
    }

    if (permanent_failure)
    {
        m_parent->destroyStagingPath(m_staging_path);
        emitFailed(
            tr("Failed to commit instance because existing worlds could not "
               "be safely preserved."));
        return;
    }

    if (sleep_time == k_max_backoff)
    {
        m_parent->destroyStagingPath(m_staging_path);
        emitFailed(
            tr("Failed to commit instance, even after multiple retries. It "
               "is being blocked by something."));
        return;
    }

    qCDebug(lcLauncher) << "Failed to commit instance" << m_instance_name.name()
                        << "Initiating backoff:" << sleep_time;
    setStatus(tr("Finalizing instance"));
    setProgressFormat(QString());
    setProgress(0, 0);
    Q_EMIT details(QString());
    m_backoff_timer.start(static_cast<int>(sleep_time * 500));
}

void InstanceStaging::childFailed(const QString& reason)
{
    if (m_cancelled)
    {
        return;
    }
    m_parent->destroyStagingPath(m_staging_path);
    emitFailed(reason);
}

void InstanceStaging::childAborted()
{
    if (m_cancelled)
    {
        return;
    }
    m_parent->destroyStagingPath(m_staging_path);
    emitAborted();
}

#include "moc_InstanceStaging.cpp"
