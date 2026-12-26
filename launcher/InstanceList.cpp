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

#include <QByteArray>
#include "Logging.h"
#include <QDebug>
#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QFileSystemWatcher>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonParseError>
#include <QJsonValue>
#include <QMimeData>
#include <QSet>
#include <QStack>
#include <QTimer>
#include <QUuid>

#include <algorithm>
#include <memory>
#include <utility>

#include "BaseInstance.h"
#include "ExponentialSeries.h"
#include "FileSystem.h"
#include "InstanceList.h"
#include "InstanceTask.h"
#include "NullInstance.h"
#include "QObjectPtr.h"
#include "WatchLock.h"
#include "minecraft/MinecraftInstance.h"
#include "settings/INISettingsObject.h"

using namespace Qt::StringLiterals;

#ifdef Q_OS_WIN32
#include <windows.h>
#endif

namespace
{
constexpr int g_group_file_format_version = 1;
}  // namespace

InstanceList::InstanceList(SettingsObjectPtr settings, const QString& dir,
                           QObject* parent)
    : QAbstractListModel(parent), m_globalSettings(settings)
{
    resumeWatch();
    // Create and normalize path
    FS::ensureFolderPathExists(dir);

    connect(this, &InstanceList::instancesChanged, this,
            &InstanceList::providerUpdated);

    // NOTE: canonicalPath requires the path to exist. Do not move this above
    // the creation block!
    m_instDir = QDir(dir).canonicalPath();
    m_watcher = new QFileSystemWatcher(this);
    connect(m_watcher, &QFileSystemWatcher::directoryChanged, this,
            &InstanceList::instanceDirContentsChanged);
    m_watcher->addPath(m_instDir);
}

InstanceList::~InstanceList()
{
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
    auto mime_data = QAbstractListModel::mimeData(indexes);
    if (indexes.size() == 1)
    {
        const QString instance_id =
            data(indexes[0], InstanceIDRole).toString();
        mime_data->setData(u"application/x-instanceid"_s, instance_id.toUtf8());
    }
    return mime_data;
}

int InstanceList::rowCount(const QModelIndex& parent) const
{
    return parent.isValid() ? 0 : m_instances.count();
}

QModelIndex InstanceList::index(int row, int column,
                                const QModelIndex& parent) const
{
    if (parent.isValid() || column != 0 || row < 0 || row >= m_instances.size())
    {
        return QModelIndex();
    }
    return createIndex(row, column, (void*)m_instances.at(row).get());
}

QVariant InstanceList::data(const QModelIndex& index, int role) const
{
    if (!index.isValid())
    {
        return QVariant();
    }
    auto* instance = static_cast<BaseInstance*>(index.internalPointer());
    switch (role)
    {
        case InstancePointerRole:
        {
            return QVariant::fromValue(static_cast<void*>(instance));
        }
        case InstanceIDRole:
        {
            return instance->id();
        }
        case Qt::EditRole:
        case Qt::DisplayRole:
        {
            return instance->name();
        }
        case Qt::AccessibleTextRole:
        {
            return tr("%1 Instance").arg(instance->name());
        }
        case Qt::ToolTipRole:
        {
            return instance->instanceRoot();
        }
        case Qt::DecorationRole:
        {
            return instance->iconKey();
        }
        // HACK: see InstanceView.h in gui!
        case GroupRole:
        {
            return m_instanceGroupIndex.value(instance->id());
        }
        default:
            break;
    }
    return QVariant();
}

bool InstanceList::setData(const QModelIndex& index, const QVariant& value,
                           int role)
{
    if (!index.isValid())
    {
        return false;
    }
    if (role != Qt::EditRole)
    {
        return false;
    }
    auto* instance = static_cast<BaseInstance*>(index.internalPointer());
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
    const auto instance = getInstanceById(id);
    if (!instance)
    {
        return GroupId();
    }
    const auto it = m_instanceGroupIndex.find(instance->id());
    if (it != m_instanceGroupIndex.end())
    {
        return *it;
    }
    return GroupId();
}

