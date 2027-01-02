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

#include <optional>
#include <string>
#include <string_view>

#include "Manifest.h"
#include "Types.h"

namespace Installer
{

struct InstallerCLIOptions
{
    bool m_silent = false;
    bool m_elevated = false;
    bool m_no_uninstaller = false;
    bool m_launch_after = false;
    bool m_show_help = false;
    std::optional<bool> m_start_menu;
    std::optional<bool> m_desktop;
    std::optional<InstallScope> m_scope;
    std::wstring m_install_dir;
};

[[nodiscard]] Result<InstallerCLIOptions> parseInstallerCommandLine(
    std::wstring_view cmdline, bool* silentout = nullptr);

[[nodiscard]] std::wstring buildInstallerRelaunchArgs(
    const InstallerCLIOptions& opts);

}  // namespace Installer
