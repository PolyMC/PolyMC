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

#include "InstanceList.h"
#include "Logging.h"

#include <QByteArray>
#include <QDebug>
#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QFileSystemWatcher>
#include <QMimeData>
#include <QThreadPool>
#include <QUuid>
#include <QtConcurrentRun>

#include <algorithm>
#include <memory>
#include <utility>

#include "FileSystem.h"
#include "InstanceStaging.h"
#include "InstanceTask.h"
#include "WatchLock.h"
#include "minecraft/MinecraftInstance.h"
#include "minecraft/PackProfile.h"
#include "net/Mode.h"
#include "settings/SettingsObject.h"

using namespace Qt::StringLiterals;

namespace
{
struct RemovedRow
{
    InstancePtr m_instance;
    int m_row = -1;
};

bool removedRowDescending(const RemovedRow& left, const RemovedRow& right)
{
    return left.m_row > right.m_row;
}

bool matchesManagedPackScope(const InstancePtr& instance, QStringView type,
                             QStringView id, QStringView source,
                             bool matchsource, bool allowunmanaged)
{
    if (!instance)
    {
        return false;
    }

    const QString inst_type = instance->getManagedPackType();
    if (inst_type != type)
    {
        if (!allowunmanaged || !inst_type.isEmpty())
        {
            return false;
        }
    }

    if (matchsource && instance->getManagedPackSource() != source)
    {
        return false;
    }

    if (!id.isEmpty())
    {
        const QString inst_id = instance->getManagedPackID();
        if (!inst_id.isEmpty() && inst_id != id)
        {
            return false;
        }
    }

    return true;
}

bool instancePathEntryExists(const QString& path)
{
    const QFileInfo info(path);
    return info.exists() || info.isSymLink() || info.isJunction();
}

bool isValidInstanceDirName(QStringView name) noexcept
{
    if (name.isEmpty() || name == "."_L1 || name == ".."_L1 ||
        name.contains(u'/') || name.contains(QChar(u'\0')))
    {
        return false;
    }
#ifdef Q_OS_WIN
    if (name.contains(u'\\') || name.contains(u':'))
    {
        return false;
    }
#endif
    return true;
}

bool isDirectInstanceChild(const QString& parent_canonical,
                           const QString& child_path)
{
    if (parent_canonical.isEmpty() || child_path.isEmpty())
    {
        return false;
    }
    const QFileInfo info(child_path);
    if (!isValidInstanceDirName(info.fileName()))
    {
        return false;
    }
    const QString parent = QDir(info.path()).canonicalPath();
    if (parent.isEmpty())
    {
        return false;
    }
#ifdef Q_OS_WIN
    return parent.compare(parent_canonical, Qt::CaseInsensitive) == 0;
#else
    return parent == parent_canonical;
#endif
}

bool isPlainDirectoryInfo(const QFileInfo& info)
{
    return info.isDir() && !info.isSymLink() && !info.isJunction();
}

QStringView normalizeSegmentForMatch(QStringView name) noexcept
{
#ifdef Q_OS_WIN
    while (name.endsWith(u' ') || name.endsWith(u'.'))
    {
        name.chop(1);
    }
#endif
    return name;
}

QStringView normalizeSegmentForMatch(const QString&&) = delete;

bool isInstanceGameDirName(QStringView name) noexcept
{
    const QStringView normalized = normalizeSegmentForMatch(name);
    return normalized.compare(".minecraft"_L1, Qt::CaseInsensitive) == 0 ||
           normalized.compare("minecraft"_L1, Qt::CaseInsensitive) == 0;
}

bool isInstanceSavesDirName(QStringView name) noexcept
{
    return normalizeSegmentForMatch(name).compare("saves"_L1,
                                                  Qt::CaseInsensitive) == 0;
}

bool preserveExistingWorldsForGameDir(const QString& dst_game_path,
                                      const QString& src_game_path,
                                      bool* permanent_failure)
{
    constexpr QDir::Filters k_all_entries =
        QDir::AllEntries | QDir::Hidden | QDir::System | QDir::NoDotAndDotDot;

    const QFileInfo dst_game_info(dst_game_path);
    if (!dst_game_info.exists() && !dst_game_info.isSymLink() &&
        !dst_game_info.isJunction())
    {
        return true;
    }

    if (dst_game_info.isSymLink() || dst_game_info.isJunction())
    {
        // FS::mergeFolders uses symlink_status and would unlink a symlinked or
        // junctioned game directory and replace it with an empty directory.
        qCWarning(lcLauncher)
            << "Refusing to overwrite symlinked or junctioned game directory"
            << dst_game_path;
        if (permanent_failure != nullptr)
        {
            *permanent_failure = true;
        }
        return false;
    }

    const QFileInfo src_game_info(src_game_path);
    if (!isPlainDirectoryInfo(src_game_info))
    {
        // Refuse to let a non-directory (file, symlink, or junction) in staging
        // replace an existing game directory that may hold user worlds.
        qCWarning(lcLauncher)
            << "Refusing to replace existing game directory" << dst_game_path
            << "with non-directory staged entry" << src_game_path;
        if (permanent_failure != nullptr)
        {
            *permanent_failure = true;
        }
        return false;
    }

    if (!dst_game_info.isDir())
    {
        return true;
    }

    const QFileInfoList src_entries =
        QDir(src_game_path).entryInfoList(k_all_entries);
    QFileInfoList src_saves_entries;
    for (const QFileInfo& entry : src_entries)
    {
        if (isInstanceSavesDirName(entry.fileName()))
        {
            src_saves_entries.append(entry);
        }
    }
    if (src_saves_entries.isEmpty())
    {
        return true;
    }

    const QFileInfoList dst_entries =
        QDir(dst_game_path).entryInfoList(k_all_entries);
    QFileInfoList dst_saves_entries;
    for (const QFileInfo& entry : dst_entries)
    {
        if (isInstanceSavesDirName(entry.fileName()))
        {
            dst_saves_entries.append(entry);
        }
    }
    if (dst_saves_entries.isEmpty())
    {
        return true;
    }

    // If destination saves is a symlink, junction, or non-directory, drop the
    // staged saves entry so mergeFolders cannot unlink or overwrite it.
    bool dst_saves_all_plain_dirs = true;
    QSet<QString> existing_world_names;
    for (const QFileInfo& dst_saves : dst_saves_entries)
    {
        if (!isPlainDirectoryInfo(dst_saves))
        {
            dst_saves_all_plain_dirs = false;
            break;
        }
        const QFileInfoList worlds =
            QDir(dst_saves.filePath()).entryInfoList(k_all_entries);
        for (const QFileInfo& world : worlds)
        {
            existing_world_names.insert(world.fileName().toCaseFolded());
        }
    }

    for (const QFileInfo& src_saves : src_saves_entries)
    {
        const QString src_saves_path = src_saves.filePath();
        if (!dst_saves_all_plain_dirs || !isPlainDirectoryInfo(src_saves))
        {
            qCDebug(lcLauncher)
                << "Preserving existing saves entry by dropping staged"
                << src_saves_path;
            if (!FS::deletePath(src_saves_path))
            {
                qCWarning(lcLauncher)
                    << "Failed to drop staged saves entry" << src_saves_path;
                return false;
            }
            continue;
        }

        const QFileInfoList staged_worlds =
            QDir(src_saves_path).entryInfoList(k_all_entries);
        for (const QFileInfo& staged_world : staged_worlds)
        {
            bool collides = existing_world_names.contains(
                staged_world.fileName().toCaseFolded());
            if (!collides)
            {
                // Probe the filesystem directly as well to catch Unicode
                // normalization equivalence (e.g. APFS NFC/NFD) and Windows
                // NTFS 8.3 short-name / trailing-dot aliases.
                for (const QFileInfo& dst_saves : dst_saves_entries)
                {
                    const QFileInfo dst_probe(FS::pathCombine(
                        dst_saves.filePath(), staged_world.fileName()));
                    if (dst_probe.exists() || dst_probe.isSymLink() ||
                        dst_probe.isJunction())
                    {
                        collides = true;
                        break;
                    }
                }
            }
            if (collides)
            {
                qCDebug(lcLauncher)
                    << "Preserving existing world" << staged_world.fileName()
                    << "during modpack update";
                if (!FS::deletePath(staged_world.filePath()))
                {
                    qCWarning(lcLauncher) << "Failed to drop staged world"
                                          << staged_world.filePath();
                    return false;
                }
            }
        }

        if (QDir(src_saves_path).entryList(k_all_entries).isEmpty())
        {
            QDir().rmdir(src_saves_path);
        }
    }

    return true;
}

bool preserveExistingWorlds(const QString& destination, const QString& staging,
                            bool* permanent_failure)
{
    constexpr QDir::Filters k_all_entries =
        QDir::AllEntries | QDir::Hidden | QDir::System | QDir::NoDotAndDotDot;

    const QFileInfo dst_info(destination);
    const QFileInfo src_info(staging);
    if (!dst_info.isDir() || !src_info.isDir())
    {
        return true;
    }

    const QFileInfoList src_entries =
        QDir(staging).entryInfoList(k_all_entries);
    const QFileInfoList dst_entries =
        QDir(destination).entryInfoList(k_all_entries);

    QFileInfoList src_game_entries;
    for (const QFileInfo& entry : src_entries)
    {
        if (isInstanceGameDirName(entry.fileName()))
        {
            src_game_entries.append(entry);
        }
    }
    if (src_game_entries.isEmpty())
    {
        return true;
    }

    QFileInfoList dst_game_entries;
    for (const QFileInfo& entry : dst_entries)
    {
        if (isInstanceGameDirName(entry.fileName()))
        {
            dst_game_entries.append(entry);
        }
    }
    if (dst_game_entries.isEmpty())
    {
        return true;
    }

    // Refuse any staged game-folder entry that does not match an existing
    // destination game-folder entry so FS::mergeFolders cannot create a new
    // .minecraft/ (hijacking gameRoot() away from minecraft/saves/) or a
    // second/case-variant game folder that splits worlds.
    for (const QFileInfo& src_entry : src_game_entries)
    {
        const QFileInfo merged_dst_info(
            FS::pathCombine(destination, src_entry.fileName()));
        if (!merged_dst_info.exists() && !merged_dst_info.isSymLink() &&
            !merged_dst_info.isJunction())
        {
            qCWarning(lcLauncher)
                << "Refusing to merge mismatched staged game directory"
                << src_entry.filePath() << "into" << destination;
            if (permanent_failure != nullptr)
            {
                *permanent_failure = true;
            }
            return false;
        }
    }

    for (const QFileInfo& src_entry : src_game_entries)
    {
        const QString src_name = src_entry.fileName();
        const QStringView src_norm = normalizeSegmentForMatch(src_name);
        for (const QFileInfo& dst_entry : dst_game_entries)
        {
            const QString dst_name = dst_entry.fileName();
            if (normalizeSegmentForMatch(dst_name).compare(
                    src_norm, Qt::CaseInsensitive) == 0)
            {
                if (!preserveExistingWorldsForGameDir(dst_entry.filePath(),
                                                      src_entry.filePath(),
                                                      permanent_failure))
                {
                    return false;
                }
            }
        }
    }

    return true;
}
}  // namespace

