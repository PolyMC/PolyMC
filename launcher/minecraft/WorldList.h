/* Copyright 2015-2021 MultiMC Contributors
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

#include <optional>

#include <QList>
#include <QString>
#include <QStringList>
#include <QDir>
#include <QFileInfo>
#include <QAbstractListModel>
#include <QFutureWatcher>
#include <QMimeData>
#include "Result.h"
#include "minecraft/World.h"

class QFileSystemWatcher;

class WorldList : public QAbstractListModel
{
    Q_OBJECT
public:
    enum Columns
    {
        NameColumn,
        GameModeColumn,
        LastPlayedColumn,
        SizeColumn
    };

    enum Roles
    {
        FolderRole = Qt::UserRole + 1,
        SeedRole,
        NameRole,
        GameModeRole,
        LastPlayedRole,
        SizeRole,
        IconFileRole
    };

    [[nodiscard]] static Result<QList<World>> scanDirectory(
        const QString& path);

    WorldList(const QString& dir, bool read_only = false);
    ~WorldList() override;

    [[nodiscard]] bool isReadOnly() const noexcept
    {
        return m_read_only;
    }

    QVariant data(const QModelIndex& index,
                  int role = Qt::DisplayRole) const override;

    int rowCount(const QModelIndex& /*parent*/ = QModelIndex()) const override
    {
        return static_cast<int>(size());
    }
    QVariant headerData(int section, Qt::Orientation orientation,
                        int role = Qt::DisplayRole) const override;
    int columnCount(const QModelIndex& parent) const override;

    size_t size() const
    {
        return worlds.size();
    }
    bool empty() const
    {
        return size() == 0;
    }
    World& operator[](size_t index)
    {
        return worlds[index];
    }

    /// Reloads the mod list and returns true if the list changed.
    virtual bool update();

    /// Install a world from location
    void installWorld(const QFileInfo& filename);
    /// Queue one or more worlds for asynchronous installation
    bool queueWorldInstalls(const QList<QFileInfo>& files);

    /// Deletes the mod at the given index.
    virtual bool deleteWorld(int index);

    /// Removes the world icon, if any
    virtual bool resetIcon(int row);

    /// Deletes all the selected mods
    virtual bool deleteWorlds(int first, int last);

    /// flags, mostly to support drag&drop
    Qt::ItemFlags flags(const QModelIndex& index) const override;
    /// get data for drag action
    QMimeData* mimeData(const QModelIndexList& indexes) const override;
    /// get the supported mime types
    QStringList mimeTypes() const override;
    /// process data from drop action
    bool dropMimeData(const QMimeData* data, Qt::DropAction action, int row,
                      int column, const QModelIndex& parent) override;
    /// what drag actions do we support?
    Qt::DropActions supportedDragActions() const override;

    /// what drop actions do we support?
    Qt::DropActions supportedDropActions() const override;

    void startWatching();
    void stopWatching();

    virtual bool isValid();

    QDir dir() const
    {
        return m_dir;
    }

    const QList<World>& allWorlds() const
    {
        return worlds;
    }

    std::optional<World> worldAt(int row) const;

private Q_SLOTS:
    void directoryChanged(QString path);

Q_SIGNALS:
    void changed();

private:
    void updateFinished();
    void startPendingInstalls();
    void installFinished();

protected:
    QFileSystemWatcher* m_watcher;
    bool is_watching;
    bool m_read_only = false;
    QDir m_dir;
    QList<World> worlds;
    QFutureWatcher<QList<World>> m_update_watcher;
    bool m_update_pending = false;
    QFutureWatcher<void> m_install_watcher;
    QList<QFileInfo> m_pending_installs;
    bool m_resume_watching_after_install = false;
};
