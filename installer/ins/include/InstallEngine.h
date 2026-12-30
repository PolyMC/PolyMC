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

#include <cstdint>
#include <string>

#include "DirectoryInspect.h"
#include "Manifest.h"
#include "Types.h"

namespace Installer
{

struct InstallPlan
{
    std::wstring m_archive_path;
    std::wstring m_install_dir;
    InstallScope m_scope = InstallScope::User;
    bool m_create_start_menu = true;
    bool m_create_desktop = false;
    bool m_create_uninstaller = true;
    bool m_force_close_running = false;
};

struct InstallReport
{
    std::wstring m_install_dir;
    uint32_t m_files_installed = 0;
    uint32_t m_stale_files_removed = 0;
    uint64_t m_bytes_installed = 0;
    bool m_was_upgrade = false;
};

[[nodiscard]] Result<InstallReport> performInstall(const InstallPlan& plan,
                                                   const ProgressSink& sink);

[[nodiscard]] Result<void> launchApplicationDeElevated(
    std::wstring_view exe, std::wstring_view workdir);

}  // namespace Installer
