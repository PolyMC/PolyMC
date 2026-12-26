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

#include <QHash>
#include <QList>
#include <QSet>
#include <QString>
#include <QStringList>

using InstanceId = QString;
using GroupId = QString;

class InstanceGroups
{
public:
    void load(const QString& root);
    void save(const QString& root, const QSet<InstanceId>& present) const;
    void clear();

    [[nodiscard]] bool isLoaded() const noexcept
    {
        return m_loaded;
    }

    [[nodiscard]] GroupId groupFor(const InstanceId& id) const;
    bool setGroup(const InstanceId& id, const GroupId& group);
    bool removeInstance(const InstanceId& id);
    QList<InstanceId> removeGroup(const GroupId& group);

    [[nodiscard]] QStringList groupNames() const;
    [[nodiscard]] bool isCollapsed(const GroupId& group) const;
    void setCollapsed(const GroupId& group, bool collapsed);

private:
    QHash<InstanceId, GroupId> m_instance_groups;
    QSet<GroupId> m_group_names;
    QSet<GroupId> m_collapsed_groups;
    bool m_loaded = false;
};
