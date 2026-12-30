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

#include <optional>
#include <string>

#include "Archive.h"
#include "InstallCLI.h"
#include "Manifest.h"

namespace Installer
{

struct InstallerSession
{
    std::wstring m_self_exe;
    ArchiveMetadata m_archive;
    InstallerCLIOptions m_cli;
    std::optional<std::wstring> m_existing_user;
    std::optional<std::wstring> m_existing_machine;

    InstallScope m_scope = InstallScope::User;
    std::wstring m_install_dir;
    bool m_custom_dir_edited = false;
    bool m_start_menu = true;
    bool m_desktop = false;
    bool m_create_uninstaller = true;
    bool m_launch_after = true;
    bool m_is_elevated = false;
};

[[nodiscard]] int runInstallerWindow(HINSTANCE instance, int showcmd,
                                     InstallerSession& session);

}  // namespace Installer