void InstanceList::setInstanceGroup(const InstanceId& id, const GroupId& name)
{
    const auto instance = getInstanceById(id);
    if (!instance)
    {
        qCDebug(lcLauncher) << "Attempt to set a null instance's group";
        return;
    }

    bool changed = false;
    auto it = m_instanceGroupIndex.find(instance->id());
    if (it != m_instanceGroupIndex.end())
    {
        if (*it != name)
        {
            *it = name;
            changed = true;
        }
    }
    else
    {
        changed = true;
        m_instanceGroupIndex[id] = name;
    }

    if (changed)
    {
        m_groupNameCache.insert(name);
        const int row = getInstIndex(instance.get());
        Q_EMIT dataChanged(index(row), index(row), {GroupRole});
        saveGroupList();
    }
}

QStringList InstanceList::getGroups() const
{
    return m_groupNameCache.values();
}

void InstanceList::deleteGroup(const GroupId& name)
{
    bool removed = false;
    qCDebug(lcLauncher) << "Delete group" << name;
    for (int idx = 0; idx < m_instances.size(); ++idx)
    {
        const auto& instance_id = m_instances[idx]->id();
        auto it = m_instanceGroupIndex.find(instance_id);
        if (it != m_instanceGroupIndex.end() && *it == name)
        {
            m_instanceGroupIndex.erase(it);
            qCDebug(lcLauncher) << "Remove" << instance_id << "from group"
                                << name;
            removed = true;
            Q_EMIT dataChanged(index(idx), index(idx), {GroupRole});
        }
    }
    m_groupNameCache.remove(name);
    if (removed)
    {
        saveGroupList();
    }
}

bool InstanceList::isGroupCollapsed(const QString& group) const
{
    return m_collapsedGroups.contains(group);
}

bool InstanceList::trashInstance(const InstanceId& id)
{
    const auto instance = getInstanceById(id);
    if (!instance)
    {
        qCDebug(lcLauncher) << "Cannot trash instance" << id
                 << ". No such instance is present (deleted externally?).";
        return false;
    }

    const auto cached_group_id = m_instanceGroupIndex.value(id);

    qCDebug(lcLauncher) << "Will trash instance" << id;
    QString trashed_location;

    if (!FS::trash(instance->instanceRoot(), &trashed_location))
    {
        qCDebug(lcLauncher) << "Trash of instance" << id
                 << "has not been completely successfully...";
        return false;
    }

    if (m_instanceGroupIndex.remove(id))
    {
        saveGroupList();
    }

    qCDebug(lcLauncher) << "Instance" << id << "has been trashed by the launcher.";
    if (!trashed_location.isEmpty())
    {
        m_trashHistory.push(
            {id, instance->instanceRoot(), trashed_location, cached_group_id});
    }

    return true;
}

bool InstanceList::trashedSomething() const
{
    return !m_trashHistory.empty();
}

void InstanceList::undoTrashInstance()
{
    if (m_trashHistory.empty())
    {
        qCWarning(lcLauncher) << "Nothing to recover from trash.";
        return;
    }

    auto top = m_trashHistory.pop();
    if (top.trashPath.isEmpty())
    {
        qCWarning(lcLauncher) << "Cannot recover instance" << top.id
                   << "from trash: trash path is unavailable.";
        return;
    }

    while (QDir(top.polyPath).exists())
    {
        top.id += u"1"_s;
        top.polyPath += u"1"_s;
    }

    qCDebug(lcLauncher) << "Moving" << top.trashPath << "back to" << top.polyPath;
    if (!QFile(top.trashPath).rename(top.polyPath))
    {
        FS::copy copier(top.trashPath, top.polyPath);
        copier.followSymlinks(false);
        if (!copier.run())
        {
            FS::deletePath(top.polyPath);
            qCWarning(lcLauncher) << "Failed to move" << top.trashPath << "back to"
                       << top.polyPath;
            return;
        }
        FS::deletePath(top.trashPath);
    }

    instanceSet.insert(top.id);
    if (!top.groupName.isEmpty())
    {
        m_instanceGroupIndex[top.id] = top.groupName;
        m_groupNameCache.insert(top.groupName);
    }

    saveGroupList();
    Q_EMIT instancesChanged();
}

