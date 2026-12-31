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

#include "LaunchController.h"
#include "Result.h"
#include "cli/Command.h"
#include "cli/ExitCode.h"
#include "minecraft/launch/MinecraftServerTarget.h"

#include <QString>

namespace Cli
{

class Registry;

struct LaunchStartOptions
{
    QString m_instance_id;
    QString m_profile;
    QString m_server_raw;
    MinecraftServerTargetPtr m_server_target;
    QString m_offline_name;
    QString m_mode;
    bool m_online = true;
    bool m_demo = false;
    bool m_wait = false;
    bool m_log_stdout = false;
};

[[nodiscard]] ExitCode exitCodeFromFailureKind(
    LaunchController::FailureKind kind) noexcept;

[[nodiscard]] Result<LaunchStartOptions> parseLaunchStartOptions(
    const ParsedCommandArgs& args);

void registerLaunchCommands(Registry& registry);

}  // namespace Cli
