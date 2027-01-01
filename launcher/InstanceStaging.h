// SPDX-License-Identifier: GPL-3.0-only
/*
 *  PolyMC - Minecraft Launcher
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
 */

#pragma once

#include <QString>
#include <QStringList>
#include <QTimer>

#include "InstanceTask.h"
#include "QObjectPtr.h"
#include "tasks/Task.h"

class InstanceList;

class InstanceStaging : public Task
{
    Q_OBJECT
public:
    InstanceStaging(InstanceList* parent, InstanceTask* child, QString path,
                    const InstanceName& name, QString group);
    ~InstanceStaging() override = default;

    static QString createStagingPath(const QString& root);
    static bool destroyStagingPath(const QString& path);
    static bool cleanupStagingRoot(const QString& root);

    bool abort() override;
    bool canAbort() const override;
    void cancelAndDestroyStaging();

    [[nodiscard]] bool isCommitting() const noexcept
    {
        return m_commit_started;
    }

    [[nodiscard]] const QString& committedInstanceId() const noexcept
    {
        return m_committed_id;
    }

    [[nodiscard]] const ModPlatform::ModpackActionRequired& actionRequired()
        const noexcept;
    [[nodiscard]] const QList<ModPlatform::BlockedModInfo>& blockedMods()
        const noexcept;
    [[nodiscard]] const QList<ModPlatform::UntrustedModInfo>& untrustedMods()
        const noexcept;
    [[nodiscard]] bool wasNetworkError() const noexcept;
    [[nodiscard]] bool wasNotFoundError() const noexcept;
    [[nodiscard]] bool wasAuthError() const noexcept;
    QStringList warnings() const override;

protected:
    void executeTask() override;

private Q_SLOTS:
    void childSucceeded();
    void childFailed(const QString& reason);
    void childAborted();

private:
    InstanceList* m_parent = nullptr;
    /*
     * Antivirus software on Windows can briefly hold files open while the
     * launcher extracts/creates an instance; exponential backoff retries the
     * final move into place until the lock clears.
     */
    unsigned m_backoff = 1;
    QString m_staging_path;
    unique_qobject_ptr<InstanceTask> m_child;
    InstanceName m_instance_name;
    QString m_group_name;
    QString m_committed_id;
    QTimer m_backoff_timer;
    bool m_abort_requested = false;
    bool m_commit_started = false;
    bool m_worlds_preserved = false;
    bool m_pre_commit_done = false;
    bool m_cancelled = false;
};