InstanceList::InstanceList(SettingsObjectPtr settings, const QString& dir,
                           QObject* parent, bool read_only)
    : QAbstractListModel(parent),
      m_read_only(read_only),
      m_global_settings(std::move(settings))
{
    if (!m_read_only)
    {
        FS::ensureFolderPathExists(dir);
    }

    connect(this, &InstanceList::instancesChanged, this,
            &InstanceList::providerUpdated);

    // NOTE: canonicalPath requires the path to exist. Do not move this above
    // the creation block!
    m_inst_dir = QDir(dir).canonicalPath();
    if (m_inst_dir.isEmpty())
    {
        m_inst_dir = QDir(dir).absolutePath();
    }
    m_watcher = new QFileSystemWatcher(this);
    if (!m_read_only)
    {
        connect(m_watcher, &QFileSystemWatcher::directoryChanged, this,
                &InstanceList::instanceDirContentsChanged);
        m_watcher->addPath(m_inst_dir);
    }
}

InstanceList::~InstanceList()
{
    for (auto& task : m_pending_tasks)
    {
        if (task.watcher)
        {
            disconnect(task.watcher, nullptr, this, nullptr);
            if (task.watcher->isRunning())
            {
                task.watcher->waitForFinished();
            }
        }
    }
    m_pending_tasks.clear();
}

