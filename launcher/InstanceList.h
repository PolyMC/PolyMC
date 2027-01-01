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

#pragma once

#include <QAbstractListModel>
#include <QFuture>
#include <QFutureWatcher>
#include <QHash>
#include <QList>
#include <QObject>
#include <QSet>
#include <QStack>
#include <QString>
#include <QStringList>
#include <QStringView>
#include <QVariant>

#include <cstdint>

#include "InstanceGroups.h"
#include "minecraft/MinecraftInstance.h"
#include "settings/SettingsObject.h"
#include "tasks/Task.h"

class QFileSystemWatcher;
class InstanceTask;
struct InstanceName;

class InstanceList : public QAbstractListModel
{
    Q_OBJECT

public:
    explicit InstanceList(SettingsObjectPtr settings, const QString& dir,
                          QObject* parent = nullptr, bool read_only = false);
    ~InstanceList() override;

    QModelIndex index(int row, int column = 0,
                      const QModelIndex& parent = QModelIndex()) const override;
    int rowCount(const QModelIndex& parent = QModelIndex()) const override;
    QVariant data(const QModelIndex& index, int role) const override;
    Qt::ItemFlags flags(const QModelIndex& index) const override;
    bool setData(const QModelIndex& index, const QVariant& value,
                 int role) override;

    enum AdditionalRoles
    {
        GroupRole = Qt::UserRole,
        InstancePointerRole = 0x34B1CB48,
        InstanceIDRole = 0x34B1CB49
    };

    enum InstListError
    {
        NoError = 0,
        UnknownError
    };

    [[nodiscard]] InstancePtr at(int i) const
    {
        return m_instances.at(i);
    }

    [[nodiscard]] int count() const
    {
        return static_cast<int>(m_instances.count());
    }

    InstListError loadList();
    void saveNow();

    [[nodiscard]] InstancePtr getInstanceById(const QString& id) const;
    [[nodiscard]] InstancePtr getInstanceByManagedName(
        const QString& name) const;
    [[nodiscard]] InstancePtr findManagedPackInstance(
        QStringView type, QStringView id, const QStringList& names,
        QStringView source = {}, bool matchsource = false) const;
    [[nodiscard]] QModelIndex getInstanceIndexById(const QString& id) const;

    [[nodiscard]] QStringList getGroups() const;
    [[nodiscard]] bool isGroupCollapsed(const QString& group) const;
    [[nodiscard]] GroupId getInstanceGroup(const InstanceId& id) const;
    bool setInstanceGroup(const InstanceId& id, const GroupId& name);
    void deleteGroup(const GroupId& name);

    bool trashInstance(const InstanceId& id);
    [[nodiscard]] bool trashedSomething() const;
    void undoTrashInstance();
    bool deleteInstance(const InstanceId& id);

    Task* wrapInstanceTask(InstanceTask* task);
    QString getStagedInstancePath();
    bool commitStagedInstance(const QString& path, const InstanceName& name,
                              const QString& group, bool overwrite,
                              const QString& target = QString(),
                              bool* permanent = nullptr,
                              bool* preserved = nullptr,
                              QString* committed_id = nullptr,
                              bool* group_saved = nullptr,
                              InstanceTask* task = nullptr,
                              bool* pre_commit_done = nullptr,
                              QString* error_out = nullptr);
    bool destroyStagingPath(const QString& path);
    bool cleanupStaleStaging();

    int64_t getTotalPlayTime();

    Qt::DropActions supportedDragActions() const override;
    Qt::DropActions supportedDropActions() const override;
    bool canDropMimeData(const QMimeData* data, Qt::DropAction action, int row,
                         int column, const QModelIndex& parent) const override;
    bool dropMimeData(const QMimeData* data, Qt::DropAction action, int row,
                      int column, const QModelIndex& parent) override;
    QStringList mimeTypes() const override;
    QMimeData* mimeData(const QModelIndexList& indexes) const override;

Q_SIGNALS:
    void dataIsInvalid();
    void instancesChanged();
    void instanceSelectRequest(QString id);
    void trashInstanceFailed(QString id, QString name);
    void deleteInstanceFailed(QString id, QString name);
    void trashInstanceFinished(QString id, bool ok, QString trashed_location);
    void deleteInstanceFinished(QString id, bool ok);

public Q_SLOTS:
    void onSettingChanged(const QString& id, const QVariant& value);
    void onGroupStateChanged(const QString& group, bool collapsed);

private Q_SLOTS:
    void propertiesChanged(MinecraftInstance* inst);
    void providerUpdated();
    void instanceDirContentsChanged(const QString& path);
    void onPendingTaskFinished();

private:
    enum class PendingOp
    {
        Trash,
        Delete,
        Restore,
    };

    struct PendingResult
    {
        bool ok = false;
        QString trashed_location;
    };

    struct PendingTask
    {
        PendingOp op = PendingOp::Trash;
        InstanceId id;
        QString name;
        QString instance_root;
        GroupId group_name;
        QFutureWatcher<PendingResult>* watcher = nullptr;
    };

    struct TrashHistoryItem
    {
        QString m_id;
        QString m_poly_path;
        QString m_trash_path;
        QString m_group_name;
    };

    [[nodiscard]] int getInstIndex(const MinecraftInstance* inst) const;
    void rebuildRowIndex();
    void updateTotalPlayTime();
    void add(const QList<InstancePtr>& list);
    void removeInstanceRange(int& front, int& back, int current);
    InstancePtr takeInstanceForRemoval(const InstanceId& id);
    void startPendingTask(PendingTask task, QFuture<PendingResult> future);
    static PendingResult runTrashWorker(QString inst_dir,
                                        QString instance_root);
    static PendingResult runDeleteWorker(QString inst_dir,
                                         QString instance_root);
    static PendingResult runRestoreWorker(QString trash_path,
                                          QString poly_path);
    bool saveGroupList();
    QList<InstanceId> discoverInstances();
    InstancePtr loadInstance(const InstanceId& id);

    int64_t m_total_play_time = 0;
    bool m_instances_probed = false;
    bool m_read_only = false;

    QList<InstancePtr> m_instances;
    QHash<InstanceId, int> m_id_to_row;
    QSet<InstanceId> m_discovered_ids;
    QSet<InstanceId> m_pending_ids;
    QList<PendingTask> m_pending_tasks;

    SettingsObjectPtr m_global_settings;
    QString m_inst_dir;
    QFileSystemWatcher* m_watcher = nullptr;
    InstanceGroups m_groups;
    QStack<TrashHistoryItem> m_trash_history;
};
