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

#include "cli/Command.h"

#include <QList>
#include <QMap>
#include <QString>
#include <QStringList>

#include <memory>
#include <vector>

namespace Cli
{

class Registry
{
public:
    void addGroup(const QString& name, const QString& description);
    void add(std::unique_ptr<Command> command);

    [[nodiscard]] bool hasGroup(const QString& group) const;
    [[nodiscard]] QString groupDescription(const QString& group) const;
    [[nodiscard]] QStringList groups() const;

    [[nodiscard]] Command* findStandalone(const QString& group) const;
    [[nodiscard]] Command* find(const QString& group,
                                const QString& action) const;
    [[nodiscard]] QList<Command*> actionsInGroup(const QString& group) const;

    [[nodiscard]] const std::vector<std::unique_ptr<Command>>& commands()
        const noexcept;

private:
    QMap<QString, QString> m_group_descriptions;
    std::vector<std::unique_ptr<Command>> m_commands;
};

void registerBuiltinCommands(Registry& registry);

}  // namespace Cli