Qt::DropActions InstanceList::supportedDragActions() const
{
    return Qt::MoveAction;
}

Qt::DropActions InstanceList::supportedDropActions() const
{
    return Qt::MoveAction;
}

bool InstanceList::canDropMimeData(const QMimeData* data,
                                   Qt::DropAction /*action*/, int /*row*/,
                                   int /*column*/,
                                   const QModelIndex& /*parent*/) const
{
    return data && data->hasFormat(u"application/x-instanceid"_s);
}

bool InstanceList::dropMimeData(const QMimeData* data,
                                Qt::DropAction /*action*/, int /*row*/,
                                int /*column*/, const QModelIndex& /*parent*/)
{
    return data && data->hasFormat(u"application/x-instanceid"_s);
}

QStringList InstanceList::mimeTypes() const
{
    auto types = QAbstractListModel::mimeTypes();
    types.push_back(u"application/x-instanceid"_s);
    return types;
}

QMimeData* InstanceList::mimeData(const QModelIndexList& indexes) const
{
    auto* mime_data = QAbstractListModel::mimeData(indexes);
    if (indexes.size() == 1)
    {
        const QString instance_id = data(indexes[0], InstanceIDRole).toString();
        mime_data->setData(u"application/x-instanceid"_s, instance_id.toUtf8());
    }
    return mime_data;
}

int InstanceList::rowCount(const QModelIndex& parent) const
{
    return parent.isValid() ? 0 : static_cast<int>(m_instances.count());
}

QModelIndex InstanceList::index(int row, int column,
                                const QModelIndex& parent) const
{
    if (parent.isValid() || column != 0 || row < 0 || row >= m_instances.size())
    {
        return QModelIndex();
    }
    return createIndex(row, column,
                       static_cast<void*>(m_instances.at(row).get()));
}

QVariant InstanceList::data(const QModelIndex& index, int role) const
{
    if (!index.isValid())
    {
        return QVariant();
    }
    auto* instance = static_cast<MinecraftInstance*>(index.internalPointer());
    switch (role)
    {
        case InstancePointerRole:
            return QVariant::fromValue(instance);
        case InstanceIDRole:
            return instance->id();
        case Qt::EditRole:
        case Qt::DisplayRole:
            return instance->name();
        case Qt::AccessibleTextRole:
            return tr("%1 Instance").arg(instance->name());
        case Qt::ToolTipRole:
            return instance->instanceRoot();
        case Qt::DecorationRole:
            return instance->iconKey();
        case GroupRole:
            return m_groups.groupFor(instance->id());
        default:
            break;
    }
    return QVariant();
}

bool InstanceList::setData(const QModelIndex& index, const QVariant& value,
                           int role)
{
    if (!index.isValid() || role != Qt::EditRole)
    {
        return false;
    }
    auto* instance = static_cast<MinecraftInstance*>(index.internalPointer());
    const QString new_name = value.toString();
    if (instance->name() == new_name)
    {
        return true;
    }
    instance->setName(new_name);
    return true;
}

Qt::ItemFlags InstanceList::flags(const QModelIndex& index) const
{
    Qt::ItemFlags item_flags;
    if (index.isValid())
    {
        item_flags |=
            (Qt::ItemIsEnabled | Qt::ItemIsSelectable | Qt::ItemIsEditable);
    }
    return item_flags;
}

GroupId InstanceList::getInstanceGroup(const InstanceId& id) const
{
    if (!m_id_to_row.contains(id))
    {
        return GroupId();
    }
    return m_groups.groupFor(id);
}

