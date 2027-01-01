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

#include "InstanceGroups.h"
#include "Logging.h"

#include <QDebug>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonParseError>
#include <QJsonValue>
#include <QMap>
#include <QVariant>

#include "FileSystem.h"

using namespace Qt::StringLiterals;

namespace
{
constexpr int k_group_file_format_version = 1;
}  // namespace

void InstanceGroups::clear()
{
    m_instance_groups.clear();
    m_group_names.clear();
    m_collapsed_groups.clear();
    m_loaded = false;
}

GroupId InstanceGroups::groupFor(const InstanceId& id) const
{
    return m_instance_groups.value(id);
}

bool InstanceGroups::setGroup(const InstanceId& id, const GroupId& group)
{
    if (group.isEmpty())
    {
        return m_instance_groups.remove(id);
    }

    auto it = m_instance_groups.find(id);
    if (it != m_instance_groups.end())
    {
        if (it.value() == group)
        {
            return false;
        }
        it.value() = group;
    }
    else
    {
        m_instance_groups.insert(id, group);
    }
    m_group_names.insert(group);
    return true;
}

bool InstanceGroups::removeInstance(const InstanceId& id)
{
    return m_instance_groups.remove(id);
}

QList<InstanceId> InstanceGroups::removeGroup(const GroupId& group)
{
    QList<InstanceId> affected;
    for (auto it = m_instance_groups.begin(); it != m_instance_groups.end();)
    {
        if (it.value() == group)
        {
            affected.append(it.key());
            it = m_instance_groups.erase(it);
        }
        else
        {
            ++it;
        }
    }
    m_group_names.remove(group);
    m_collapsed_groups.remove(group);
    return affected;
}

QStringList InstanceGroups::groupNames() const
{
    return m_group_names.values();
}

bool InstanceGroups::isCollapsed(const GroupId& group) const
{
    return m_collapsed_groups.contains(group);
}

void InstanceGroups::setCollapsed(const GroupId& group, bool collapsed)
{
    if (collapsed)
    {
        m_collapsed_groups.insert(group);
    }
    else
    {
        m_collapsed_groups.remove(group);
    }
}

bool InstanceGroups::save(const QString& root,
                          const QSet<InstanceId>& present) const
{
    qCDebug(lcLauncher) << "Will save group list now.";

    const QString group_file_name = root + u"/instgroups.json"_s;
    QMap<QString, QSet<QString>> reverse_group_map;
    for (auto iter = m_instance_groups.cbegin();
         iter != m_instance_groups.cend(); ++iter)
    {
        const QString& id = iter.key();
        const QString& group = iter.value();
        if (group.isEmpty())
        {
            continue;
        }
        if (!present.contains(id))
        {
            qCDebug(lcLauncher)
                << "Skipping saving missing instance" << id << "to groups list.";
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
                         QJsonValue(m_collapsed_groups.contains(name)));
        for (const auto& item : instances)
        {
            instance_array.append(QJsonValue(item));
        }
        group_obj.insert(u"instances"_s, instance_array);
        groups_object.insert(name, group_obj);
    }
    toplevel.insert(u"groups"_s, groups_object);

    const QJsonDocument doc(toplevel);
    if (const auto res = FS::write(group_file_name, doc.toJson()); !res)
    {
        qCCritical(lcLauncher)
            << "Failed to write instance group file :" << res.error();
        return false;
    }
    qCDebug(lcLauncher) << "Group list saved.";
    return true;
}

void InstanceGroups::load(const QString& root)
{
    qCDebug(lcLauncher) << "Will load group list now.";

    const QString group_file_name = root + u"/instgroups.json"_s;
    if (!QFileInfo(group_file_name).exists())
    {
        m_loaded = true;
        return;
    }

    const auto json_data = FS::read(group_file_name);
    if (!json_data)
    {
        qCCritical(lcLauncher)
            << "Failed to read instance group file :" << json_data.error();
        return;
    }

    QJsonParseError error;
    const QJsonDocument json_doc =
        QJsonDocument::fromJson(json_data.value(), &error);
    if (error.error != QJsonParseError::NoError)
    {
        qCCritical(lcLauncher)
            << u"Failed to parse instance group file: %1 at offset %2"_s
                   .arg(error.errorString(), QString::number(error.offset))
                   .toUtf8();
        return;
    }

    if (!json_doc.isObject())
    {
        qCWarning(lcLauncher)
            << "Invalid group file. Root entry should be an object.";
        return;
    }

    const QJsonObject root_obj = json_doc.object();
    if (root_obj.value("formatVersion"_L1).toVariant().toInt() !=
        k_group_file_format_version)
    {
        return;
    }

    if (!root_obj.value("groups"_L1).isObject())
    {
        qCWarning(lcLauncher)
            << "Invalid group list JSON: 'groups' should be an object.";
        return;
    }

    QSet<QString> group_set;
    m_instance_groups.clear();

    const QJsonObject group_mapping = root_obj.value("groups"_L1).toObject();
    for (auto iter = group_mapping.constBegin();
         iter != group_mapping.constEnd(); ++iter)
    {
        const QString group_name = iter.key();
        if (!iter.value().isObject())
        {
            qCWarning(lcLauncher)
                << u"Group '%1' in the group list should be an object."_s
                       .arg(group_name)
                       .toUtf8();
            continue;
        }

        const QJsonObject group_obj = iter.value().toObject();
        if (!group_obj.value("instances"_L1).isArray())
        {
            qCWarning(lcLauncher)
                << u"Group '%1' in the group list is invalid. It should "
                   "contain an array called 'instances'."_s.arg(group_name)
                       .toUtf8();
            continue;
        }

        group_set.insert(group_name);
        if (group_obj.value("hidden"_L1).toBool(false))
        {
            m_collapsed_groups.insert(group_name);
        }

        const QJsonArray instances_array =
            group_obj.value("instances"_L1).toArray();
        for (const QJsonValue& instance_value : instances_array)
        {
            m_instance_groups.insert(instance_value.toString(), group_name);
        }
    }

    m_loaded = true;
    m_group_names.unite(group_set);
    qCDebug(lcLauncher) << "Group list loaded.";
}
