// SPDX-License-Identifier: GPL-3.0-only
/*
 *  PolyMC - Minecraft Launcher
 *  Copyright (c) 2022 flowln <flowlnlnln@gmail.com>
 *  Copyright (C) 2022 Sefa Eyeoglu <contact@scrumplex.net>
 *  Copyright (c) 2026 crueter <crueter@crueter.xyz>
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

#pragma once

#include <QAbstractListModel>
#include <QDir>
#include <QHash>
#include <QList>
#include <QPointer>
#include <QString>
#include <QStringList>
#include <QStringView>
#include <QVariant>

#include <map>
#include <span>
#include <vector>

#include "Resource.h"
#include "Result.h"
#include "tasks/Task.h"

class Mod;
class QFileSystemWatcher;
class QSortFilterProxyModel;
class QThreadPool;
class QTimer;

/** A model for external resource folders (mods, resource/data/shader/texture
 *  packs). External users do not own resources; their lifetime is tied to the
 *  model.
 */
class ResourceFolderModel final : public QAbstractListModel
{
    Q_OBJECT
public:
    enum class Kind
    {
        Generic,
        Mod,
        ResourcePack,
        DataPack,
        ShaderPack,
        TexturePack,
    };

    enum class Column
    {
        Active,
        Name,
        Version,
        PackFormat,
        Date,
        Source,
        UpdateChecks,
    };

    explicit ResourceFolderModel(QDir dir, Kind kind = Kind::Generic,
                                 bool indexed = false,
                                 QObject* parent = nullptr,
                                 bool read_only = false);
    ~ResourceFolderModel() override;

    [[nodiscard]] bool isReadOnly() const noexcept
    {
        return m_read_only;
    }

    [[nodiscard]] Kind kind() const noexcept
    {
        return m_kind;
    }

    bool startWatching(const QStringList& paths);
    bool stopWatching(const QStringList& paths);
    bool startWatching();
    bool stopWatching();

    [[nodiscard]] bool isIndexed() const noexcept
    {
        return m_is_indexed;
    }
    [[nodiscard]] bool isUpdating() const noexcept
    {
        return m_current_update_task != nullptr;
    }
    [[nodiscard]] QDir indexDir() const
    {
        return {QStringLiteral("%1/.index").arg(m_dir.absolutePath())};
    }

    [[nodiscard]] bool hasResourceFile(QStringView filename) const;
    [[nodiscard]] Result<> installResource(QString path);
    bool uninstallResource(QString filename, bool preserve = false);
    bool deleteResources(const QModelIndexList& indexes);
    bool setResourceEnabled(const QModelIndexList& indexes,
                            EnableAction action);

    [[nodiscard]] QList<Resource*> selectedResources(
        const QModelIndexList& indexes);
    [[nodiscard]] QList<Resource*> allResources();
    [[nodiscard]] QList<Mod*> allMods();

    /** Creates a new update task and starts it. Returns false if an update is
     *  already underway (scheduling a follow-up update). */
    bool update();

    /** Creates a new parse task, if needed, for 'resource' and starts it. */
    void resolveResource(Resource* resource);

    [[nodiscard]] size_t size() const noexcept
    {
        return m_resources.size();
    }
    [[nodiscard]] bool empty() const noexcept
    {
        return m_resources.empty();
    }
    [[nodiscard]] Resource* at(int index)
    {
        return m_resources.at(static_cast<size_t>(index)).get();
    }
    [[nodiscard]] const Resource* at(int index) const
    {
        return m_resources.at(static_cast<size_t>(index)).get();
    }
    [[nodiscard]] const std::vector<Resource::Ptr>& all() const noexcept
    {
        return m_resources;
    }
    [[nodiscard]] const QDir& dir() const noexcept
    {
        return m_dir;
    }

    [[nodiscard]] std::span<const Column> columns() const noexcept;
    [[nodiscard]] int columnIndex(Column column) const noexcept;

    [[nodiscard]] int rowCount(const QModelIndex& = {}) const override
    {
        return static_cast<int>(m_resources.size());
    }
    [[nodiscard]] int columnCount(const QModelIndex& = {}) const override
    {
        return static_cast<int>(columns().size());
    }

    [[nodiscard]] Qt::DropActions supportedDropActions() const override;
    [[nodiscard]] Qt::ItemFlags flags(const QModelIndex& index) const override;
    [[nodiscard]] QStringList mimeTypes() const override;
    bool dropMimeData(const QMimeData* data, Qt::DropAction action, int row,
                      int column, const QModelIndex& parent) override;

    [[nodiscard]] bool validateIndex(const QModelIndex& index) const;

    [[nodiscard]] QVariant data(const QModelIndex& index,
                                int role = Qt::DisplayRole) const override;
    bool setData(const QModelIndex& index, const QVariant& value,
                 int role = Qt::EditRole) override;
    [[nodiscard]] QVariant headerData(
        int section, Qt::Orientation orientation,
        int role = Qt::DisplayRole) const override;

    QSortFilterProxyModel* createFilterProxyModel(QObject* parent = nullptr);
    [[nodiscard]] SortType columnToSortKey(size_t column) const;
    [[nodiscard]] bool canInteract() const noexcept
    {
        return !m_read_only && m_can_interact;
    }
    [[nodiscard]] bool canAdd() const noexcept
    {
        return !m_read_only && (m_can_interact || m_can_add);
    }
    [[nodiscard]] bool hasActiveTasks() const noexcept
    {
        return m_current_update_task != nullptr || !m_active_parse_tasks.empty();
    }

public Q_SLOTS:
    void enableInteraction(bool enabled);
    void disableInteraction(bool disabled)
    {
        enableInteraction(!disabled);
    }
    void enableAdding(bool enabled);

Q_SIGNALS:
    void updateFinished();
    void parseFinished();

private Q_SLOTS:
    void directoryChanged(const QString& path);
    void onUpdateSucceeded();
    void updateTaskFinished();
    void parseTaskFinished();

private:
    struct ActiveParseTask
    {
        Task::Ptr m_task;
        QPointer<Resource> m_resource;
    };

    [[nodiscard]] Task* createUpdateTask();
    bool updateUnchangedResource(Resource* current, Resource* updated);
    [[nodiscard]] bool isUpdateLocked(int row) const;
    [[nodiscard]] QVariant sourceIcon(int row) const;
    [[nodiscard]] QString sourceToolTip(int row) const;
    [[nodiscard]] QString updateCheckText(int row) const;
    [[nodiscard]] QString updateCheckToolTip(int row) const;
    [[nodiscard]] QString packFormatToolTip() const;

    void applyUpdates(std::map<QString, Resource::Ptr>& resources);
    void abortParseTaskFor(const Resource& resource);
    void watchIndexDirIfPresent();

    Kind m_kind = Kind::Generic;
    bool m_can_interact = true;
    bool m_can_add = false;
    bool m_is_indexed = false;
    bool m_read_only = false;
    bool m_first_folder_load = true;
    QDir m_dir;
    std::vector<Resource::Ptr> m_resources;

    QFileSystemWatcher* m_watcher = nullptr;
    QTimer* m_watcher_update_timer = nullptr;
    QThreadPool* m_thread_pool = nullptr;
    bool m_is_watching = false;

    Task::Ptr m_current_update_task;
    bool m_scheduled_update = false;

    QHash<QString, int> m_resources_index;
    std::map<int, ActiveParseTask> m_active_parse_tasks;
    QHash<Task*, int> m_parse_task_tickets;
    int m_next_resolution_ticket = 0;
};