bool InstanceList::setInstanceGroup(const InstanceId& id, const GroupId& name)
{
    const auto row_it = m_id_to_row.constFind(id);
    if (row_it == m_id_to_row.cend())
    {
        qCDebug(lcLauncher) << "Attempt to set a null instance's group";
        return false;
    }

    if (m_groups.setGroup(id, name))
    {
        const int row = row_it.value();
        Q_EMIT dataChanged(index(row), index(row), {GroupRole});
        return saveGroupList();
    }
    return true;
}

QStringList InstanceList::getGroups() const
{
    return m_groups.groupNames();
}

void InstanceList::deleteGroup(const GroupId& name)
{
    qCDebug(lcLauncher) << "Delete group" << name;
    const QList<InstanceId> affected = m_groups.removeGroup(name);
    for (const auto& instance_id : affected)
    {
        qCDebug(lcLauncher) << "Remove" << instance_id << "from group" << name;
        if (const auto row_it = m_id_to_row.constFind(instance_id);
            row_it != m_id_to_row.cend())
        {
            const int row = row_it.value();
            Q_EMIT dataChanged(index(row), index(row), {GroupRole});
        }
    }
    if (!affected.isEmpty())
    {
        saveGroupList();
    }
}

bool InstanceList::isGroupCollapsed(const QString& group) const
{
    return m_groups.isCollapsed(group);
}

InstancePtr InstanceList::takeInstanceForRemoval(const InstanceId& id)
{
    if (m_pending_ids.contains(id))
    {
        return {};
    }
    const auto row_it = m_id_to_row.constFind(id);
    if (row_it == m_id_to_row.cend())
    {
        return {};
    }

    const int row = row_it.value();
    InstancePtr instance = m_instances.at(row);
    if (instance->isRunning())
    {
        qCWarning(lcLauncher) << "Refusing to delete running instance" << id;
        return {};
    }

    instance->invalidate();
    beginRemoveRows(QModelIndex(), row, row);
    m_instances.removeAt(row);
    rebuildRowIndex();
    updateTotalPlayTime();
    endRemoveRows();
    return instance;
}

void InstanceList::startPendingTask(PendingTask task,
                                    QFuture<PendingResult> future)
{
    auto* watcher = new QFutureWatcher<PendingResult>(this);
    task.watcher = watcher;
    m_pending_ids.insert(task.id);
    m_pending_tasks.append(std::move(task));
    connect(watcher, &QFutureWatcher<PendingResult>::finished, this,
            &InstanceList::onPendingTaskFinished);
    watcher->setFuture(std::move(future));
}

void InstanceList::onPendingTaskFinished()
{
    const QObject* finished_sender = sender();
    if (!finished_sender)
    {
        return;
    }

    PendingTask task;
    bool found = false;
    for (qsizetype i = 0; i < m_pending_tasks.size(); ++i)
    {
        if (m_pending_tasks.at(i).watcher == finished_sender)
        {
            task = std::move(m_pending_tasks[i]);
            m_pending_tasks.removeAt(i);
            found = true;
            break;
        }
    }
    if (!found || !task.watcher)
    {
        return;
    }

    const PendingResult result = task.watcher->result();
    task.watcher->deleteLater();
    task.watcher = nullptr;

    m_pending_ids.remove(task.id);

    switch (task.op)
    {
        case PendingOp::Trash:
            if (result.ok)
            {
                m_discovered_ids.remove(task.id);
                if (m_groups.removeInstance(task.id))
                {
                    saveGroupList();
                }
                qCDebug(lcLauncher) << "Instance" << task.id
                                    << "has been trashed by the launcher.";
                if (!result.trashed_location.isEmpty())
                {
                    m_trash_history.push({task.id, task.instance_root,
                                          result.trashed_location,
                                          task.group_name});
                }
                Q_EMIT trashInstanceFinished(task.id, true,
                                             result.trashed_location);
            }
            else
            {
                qCDebug(lcLauncher)
                    << "Trash of instance" << task.id
                    << "has not been completely successfully...";
                if (!task.group_name.isEmpty())
                {
                    m_groups.setGroup(task.id, task.group_name);
                }
                Q_EMIT instancesChanged();
                Q_EMIT trashInstanceFailed(task.id, task.name);
                Q_EMIT trashInstanceFinished(task.id, false, {});
            }
            return;

        case PendingOp::Delete:
            if (result.ok)
            {
                m_discovered_ids.remove(task.id);
                if (m_groups.removeInstance(task.id))
                {
                    saveGroupList();
                }
                qCDebug(lcLauncher) << "Instance" << task.id
                                    << "has been deleted by the launcher.";
                Q_EMIT deleteInstanceFinished(task.id, true);
            }
            else
            {
                qCWarning(lcLauncher)
                    << "Deletion of instance" << task.id
                    << "has not been completely successful ...";
                if (!task.group_name.isEmpty() &&
                    instancePathEntryExists(task.instance_root))
                {
                    m_groups.setGroup(task.id, task.group_name);
                }
                Q_EMIT instancesChanged();
                Q_EMIT deleteInstanceFailed(task.id, task.name);
                Q_EMIT deleteInstanceFinished(task.id, false);
            }
            return;

        case PendingOp::Restore:
            if (result.ok)
            {
                m_discovered_ids.insert(task.id);
                if (!task.group_name.isEmpty())
                {
                    m_groups.setGroup(task.id, task.group_name);
                }
                saveGroupList();
            }
            else
            {
                qCWarning(lcLauncher)
                    << "Failed to recover instance" << task.id << "from trash.";
            }
            Q_EMIT instancesChanged();
            return;
    }
}

