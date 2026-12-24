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

#include <QFutureWatcher>
#include <QString>
#include <QStringList>
#include <QTimer>

#include "ExponentialSeries.h"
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
    ~InstanceStaging() override;

    static QString createStagingPath(const QString& root);
    static bool destroyStagingPath(const QString& path);

    bool abort() override;
    bool canAbort() const override;

protected:
    void executeTask() override;
    QStringList warnings() const override;

private Q_SLOTS:
    void writeDownloadRecord();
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
    ExponentialSeries m_backoff;
    QString m_staging_path;
    unique_qobject_ptr<InstanceTask> m_child;
    InstanceName m_instance_name;
    QString m_group_name;
    QTimer m_backoff_timer;
    QFutureWatcher<bool> m_record_watcher;
};
