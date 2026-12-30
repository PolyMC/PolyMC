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
#include <string_view>
#include <vector>

namespace Installer
{

struct RunningProcess
{
    DWORD m_pid = 0;
    std::wstring m_image_path;
};

[[nodiscard]] std::vector<RunningProcess> findProcessesInDirectory(
    std::wstring_view dir, DWORD excludepid = 0);

[[nodiscard]] std::vector<RunningProcess> closeProcessesInDirectory(
    std::wstring_view dir, bool forceterminate, DWORD timeoutms,
    DWORD excludepid = 0);

}  // namespace Installer