InstanceList::PendingResult InstanceList::runTrashWorker(QString inst_dir,
                                                         QString instance_root)
{
    if (!isDirectInstanceChild(inst_dir, instance_root))
    {
        qCWarning(lcLauncher)
            << "Refusing to trash path outside instances directory:"
            << instance_root;
        return {false, {}};
    }
    QString trashed_location;
    const bool ok = FS::trash(instance_root, &trashed_location) &&
                    !instancePathEntryExists(instance_root);
    return {ok, std::move(trashed_location)};
}

InstanceList::PendingResult InstanceList::runDeleteWorker(QString inst_dir,
                                                          QString instance_root)
{
    if (!isDirectInstanceChild(inst_dir, instance_root))
    {
        qCWarning(lcLauncher)
            << "Refusing to delete path outside instances directory:"
            << instance_root;
        return {false, {}};
    }
    QString path_to_delete = instance_root;
    const QString temp_root = FS::pathCombine(inst_dir, u".LAUNCHER_TEMP"_s);
    if (FS::ensureFolderPathExists(temp_root))
    {
        const QString moved = FS::pathCombine(
            temp_root,
            u"delete-"_s + QUuid::createUuid().toString(QUuid::WithoutBraces));
        if (QDir().rename(instance_root, moved))
        {
            path_to_delete = moved;
        }
    }
    const bool ok = FS::deletePath(path_to_delete) &&
                    !instancePathEntryExists(instance_root) &&
                    !instancePathEntryExists(path_to_delete);
    return {ok, {}};
}

InstanceList::PendingResult InstanceList::runRestoreWorker(QString trash_path,
                                                           QString poly_path)
{
    return {FS::move(trash_path, poly_path), {}};
}

bool InstanceList::trashInstance(const InstanceId& id)
{
    if (!isValidInstanceDirName(id))
    {
        qCWarning(lcLauncher) << "Refusing to trash unsafe instance ID" << id;
        return false;
    }
    const GroupId cached_group_id = m_groups.groupFor(id);
    const auto instance = takeInstanceForRemoval(id);
    if (!instance)
    {
        qCDebug(lcLauncher)
            << "Cannot trash instance" << id
            << ". No such instance is present (deleted externally?).";
        return false;
    }

    qCDebug(lcLauncher) << "Will trash instance" << id;
    const QString instance_root = instance->instanceRoot();
    PendingTask task{PendingOp::Trash, id,     instance->name(), instance_root,
                     cached_group_id,  nullptr};
    auto future = QtConcurrent::run(QThreadPool::globalInstance(),
                                    &InstanceList::runTrashWorker, m_inst_dir,
                                    instance_root);
    startPendingTask(std::move(task), std::move(future));
    return true;
}

bool InstanceList::trashedSomething() const
{
    return !m_trash_history.empty();
}

void InstanceList::undoTrashInstance()
{
    if (m_trash_history.empty())
    {
        qCWarning(lcLauncher) << "Nothing to recover from trash.";
        return;
    }

    TrashHistoryItem top = m_trash_history.pop();
    if (top.m_trash_path.isEmpty())
    {
        qCWarning(lcLauncher) << "Cannot recover instance" << top.m_id
                              << "from trash: trash path is unavailable.";
        return;
    }

    while (QDir(top.m_poly_path).exists() || m_pending_ids.contains(top.m_id))
    {
        top.m_id += u"1"_s;
        top.m_poly_path += u"1"_s;
    }

    qCDebug(lcLauncher) << "Moving" << top.m_trash_path << "back to"
                        << top.m_poly_path;
    PendingTask task{PendingOp::Restore, top.m_id,         top.m_id,
                     top.m_poly_path,    top.m_group_name, nullptr};
    auto future = QtConcurrent::run(QThreadPool::globalInstance(),
                                    &InstanceList::runRestoreWorker,
                                    top.m_trash_path, top.m_poly_path);
    startPendingTask(std::move(task), std::move(future));
}

bool InstanceList::deleteInstance(const InstanceId& id)
{
    if (!isValidInstanceDirName(id))
    {
        qCWarning(lcLauncher) << "Refusing to delete unsafe instance ID" << id;
        return false;
    }
    const GroupId cached_group_id = m_groups.groupFor(id);
    const auto instance = takeInstanceForRemoval(id);
    if (!instance)
    {
        qCDebug(lcLauncher)
            << "Cannot delete instance" << id
            << ". No such instance is present (deleted externally?).";
        return false;
    }

    qCDebug(lcLauncher) << "Will delete instance" << id;
    const QString instance_root = instance->instanceRoot();
    PendingTask task{PendingOp::Delete, id,     instance->name(), instance_root,
                     cached_group_id,   nullptr};
    auto future = QtConcurrent::run(QThreadPool::globalInstance(),
                                    &InstanceList::runDeleteWorker, m_inst_dir,
                                    instance_root);
    startPendingTask(std::move(task), std::move(future));
    return true;
}

void InstanceList::rebuildRowIndex()
{
    m_id_to_row.clear();
    m_id_to_row.reserve(m_instances.size());
    for (int row = 0; row < m_instances.size(); ++row)
    {
        m_id_to_row.insert(m_instances.at(row)->id(), row);
    }
}

