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

#ifdef _WIN32

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

namespace pmc
{

[[nodiscard]] bool isHighContrastEnabled() noexcept;
[[nodiscard]] bool isSystemDarkMode() noexcept;

[[nodiscard]] HRESULT setDwmWindowAttribute(HWND hwnd, DWORD attr, LPCVOID val,
                                            DWORD size) noexcept;
void applyWindowDarkMode(HWND hwnd, bool enabled) noexcept;
void applyControlTheme(HWND ctrl, bool dark) noexcept;

}  // namespace pmc

#endif  // _WIN32
