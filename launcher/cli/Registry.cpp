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

#include "cli/Registry.h"

#include "cli/AccountCommands.h"
#include "cli/ContentCommands.h"
#include "cli/InfoCommand.h"
#include "cli/InstanceCommands.h"
#include "cli/LaunchCommands.h"
#include "cli/ModpackCommands.h"
#include "cli/ServerCommands.h"
#include "cli/WorldCommands.h"

#include <QSet>
#include <QtAssert>

#include <algorithm>

namespace Cli
{

namespace RegistryDetail
{

bool compareCommandAction(const Command* lhs, const Command* rhs)
{
    return lhs->action() < rhs->action();
}

}  // namespace RegistryDetail

void Registry::addGroup(const QString& name, const QString& description)
{
    m_group_descriptions.insert(name, description);
}

void Registry::add(std::unique_ptr<Command> command)
{
    if (!command)
    {
        return;
    }

    const QString group = command->group();
    const QString action = command->action();
    Q_ASSERT(!group.isEmpty());
    Q_ASSERT(find(group, action) == nullptr);
    if (action.isEmpty())
    {
        Q_ASSERT(actionsInGroup(group).isEmpty());
    }
    else
    {
        Q_ASSERT(findStandalone(group) == nullptr);
    }

    m_commands.push_back(std::move(command));
}

bool Registry::hasGroup(const QString& group) const
{
    for (const auto& cmd : m_commands)
    {
        if (cmd->group() == group)
        {
            return true;
        }
    }
    return false;
}

QString Registry::groupDescription(const QString& group) const
{
    const auto it = m_group_descriptions.constFind(group);
    if (it != m_group_descriptions.constEnd())
    {
        return it.value();
    }
    if (const Command* standalone = findStandalone(group))
    {
        return standalone->summary();
    }
    return {};
}

QStringList Registry::groups() const
{
    QSet<QString> seen;
    for (const auto& cmd : m_commands)
    {
        seen.insert(cmd->group());
    }
    QStringList list(seen.cbegin(), seen.cend());
    list.sort();
    return list;
}

Command* Registry::findStandalone(const QString& group) const
{
    for (const auto& cmd : m_commands)
    {
        if (cmd->group() == group && cmd->action().isEmpty())
        {
            return cmd.get();
        }
    }
    return nullptr;
}

Command* Registry::find(const QString& group, const QString& action) const
{
    for (const auto& cmd : m_commands)
    {
        if (cmd->group() == group && cmd->action() == action)
        {
            return cmd.get();
        }
    }
    return nullptr;
}

QList<Command*> Registry::actionsInGroup(const QString& group) const
{
    QList<Command*> result;
    for (const auto& cmd : m_commands)
    {
        if (cmd->group() == group && !cmd->action().isEmpty())
        {
            result.append(cmd.get());
        }
    }
    std::sort(result.begin(), result.end(),
              RegistryDetail::compareCommandAction);
    return result;
}

void registerBuiltinCommands(Registry& registry)
{
    registerInfoCommand(registry);
    registerInstanceCommands(registry);
    registerLaunchCommands(registry);
    registerModpackCommands(registry);
    // Register additional command groups below (one line per group).
    registerAccountCommands(registry);
    registerContentCommands(registry);
    registerWorldCommands(registry);
    registerServerCommands(registry);
}

}  // namespace Cli