void InstanceList::removeInstanceRange(int& front, int& back, int current)
{
    beginRemoveRows(QModelIndex(), front, back);
    m_instances.erase(m_instances.begin() + front,
                      m_instances.begin() + back + 1);
    rebuildRowIndex();
    endRemoveRows();
    front = -1;
    back = current;
}

QList<InstanceId> InstanceList::discoverInstances()
{
    qCDebug(lcLauncher) << "Discovering instances in" << m_inst_dir;
    QList<InstanceId> out;
    if (!QDir(m_inst_dir).exists())
    {
        m_discovered_ids.clear();
        m_instances_probed = true;
        return out;
    }
    QDirIterator iter(m_inst_dir,
                      QDir::Dirs | QDir::NoDot | QDir::NoDotDot |
                          QDir::Readable | QDir::Hidden,
                      QDirIterator::FollowSymlinks);
    while (iter.hasNext())
    {
        const QString sub_dir = iter.next();
        const QFileInfo dir_info(sub_dir);
        if (!QFileInfo(FS::pathCombine(sub_dir, u"instance.cfg"_s)).exists())
        {
            continue;
        }
        // if it is a symlink or junction, ignore it if it goes into the
        // instances folder
        if (dir_info.isSymLink() || dir_info.isJunction())
        {
            const QString link_target = dir_info.isJunction()
                                            ? dir_info.junctionTarget()
                                            : dir_info.symLinkTarget();
            if (FS::isPathInside(m_inst_dir, link_target, true))
            {
                qCDebug(lcLauncher) << "Ignoring symlink" << sub_dir
                                    << "that leads into the instances folder";
                continue;
            }
        }
        const InstanceId id = dir_info.fileName();
        if (m_pending_ids.contains(id))
        {
            continue;
        }
        out.append(id);
        qCDebug(lcLauncher) << "Found instance ID" << id;
    }
    m_discovered_ids = QSet<InstanceId>(out.begin(), out.end());
    m_instances_probed = true;
    return out;
}

InstanceList::InstListError InstanceList::loadList()
{
    QHash<InstanceId, int> remaining = m_id_to_row;
    QList<InstancePtr> new_instances;
    const auto discovered_ids = discoverInstances();

    for (const auto& id : discovered_ids)
    {
        if (remaining.remove(id))
        {
            qCDebug(lcLauncher) << "Should keep and soft-reload" << id;
        }
        else if (InstancePtr instance = loadInstance(id))
        {
            new_instances.append(std::move(instance));
        }
    }

    if (!remaining.isEmpty())
    {
        QList<RemovedRow> removed_rows;
        removed_rows.reserve(remaining.size());
        for (auto it = remaining.cbegin(); it != remaining.cend(); ++it)
        {
            removed_rows.append({m_instances.at(it.value()), it.value()});
        }
        std::sort(removed_rows.begin(), removed_rows.end(),
                  removedRowDescending);

        int front_bookmark = -1;
        int back_bookmark = -1;
        int current_item = -1;
        for (const auto& removed_item : removed_rows)
        {
            removed_item.m_instance->invalidate();
            current_item = removed_item.m_row;
            if (back_bookmark == -1)
            {
                back_bookmark = current_item;
            }
            else if (current_item != front_bookmark - 1)
            {
                removeInstanceRange(front_bookmark, back_bookmark,
                                    current_item);
            }
            front_bookmark = current_item;
        }
        if (back_bookmark != -1)
        {
            removeInstanceRange(front_bookmark, back_bookmark, current_item);
        }
    }

    if (!new_instances.isEmpty())
    {
        add(new_instances);
    }

    updateTotalPlayTime();
    return NoError;
}

void InstanceList::updateTotalPlayTime()
{
    m_total_play_time = 0;
    for (const auto& instance : std::as_const(m_instances))
    {
        m_total_play_time += instance->totalTimePlayed();
    }
}

void InstanceList::saveNow()
{
    if (m_read_only)
    {
        return;
    }
    for (const auto& item : std::as_const(m_instances))
    {
        item->saveNow();
    }
}

void InstanceList::add(const QList<InstancePtr>& list)
{
    const int start_row = static_cast<int>(m_instances.count());
    beginInsertRows(QModelIndex(), start_row,
                    start_row + static_cast<int>(list.size()) - 1);
    m_instances.append(list);
    int row = start_row;
    for (const auto& instance : list)
    {
        m_id_to_row.insert(instance->id(), row++);
        connect(instance.get(), &MinecraftInstance::propertiesChanged, this,
                &InstanceList::propertiesChanged);
    }
    endInsertRows();
}

void InstanceList::providerUpdated()
{
    loadList();
}

InstancePtr InstanceList::getInstanceById(const QString& id) const
{
    if (id.isEmpty())
    {
        return {};
    }
    const auto it = m_id_to_row.constFind(id);
    if (it == m_id_to_row.cend())
    {
        return {};
    }
    return m_instances.at(it.value());
}

InstancePtr InstanceList::getInstanceByManagedName(const QString& name) const
{
    if (name.isEmpty())
    {
        return {};
    }
    for (const auto& instance : m_instances)
    {
        if (instance->getManagedPackName() == name)
        {
            return instance;
        }
    }
    return {};
}