void InstanceList::deleteInstance(const InstanceId& id)
{
    const auto instance = getInstanceById(id);
    if (!instance)
    {
        qCDebug(lcLauncher) << "Cannot delete instance" << id
                 << ". No such instance is present (deleted externally?).";
        return;
    }

    qCDebug(lcLauncher) << "Will delete instance" << id;
    if (!FS::deletePath(instance->instanceRoot()))
    {
        qCWarning(lcLauncher) << "Deletion of instance" << id
                   << "has not been completely successful ...";
        return;
    }

    if (m_instanceGroupIndex.remove(id))
    {
        saveGroupList();
    }

    qCDebug(lcLauncher) << "Instance" << id << "has been deleted by the launcher.";
}

namespace
{
bool orderSortPredicate(const InstanceLocator& left,
                        const InstanceLocator& right)
{
    return left.second > right.second;
}

QMap<InstanceId, InstanceLocator> getIdMapping(const QList<InstancePtr>& list)
{
    QMap<InstanceId, InstanceLocator> out;
    int index = 0;
    for (const auto& item : list)
    {
        const auto id = item->id();
        if (out.contains(id))
        {
            qCWarning(lcLauncher) << "Duplicate ID" << id << "in instance list";
        }
        out[id] = std::make_pair(item, index);
        index++;
    }
    return out;
}
}  // namespace

void InstanceList::removeInstanceRange(int& front, int& back, int current)
{
    beginRemoveRows(QModelIndex(), front, back);
    m_instances.erase(m_instances.begin() + front,
                      m_instances.begin() + back + 1);
    endRemoveRows();
    front = -1;
    back = current;
}

QList<InstanceId> InstanceList::discoverInstances()
{
    qCDebug(lcLauncher) << "Discovering instances in" << m_instDir;
    QList<InstanceId> out;
    QDirIterator iter(m_instDir,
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
            if (FS::isPathInside(m_instDir, link_target, true))
            {
                qCDebug(lcLauncher) << "Ignoring symlink" << sub_dir
                         << "that leads into the instances folder";
                continue;
            }
        }
        const auto id = dir_info.fileName();
        out.append(id);
        qCDebug(lcLauncher) << "Found instance ID" << id;
    }
    instanceSet = QSet<QString>(out.begin(), out.end());
    m_instancesProbed = true;
    return out;
}

