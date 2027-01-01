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

#include <QDateTime>
#include <QDebug>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QUuid>

#include <utility>

#include "FileSystem.h"
#include "InstanceList.h"

#ifdef Q_OS_WIN
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#else
#include <sys/stat.h>
#endif

using namespace Qt::StringLiterals;

namespace
{
constexpr unsigned k_max_backoff = 16;
constexpr qint64 k_stale_staging_age_secs = 24LL * 60 * 60;

bool pathMtimeSecsNoFollow(const QString& path, qint64& out_secs) noexcept
{
#ifdef Q_OS_WIN
    WIN32_FILE_ATTRIBUTE_DATA data{};
    if (!GetFileAttributesExW(path.toStdWString().c_str(),
                              GetFileExInfoStandard, &data))
    {
        return false;
    }
    ULARGE_INTEGER uli{};
    uli.LowPart = data.ftLastWriteTime.dwLowDateTime;
    uli.HighPart = data.ftLastWriteTime.dwHighDateTime;
    constexpr quint64 k_win_to_unix_epoch_100ns = 116444736000000000ULL;
    out_secs = uli.QuadPart >= k_win_to_unix_epoch_100ns
                   ? static_cast<qint64>(
                         (uli.QuadPart - k_win_to_unix_epoch_100ns) /
                         10000000ULL)
                   : 0;
    return true;
#else
    struct stat st{};
    const QByteArray encoded = QFile::encodeName(path);
    if (::lstat(encoded.constData(), &st) != 0)
    {
        return false;
    }
    out_secs = st.st_mtime;
    return true;
#endif
}

bool isStagingEntryRecent(const QString& entry_path, bool is_link, bool is_dir,
                          qint64 cutoff_secs)
{
    qint64 mtime_secs = 0;
    if (!pathMtimeSecsNoFollow(entry_path, mtime_secs) ||
        mtime_secs >= cutoff_secs)
    {
        return true;
    }
    if (is_link || !is_dir)
    {
        return false;
    }

    QStringList pending_dirs = {entry_path};
    while (!pending_dirs.isEmpty())
    {
        const QString dir_path = pending_dirs.takeLast();
        const QDir dir(dir_path);
        if (!dir.isReadable())
        {
            return true;
        }
        const QFileInfoList children = dir.entryInfoList(
            QDir::AllEntries | QDir::Hidden | QDir::System |
            QDir::NoDotAndDotDot);
        for (const QFileInfo& child : children)
        {
            const QString child_path =
                FS::pathCombine(dir_path, child.fileName());
            qint64 child_mtime = 0;
            if (!pathMtimeSecsNoFollow(child_path, child_mtime) ||
                child_mtime >= cutoff_secs)
            {
                return true;
            }
            const bool child_is_link = child.isSymLink() || child.isJunction();
            if (!child_is_link && child.isDir())
            {
                pending_dirs.append(child_path);
            }
        }
    }
    return false;
}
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

bool InstanceStaging::cleanupStagingRoot(const QString& root)
{
    if (root.isEmpty())
    {
        return false;
    }

    const QString temp_path = FS::pathCombine(root, u".LAUNCHER_TEMP"_s);
    const QFileInfo temp_info(temp_path);
    if (temp_info.isSymLink() || temp_info.isJunction())
    {
        qCWarning(lcLauncher)
            << "Refusing to clean up symlinked staging dir:" << temp_path;
        return false;
    }
    if (!temp_info.exists() || !temp_info.isDir())
    {
        return true;
    }

    const QString canonical_root = QFileInfo(root).canonicalFilePath();
    const QString canonical_temp = temp_info.canonicalFilePath();
    if (canonical_root.isEmpty() || canonical_temp.isEmpty() ||
        !FS::isPathInside(canonical_root, canonical_temp, false) ||
        QFileInfo(canonical_temp).fileName() != ".LAUNCHER_TEMP"_L1)
    {
        qCWarning(lcLauncher)
            << "Refusing to clean up staging dir outside instances root:"
            << temp_path;
        return false;
    }

    const QDir temp_dir(canonical_temp);
    const QFileInfoList entries = temp_dir.entryInfoList(
        QDir::AllEntries | QDir::Hidden | QDir::System | QDir::NoDotAndDotDot);
    const qint64 cutoff_secs =
        QDateTime::currentSecsSinceEpoch() - k_stale_staging_age_secs;
    bool ok = true;
    for (const QFileInfo& entry : entries)
    {
        const QString child_path =
            FS::pathCombine(canonical_temp, entry.fileName());
        const bool is_link = entry.isSymLink() || entry.isJunction();
        if (!is_link && !FS::isPathInside(canonical_temp, child_path, false))
        {
            qCWarning(lcLauncher)
                << "Refusing to remove staging entry outside temp dir:"
                << child_path;
            ok = false;
            continue;
        }
        if (isStagingEntryRecent(child_path, is_link, entry.isDir(),
                                 cutoff_secs))
        {
            continue;
        }
        if (!FS::deletePath(child_path))
        {
            qCWarning(lcLauncher)
                << "Failed to remove stale staging entry:" << child_path;
            ok = false;
        }
    }
    return ok;
}

bool InstanceStaging::abort()
{
    if (m_commit_started)
    {
        return false;
    }
    m_abort_requested = true;
    if (m_child)
    {
        m_child->requestAbort();
        if (m_child->isRunning())
        {
            return m_child->abort();
        }
    }
    return false;
}

bool InstanceStaging::canAbort() const
{
    return !m_commit_started && m_child && m_child->canAbort();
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
    if (m_staging_path.isEmpty() || !m_child)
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
    return m_child ? m_child->warnings() : QStringList();
}

const ModPlatform::ModpackActionRequired& InstanceStaging::actionRequired()
    const noexcept
{
    static const ModPlatform::ModpackActionRequired k_empty;
    return m_child ? m_child->actionRequired() : k_empty;
}

const QList<ModPlatform::BlockedModInfo>& InstanceStaging::blockedMods()
    const noexcept
{
    static const QList<ModPlatform::BlockedModInfo> k_empty;
    return m_child ? m_child->blockedMods() : k_empty;
}

const QList<ModPlatform::UntrustedModInfo>& InstanceStaging::untrustedMods()
    const noexcept
{
    static const QList<ModPlatform::UntrustedModInfo> k_empty;
    return m_child ? m_child->untrustedMods() : k_empty;
}

bool InstanceStaging::wasNetworkError() const noexcept
{
    return m_child && m_child->wasNetworkError();
}

bool InstanceStaging::wasNotFoundError() const noexcept
{
    return m_child && m_child->wasNotFoundError();
}

bool InstanceStaging::wasAuthError() const noexcept
{
    return m_child && m_child->wasAuthError();
}

void InstanceStaging::childSucceeded()
{
    if (m_cancelled || !m_child)
    {
        return;
    }
    if ((m_abort_requested || m_child->isAbortRequested()) && !m_commit_started)
    {
        m_backoff_timer.stop();
        m_parent->destroyStagingPath(m_staging_path);
        emitAborted();
        return;
    }

    m_commit_started = true;
    setAbortable(false);

    const unsigned sleep_time = m_backoff;
    const unsigned next_backoff = m_backoff * 2;
    m_backoff = qMin(next_backoff, k_max_backoff);
    bool permanent_failure = false;
    bool group_saved = true;
    QString commit_error;
    if (m_parent->commitStagedInstance(
            m_staging_path, m_instance_name, m_group_name,
            m_child->shouldOverride(), m_child->targetInstanceId(),
            &permanent_failure, &m_worlds_preserved, &m_committed_id,
            &group_saved, m_child.get(), &m_pre_commit_done, &commit_error))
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
            !commit_error.isEmpty()
                ? commit_error
                : tr("Failed to commit instance because existing worlds could "
                     "not be safely preserved."));
        return;
    }

    if (sleep_time == k_max_backoff)
    {
        m_parent->destroyStagingPath(m_staging_path);
        emitFailed(
            !commit_error.isEmpty()
                ? commit_error
                : tr("Failed to commit instance, even after multiple retries. "
                     "It is being blocked by something."));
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