InstancePtr InstanceList::findManagedPackInstance(QStringView type,
                                                  QStringView id,
                                                  const QStringList& names,
                                                  QStringView source,
                                                  bool matchsource) const
{
    if (!id.isEmpty())
    {
        for (const auto& instance : m_instances)
        {
            if (matchesManagedPackScope(instance, type, id, source, matchsource,
                                        false) &&
                instance->getManagedPackID() == id)
            {
                return instance;
            }
        }
    }

    for (const QString& candidate : names)
    {
        if (candidate.isEmpty())
        {
            continue;
        }
        for (const auto& instance : m_instances)
        {
            if (matchesManagedPackScope(instance, type, id, source, matchsource,
                                        true) &&
                instance->getManagedPackName() == candidate)
            {
                return instance;
            }
        }
    }

    for (const QString& candidate : names)
    {
        if (candidate.isEmpty())
        {
            continue;
        }
        if (auto instance = getInstanceById(candidate); matchesManagedPackScope(
                instance, type, id, source, matchsource, true))
        {
            return instance;
        }
        const QString sanitized =
            FS::removeInvalidFilenameChars(candidate, u'-');
        if (sanitized != candidate)
        {
            if (auto instance = getInstanceById(sanitized);
                matchesManagedPackScope(instance, type, id, source, matchsource,
                                        true))
            {
                return instance;
            }
        }
    }

    return {};
}

QModelIndex InstanceList::getInstanceIndexById(const QString& id) const
{
    if (id.isEmpty())
    {
        return {};
    }
    const auto it = m_id_to_row.constFind(id);
    return it != m_id_to_row.cend() ? index(it.value()) : QModelIndex();
}

int InstanceList::getInstIndex(const MinecraftInstance* inst) const
{
    if (!inst)
    {
        return -1;
    }
    const auto it = m_id_to_row.constFind(inst->id());
    if (it != m_id_to_row.cend() && m_instances.at(it.value()).get() == inst)
    {
        return it.value();
    }
    return -1;
}

void InstanceList::propertiesChanged(MinecraftInstance* inst)
{
    const int row = getInstIndex(inst);
    if (row != -1)
    {
        Q_EMIT dataChanged(index(row), index(row));
        updateTotalPlayTime();
    }
}

InstancePtr InstanceList::loadInstance(const InstanceId& id)
{
    if (!m_groups.isLoaded())
    {
        m_groups.load(m_inst_dir);
    }

    const QString instance_root = FS::pathCombine(m_inst_dir, id);
    auto instance_settings = std::make_shared<SettingsObject>(
        FS::pathCombine(instance_root, u"instance.cfg"_s));
    if (m_read_only)
    {
        instance_settings->setReadOnly(true);
    }
    instance_settings->registerSetting(u"InstanceType"_s, u""_s);

    const QString instance_type =
        instance_settings->get(u"InstanceType"_s).toString();

    InstancePtr instance;
    // NOTE: Some PolyMC versions didn't save the InstanceType properly. We will
    // just bank on the probability that this is probably a OneSix instance
    if (instance_type == "OneSix"_L1 || instance_type.isEmpty())
    {
        instance = std::make_shared<MinecraftInstance>(
            m_global_settings, instance_settings, instance_root);
    }
    else
    {
        instance = MinecraftInstance::createInvalid(
            m_global_settings, instance_settings, instance_root);
    }

    qCDebug(lcLauncher) << "Loaded instance " << instance->name() << " from "
                        << instance->instanceRoot();
    return instance;
}

bool InstanceList::saveGroupList()
{
    if (m_read_only)
    {
        return true;
    }
    if (!m_instances_probed)
    {
        qCDebug(lcLauncher)
            << "Group saving prevented because we don't know the full list of "
               "instances yet.";
        return true;
    }
    WatchLock lock(*m_watcher, m_inst_dir);
    return m_groups.save(m_inst_dir, m_discovered_ids);
}

void InstanceList::instanceDirContentsChanged(const QString& /*path*/)
{
    Q_EMIT instancesChanged();
}

void InstanceList::onSettingChanged(const QString& id, const QVariant& value)
{
    if (id != "InstanceDir"_L1)
    {
        return;
    }
    const QString target_dir = value.toString();
    FS::ensureFolderPathExists(target_dir);

    QString new_instance_dir = QDir(target_dir).canonicalPath();
    if (new_instance_dir.isEmpty())
    {
        new_instance_dir = QDir(target_dir).absolutePath();
    }
    if (new_instance_dir != m_inst_dir)
    {
        if (m_groups.isLoaded())
        {
            saveGroupList();
        }
        if (!m_inst_dir.isEmpty())
        {
            m_watcher->removePath(m_inst_dir);
        }
        m_inst_dir = new_instance_dir;
        if (!m_inst_dir.isEmpty())
        {
            m_watcher->addPath(m_inst_dir);
        }
        m_groups.clear();
        Q_EMIT instancesChanged();
    }
}

void InstanceList::onGroupStateChanged(const QString& group, bool collapsed)
{
    qCDebug(lcLauncher) << "Group" << group
                        << (collapsed ? "collapsed" : "expanded");
    m_groups.setCollapsed(group, collapsed);
    saveGroupList();
}

Task* InstanceList::wrapInstanceTask(InstanceTask* task)
{
    const QString staging_path = getStagedInstancePath();
    task->setStagingPath(staging_path);
    task->setParentSettings(m_global_settings);
    return new InstanceStaging(this, task, staging_path, *task, task->group());
}

