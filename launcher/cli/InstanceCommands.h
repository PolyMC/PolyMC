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

#include <QString>

class IconList;
class InstanceList;

namespace Meta
{
class Index;
}

namespace Cli
{

class Registry;

struct InstanceCommandDeps
{
    InstanceList* m_instances = nullptr;
    IconList* m_icons = nullptr;
    Meta::Index* m_meta_index = nullptr;
    QString m_executable_path;
    QString m_custom_data_dir;
    bool m_is_flatpak = false;
};

void registerInstanceCommands(Registry& registry,
                              const InstanceCommandDeps* deps = nullptr);

}  // namespace Cli
