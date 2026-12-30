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

#include <string>

#include "DirectoryInspect.h"
#include "Manifest.h"
#include "UninstallCLI.h"

namespace Installer
{

struct UninstallerSession
{
    std::wstring m_self_exe;
    std::wstring m_install_dir;
    std::wstring m_user_data_dir;
    bool m_user_data_exists = false;
    InstallScope m_scope = InstallScope::User;
    UninstallerCLIOptions m_cli;
    DirectoryInspection m_inspection;
    bool m_is_elevated = false;

    [[nodiscard]] bool needsElevation() const noexcept
    {
        if (m_is_elevated)
        {
            return false;
        }
        if (m_scope == InstallScope::Machine)
        {
            return true;
        }
        return !m_inspection.m_writable;
    }
};

[[nodiscard]] int runUninstallerWindow(HINSTANCE instance, int showcmd,
                                       UninstallerSession& session);

}  // namespace Installer