QString InstanceList::getStagedInstancePath()
{
    return InstanceStaging::createStagingPath(m_inst_dir);
}

bool InstanceList::commitStagedInstance(const QString& path,
                                        const InstanceName& name,
                                        const QString& group, bool overwrite,
                                        const QString& target, bool* permanent,
                                        bool* preserved, QString* committed_id,
                                        bool* group_saved, InstanceTask* task,
                                        bool* pre_commit_done,
                                        QString* error_out)
{
    if (permanent != nullptr)
    {
        *permanent = false;
    }
    if (error_out != nullptr)
    {
        error_out->clear();
    }
    QString instance_id;
    if (!target.isEmpty())
    {
        instance_id = target;
        overwrite = true;
    }
    else if (overwrite)
    {
        // This is to avoid problems when the instance folder gets manually
        // renamed
        auto instance = getInstanceByManagedName(name.originalName());
        if (!instance)
        {
            instance = getInstanceByManagedName(name.modifiedName());
        }
        if (instance)
        {
            instance_id = QFileInfo(instance->instanceRoot()).fileName();
        }
        else
        {
            instance_id =
                FS::removeInvalidFilenameChars(name.modifiedName(), u'-');
        }
    }
    else
    {
        instance_id = FS::dirNameFromString(name.modifiedName(), m_inst_dir);
    }

    bool group_changed = false;
    {
        WatchLock lock(*m_watcher, m_inst_dir);
        const QString destination = FS::pathCombine(m_inst_dir, instance_id);

        if (overwrite)
        {
            const QFileInfo dst_info(destination);
            const bool staged_has_cfg =
                QFileInfo::exists(FS::pathCombine(path, u"instance.cfg"_s));
            const bool dst_has_cfg =
                dst_info.isDir() &&
                QFileInfo::exists(
                    FS::pathCombine(destination, u"instance.cfg"_s));
            if ((!target.isEmpty() || !staged_has_cfg) && !dst_has_cfg)
            {
                if (permanent != nullptr)
                {
                    *permanent = true;
                }
                if (error_out != nullptr)
                {
                    *error_out = tr("Target instance '%1' no longer exists.")
                                     .arg(instance_id);
                }
                qCWarning(lcLauncher)
                    << "Refusing to overwrite missing target instance:"
                    << destination;
                return false;
            }
            if (preserved == nullptr || !*preserved)
            {
                bool is_permanent = false;
                if (!preserveExistingWorlds(destination, path, &is_permanent))
                {
                    if (permanent != nullptr)
                    {
                        *permanent = is_permanent;
                    }
                    qCWarning(lcLauncher)
                        << "Failed to preserve existing worlds while overriding"
                        << path << "to" << destination;
                    return false;
                }
                if (preserved != nullptr)
                {
                    *preserved = true;
                }
            }
            if (task != nullptr &&
                (pre_commit_done == nullptr || !*pre_commit_done))
            {
                if (const auto res = task->applyPreCommitChanges(); !res)
                {
                    if (error_out != nullptr)
                    {
                        *error_out = res.error();
                    }
                    qCWarning(lcLauncher)
                        << "Failed to apply pre-commit changes while "
                           "overriding"
                        << path << "to" << destination << ":" << res.error();
                    return false;
                }
                if (pre_commit_done != nullptr)
                {
                    *pre_commit_done = true;
                }
            }
            if (!FS::mergeFolders(destination, path))
            {
                qCWarning(lcLauncher)
                    << "Failed to override" << path << "to" << destination;
                return false;
            }
            destroyStagingPath(path);
            if (auto existing = getInstanceById(instance_id))
            {
                existing->reloadSettings();
                if (auto* profile = existing->getPackProfile())
                {
                    if (const auto res = profile->reload(Net::Mode::Offline);
                        !res)
                    {
                        qCWarning(lcLauncher) << res.error();
                    }
                }
                if (task != nullptr)
                {
                    task->applyPostCommitChanges(existing.get());
                }
            }
            else if (task != nullptr)
            {
                if (auto loaded = loadInstance(instance_id))
                {
                    task->applyPostCommitChanges(loaded.get());
                }
            }
        }
        else
        {
            QDir dir;
            if (!dir.rename(path, destination))
            {
                qCWarning(lcLauncher)
                    << "Failed to move" << path << "to" << destination;
                return false;
            }

            if (!m_groups.isLoaded())
            {
                m_groups.load(m_inst_dir);
            }
            group_changed = m_groups.setGroup(instance_id, group);
        }

        m_discovered_ids.insert(instance_id);

        Q_EMIT instancesChanged();
        Q_EMIT instanceSelectRequest(instance_id);
    }

    const bool saved_groups = saveGroupList();
    if (committed_id)
    {
        *committed_id = instance_id;
    }
    if (group_saved)
    {
        *group_saved =
            overwrite || (!group_changed && group.isEmpty()) || saved_groups;
    }
    return true;
}

bool InstanceList::destroyStagingPath(const QString& path)
{
    return InstanceStaging::destroyStagingPath(path);
}

bool InstanceList::cleanupStaleStaging()
{
    if (m_read_only || !m_pending_tasks.isEmpty())
    {
        return false;
    }
    return InstanceStaging::cleanupStagingRoot(m_inst_dir);
}

int64_t InstanceList::getTotalPlayTime()
{
    updateTotalPlayTime();
    return m_total_play_time;
}

#include "moc_InstanceList.cpp"