InstanceList::InstListError InstanceList::loadList()
{
    auto existing_ids = getIdMapping(m_instances);

    QList<InstancePtr> new_instances;
    const auto discovered_ids = discoverInstances();

    for (const auto& id : discovered_ids)
    {
        if (existing_ids.contains(id))
        {
            existing_ids.remove(id);
            qCDebug(lcLauncher) << "Should keep and soft-reload" << id;
        }
        else
        {
            if (InstancePtr instance = loadInstance(id))
            {
                new_instances.append(instance);
            }
        }
    }

    // TODO: looks like a general algorithm with a few specifics inserted. Do
    // something about it.
    if (!existing_ids.isEmpty())
    {
        // get the list of removed instances and sort it by their original
        // index, from last to first
        auto removed_instances = existing_ids.values();
        std::sort(removed_instances.begin(), removed_instances.end(),
                  orderSortPredicate);
        // remove the contiguous ranges of rows
        int front_bookmark = -1;
        int back_bookmark = -1;
        int current_item = -1;
        for (const auto& removed_item : removed_instances)
        {
            auto instance = removed_item.first;
            instance->invalidate();
            current_item = removed_item.second;
            if (back_bookmark == -1)
            {
                // no bookmark yet
                back_bookmark = current_item;
            }
            else if (current_item == front_bookmark - 1)
            {
                // part of contiguous sequence, continue
            }
            else
            {
                // seam between previous and current item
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
    m_dirty = false;
    updateTotalPlayTime();
    return NoError;
}

void InstanceList::updateTotalPlayTime()
{
    totalPlayTime = 0;
    for (const auto& instance : std::as_const(m_instances))
    {
        totalPlayTime += instance->totalTimePlayed();
    }
}

void InstanceList::saveNow()
{
    for (const auto& item : std::as_const(m_instances))
    {
        item->saveNow();
    }
}

void InstanceList::add(const QList<InstancePtr>& list)
{
    beginInsertRows(QModelIndex(), m_instances.count(),
                    m_instances.count() + list.size() - 1);
    m_instances.append(list);
    for (const auto& instance : list)
    {
        connect(instance.get(), &BaseInstance::propertiesChanged, this,
                &InstanceList::propertiesChanged);
    }
    endInsertRows();
}

void InstanceList::resumeWatch()
{
    if (m_watchLevel > 0)
    {
        qCWarning(lcLauncher) << "Bad suspend level resume in instance list";
        return;
    }
    m_watchLevel++;
    if (m_watchLevel > 0 && m_dirty)
    {
        loadList();
    }
}

void InstanceList::suspendWatch()
{
    m_watchLevel--;
}

void InstanceList::providerUpdated()
{
    m_dirty = true;
    if (m_watchLevel == 1)
    {
        loadList();
    }
}

InstancePtr InstanceList::getInstanceById(const QString& id) const
{
    if (id.isEmpty())
    {
        return InstancePtr();
    }
    for (const auto& instance : m_instances)
    {
        if (instance->id() == id)
        {
            return instance;
        }
    }
    return InstancePtr();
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

QModelIndex InstanceList::getInstanceIndexById(const QString& id) const
{
    return index(getInstIndex(getInstanceById(id).get()));
}

int InstanceList::getInstIndex(const BaseInstance* inst) const
{
    const int count = m_instances.count();
    for (int i = 0; i < count; i++)
    {
        if (inst == m_instances[i].get())
        {
            return i;
        }
    }
    return -1;
}

void InstanceList::propertiesChanged(BaseInstance* inst)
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
    if (!m_groupsLoaded)
    {
        loadGroupList();
    }

    const auto instance_root = FS::pathCombine(m_instDir, id);
    auto instance_settings = std::make_shared<INISettingsObject>(
        FS::pathCombine(instance_root, u"instance.cfg"_s));
    InstancePtr instance;

    instance_settings->registerSetting(u"InstanceType"_s, u""_s);

    const QString instance_type =
        instance_settings->get(u"InstanceType"_s).toString();

    // NOTE: Some PolyMC versions didn't save the InstanceType properly. We will
    // just bank on the probability that this is probably a OneSix instance
    if (instance_type == "OneSix"_L1 || instance_type.isEmpty())
    {
        instance.reset(new MinecraftInstance(
            m_globalSettings, instance_settings, instance_root));
    }
    else
    {
        instance.reset(new NullInstance(m_globalSettings, instance_settings,
                                        instance_root));
    }
    qCDebug(lcLauncher) << "Loaded instance " << instance->name() << " from "
             << instance->instanceRoot();
    return instance;
}

void InstanceList::saveGroupList()
{
    qCDebug(lcLauncher) << "Will save group list now.";
    if (!m_instancesProbed)
    {
        qCDebug(lcLauncher) << "Group saving prevented because we don't know the full "
                    "list of instances yet.";
        return;
    }
    WatchLock lock(*m_watcher, m_instDir);
    const QString group_file_name = m_instDir + u"/instgroups.json"_s;
    QMap<QString, QSet<QString>> reverse_group_map;
    for (auto iter = m_instanceGroupIndex.cbegin();
         iter != m_instanceGroupIndex.cend(); ++iter)
    {
        const QString& id = iter.key();
        const QString& group = iter.value();
        if (group.isEmpty())
        {
            continue;
        }
        if (!instanceSet.contains(id))
        {
            qCDebug(lcLauncher) << "Skipping saving missing instance" << id
                     << "to groups list.";
            continue;
        }

        reverse_group_map[group].insert(id);
    }
    QJsonObject toplevel;
    toplevel.insert(u"formatVersion"_s, QJsonValue(u"1"_s));
    QJsonObject groups_object;
    for (auto iter = reverse_group_map.cbegin();
         iter != reverse_group_map.cend(); ++iter)
    {
        const auto& instances = iter.value();
        const auto& name = iter.key();
        QJsonObject group_obj;
        QJsonArray instance_array;
        group_obj.insert(u"hidden"_s,
                         QJsonValue(m_collapsedGroups.contains(name)));
        for (const auto& item : instances)
        {
            instance_array.append(QJsonValue(item));
        }
        group_obj.insert(u"instances"_s, instance_array);
        groups_object.insert(name, group_obj);
    }
    toplevel.insert(u"groups"_s, groups_object);
    const QJsonDocument doc(toplevel);
    try
    {
        FS::write(group_file_name, doc.toJson());
        qCDebug(lcLauncher) << "Group list saved.";
    }
    catch (const FS::FileSystemException& e)
    {
        qCCritical(lcLauncher) << "Failed to write instance group file :" << e.cause();
    }
}

void InstanceList::loadGroupList()
{
    qCDebug(lcLauncher) << "Will load group list now.";

    const QString group_file_name = m_instDir + u"/instgroups.json"_s;

    // if there's no group file, fail
    if (!QFileInfo(group_file_name).exists())
    {
        return;
    }

    QByteArray json_data;
    try
    {
        json_data = FS::read(group_file_name);
    }
    catch (const FS::FileSystemException& e)
    {
        qCCritical(lcLauncher) << "Failed to read instance group file :" << e.cause();
        return;
    }

    QJsonParseError error;
    const QJsonDocument json_doc = QJsonDocument::fromJson(json_data, &error);

    // if the json was bad, fail
    if (error.error != QJsonParseError::NoError)
    {
        qCCritical(lcLauncher)
            << u"Failed to parse instance group file: %1 at offset %2"_s
                   .arg(error.errorString(), QString::number(error.offset))
                   .toUtf8();
        return;
    }

    // if the root of the json wasn't an object, fail
    if (!json_doc.isObject())
    {
        qCWarning(lcLauncher) << "Invalid group file. Root entry should be an object.";
        return;
    }

    const QJsonObject root_obj = json_doc.object();

    // Make sure the format version matches, otherwise fail.
    if (root_obj.value(u"formatVersion"_s).toVariant().toInt() !=
        g_group_file_format_version)
    {
        return;
    }

    // Get the groups. if it's not an object, fail
    if (!root_obj.value(u"groups"_s).isObject())
    {
        qCWarning(lcLauncher) << "Invalid group list JSON: 'groups' should be an object.";
        return;
    }

    QSet<QString> group_set;
    m_instanceGroupIndex.clear();

    // Iterate through all the groups.
    const QJsonObject group_mapping = root_obj.value(u"groups"_s).toObject();
    for (auto iter = group_mapping.constBegin();
         iter != group_mapping.constEnd(); ++iter)
    {
        const QString group_name = iter.key();

        // If not an object, complain and skip to the next one.
        if (!iter.value().isObject())
        {
            qCWarning(lcLauncher)
                << u"Group '%1' in the group list should be an object."_s
                       .arg(group_name)
                       .toUtf8();
            continue;
        }

        const QJsonObject group_obj = iter.value().toObject();
        if (!group_obj.value(u"instances"_s).isArray())
        {
            qCWarning(lcLauncher) << u"Group '%1' in the group list is invalid. It "
                              "should contain an array called 'instances'."_s
                              .arg(group_name)
                              .toUtf8();
            continue;
        }

        // keep a list/set of groups for choosing
        group_set.insert(group_name);

        if (group_obj.value(u"hidden"_s).toBool(false))
        {
            m_collapsedGroups.insert(group_name);
        }

        // Iterate through the list of instances in the group.
        const QJsonArray instances_array =
            group_obj.value(u"instances"_s).toArray();

        for (const QJsonValue& instance_value : instances_array)
        {
            m_instanceGroupIndex[instance_value.toString()] = group_name;
        }
    }
    m_groupsLoaded = true;
    m_groupNameCache.unite(group_set);
    qCDebug(lcLauncher) << "Group list loaded.";
}

void InstanceList::instanceDirContentsChanged(const QString& /*path*/)
{
    Q_EMIT instancesChanged();
}

void InstanceList::on_InstFolderChanged(const Setting& /*setting*/,
                                        const QVariant& value)
{
    const QString target_dir = value.toString();
    FS::ensureFolderPathExists(target_dir);

    QString new_instance_dir = QDir(target_dir).canonicalPath();
    if (new_instance_dir.isEmpty())
    {
        new_instance_dir = QDir(target_dir).absolutePath();
    }
    if (new_instance_dir != m_instDir)
    {
        if (m_groupsLoaded)
        {
            saveGroupList();
        }
        if (!m_instDir.isEmpty())
        {
            m_watcher->removePath(m_instDir);
        }
        m_instDir = new_instance_dir;
        if (!m_instDir.isEmpty())
        {
            m_watcher->addPath(m_instDir);
        }
        m_instanceGroupIndex.clear();
        m_collapsedGroups.clear();
        m_groupNameCache.clear();
        m_groupsLoaded = false;
        Q_EMIT instancesChanged();
    }
}

void InstanceList::on_GroupStateChanged(const QString& group, bool collapsed)
{
    qCDebug(lcLauncher) << "Group" << group << (collapsed ? "collapsed" : "expanded");
    if (collapsed)
    {
        m_collapsedGroups.insert(group);
    }
    else
    {
        m_collapsedGroups.remove(group);
    }
    saveGroupList();
}

class InstanceStaging : public Task
{
    Q_OBJECT
    const unsigned minBackoff = 1;
    const unsigned maxBackoff = 16;

public:
    InstanceStaging(InstanceList* parent, InstanceTask* child, QString path,
                    const InstanceName& name, QString group)
        : m_parent(parent),
          backoff(minBackoff, maxBackoff),
          m_stagingPath(std::move(path)),
          m_instance_name(name),
          m_groupName(std::move(group))
    {
        m_child.reset(child);
        connect(child, &Task::succeeded, this, &InstanceStaging::childSucceded);
        connect(child, &Task::failed, this, &InstanceStaging::childFailed);
        connect(child, &Task::aborted, this, &InstanceStaging::childAborted);
        connect(child, &Task::abortStatusChanged, this,
                &InstanceStaging::setAbortable);
        connect(child, &Task::status, this, &InstanceStaging::setStatus);
        connect(child, &Task::progress, this, &InstanceStaging::setProgress);
        connect(child, &Task::progressFormat, this,
                &InstanceStaging::setProgressFormat);
        connect(child, &Task::details, this, &Task::details);
        m_backoffTimer.setSingleShot(true);
        connect(&m_backoffTimer, &QTimer::timeout, this,
                &InstanceStaging::childSucceded);
    }

    virtual ~InstanceStaging() {}

    // FIXME/TODO: add ability to abort during instance commit retries
    bool abort() override
    {
        if (!canAbort())
        {
            return false;
        }

        return m_child->abort();
    }
    bool canAbort() const override
    {
        return m_child->canAbort();
    }

protected:
    virtual void executeTask() override
    {
        if (m_stagingPath.isEmpty())
        {
            emitFailed(
                tr("Failed to create a temporary folder for the instance in "
                   "the instances folder."));
            return;
        }
        m_child->start();
    }
    QStringList warnings() const override
    {
        return m_child->warnings();
    }

private Q_SLOTS:
    void childSucceded()
    {
        const unsigned sleep_time = backoff.next();
        if (m_parent->commitStagedInstance(m_stagingPath, m_instance_name,
                                           m_groupName,
                                           m_child->shouldOverride()))
        {
            emitSucceeded();
            return;
        }
        // we actually failed, retry?
        if (sleep_time == maxBackoff)
        {
            m_parent->destroyStagingPath(m_stagingPath);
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
        m_backoffTimer.start(sleep_time * 500);
    }
    void childFailed(const QString& reason)
    {
        m_parent->destroyStagingPath(m_stagingPath);
        emitFailed(reason);
    }

    void childAborted()
    {
        m_parent->destroyStagingPath(m_stagingPath);
        emitAborted();
    }

private:
    InstanceList* m_parent;
    /*
     * WHY: the whole reason why this uses an exponential backoff retry scheme
     * is antivirus on Windows. Basically, it starts messing things up while the
     * launcher is extracting/creating instances and causes that horrible
     * failure that is NTFS to lock files in place because they are open.
     */
    ExponentialSeries backoff;
    QString m_stagingPath;
    unique_qobject_ptr<InstanceTask> m_child;
    InstanceName m_instance_name;
    QString m_groupName;
    QTimer m_backoffTimer;
};

Task* InstanceList::wrapInstanceTask(InstanceTask* task)
{
    const auto staging_path = getStagedInstancePath();
    task->setStagingPath(staging_path);
    task->setParentSettings(m_globalSettings);
    return new InstanceStaging(this, task, staging_path, *task, task->group());
}

QString InstanceList::getStagedInstancePath()
{
    const QString key = QUuid::createUuid().toString();
    const QString temp_dir = u".LAUNCHER_TEMP/"_s;
    const QString relative_path = FS::pathCombine(temp_dir, key);
    const auto path = FS::pathCombine(m_instDir, relative_path);
    if (!FS::ensureFolderPathExists(path))
    {
        return QString();
    }
#ifdef Q_OS_WIN32
    const auto temp_path = FS::pathCombine(m_instDir, temp_dir);
    SetFileAttributesW(
        temp_path.toStdWString().c_str(),
        FILE_ATTRIBUTE_HIDDEN | FILE_ATTRIBUTE_NOT_CONTENT_INDEXED);
#endif
    return path;
}

bool InstanceList::commitStagedInstance(const QString& path,
                                        const InstanceName& name,
                                        const QString& group, bool overwrite)
{
    QString instance_id;
    if (overwrite)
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
        instance_id = FS::dirNameFromString(name.modifiedName(), m_instDir);
    }

    {
        WatchLock lock(*m_watcher, m_instDir);
        const QString destination = FS::pathCombine(m_instDir, instance_id);

        if (overwrite)
        {
            if (!FS::mergeFolders(destination, path))
            {
                qCWarning(lcLauncher) << "Failed to override" << path << "to"
                           << destination;
                return false;
            }
            destroyStagingPath(path);
        }
        else
        {
            QDir dir;
            if (!dir.rename(path, destination))
            {
                qCWarning(lcLauncher) << "Failed to move" << path << "to" << destination;
                return false;
            }

            m_instanceGroupIndex[instance_id] = group;
            m_groupNameCache.insert(group);
        }

        instanceSet.insert(instance_id);

        Q_EMIT instancesChanged();
        Q_EMIT instanceSelectRequest(instance_id);
    }

    saveGroupList();
    return true;
}

bool InstanceList::destroyStagingPath(const QString& path)
{
    return FS::deletePath(path);
}

int64_t InstanceList::getTotalPlayTime()
{
    updateTotalPlayTime();
    return totalPlayTime;
}

#include "InstanceList.moc"

#include "moc_InstanceList.cpp"
