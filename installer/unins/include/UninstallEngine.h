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

#include <windows.h>

#include <cstdint>
#include <string>

#include "DirectoryInspect.h"
#include "Manifest.h"
#include "Types.h"

namespace Installer
{

struct UninstallPlan
{
    std::wstring m_install_dir;
    std::wstring m_user_data_dir;
    InstallScope m_scope = InstallScope::User;
    bool m_remove_user_data = false;
    bool m_defer_uninstaller_binary = false;
    bool m_force_close_running = false;
    DWORD m_exclude_pid = 0;
};

struct UninstallReport
{
    std::wstring m_install_dir;
    uint32_t m_files_removed = 0;
    uint32_t m_shortcuts_removed = 0;
    uint32_t m_remaining_user_entries = 0;
    bool m_user_data_removed = false;
};

[[nodiscard]] Result<UninstallReport> performUninstall(
    const UninstallPlan& plan, const ProgressSink& sink);

void waitForPidExit(DWORD pid, DWORD timeoutms) noexcept;

void finalizeDeferredUninstallCleanup(std::wstring_view installdir,
                                      std::wstring_view selfexe,
                                      std::wstring_view doneevent,
                                      DWORD parentpid);

}  // namespace Installer
