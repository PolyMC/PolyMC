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

#include <string>
#include <string_view>

namespace pmc::fs
{

[[nodiscard]] int compareIgnoreCase(std::wstring_view lhs,
                                    std::wstring_view rhs) noexcept;
[[nodiscard]] bool equalsIgnoreCase(std::wstring_view lhs,
                                    std::wstring_view rhs) noexcept;
[[nodiscard]] bool endsWithIgnoreCase(std::wstring_view text,
                                      std::wstring_view suffix) noexcept;

[[nodiscard]] std::wstring getFullPathName(std::wstring_view path);
[[nodiscard]] std::wstring toExtendedPath(std::wstring_view path);
[[nodiscard]] std::wstring stripExtendedPrefix(std::wstring_view path);
[[nodiscard]] std::wstring parentDirectory(std::wstring_view path);
[[nodiscard]] bool isPathInsideOrdinal(std::wstring_view child,
                                       std::wstring_view root,
                                       bool allowequal = false) noexcept;

[[nodiscard]] std::wstring getFinalPathByHandle(HANDLE handle,
                                                bool allownt = true);
[[nodiscard]] std::wstring resolveExistingPath(std::wstring_view path,
                                               bool allownt = true);
[[nodiscard]] std::wstring resolveCanonicalExistingPrefix(
    std::wstring_view path, bool allownt = false);

[[nodiscard]] bool isNameSurrogateReparsePoint(std::wstring_view path) noexcept;
[[nodiscard]] bool isReparsePointPath(std::wstring_view path) noexcept;
[[nodiscard]] bool isFindEntrySurrogateReparsePoint(
    const WIN32_FIND_DATAW& data, std::wstring_view extpath) noexcept;

[[nodiscard]] bool removeEntry(std::wstring_view path, DWORD attrs,
                               bool surrogate, int maxattempts = 8,
                               DWORD retrydelay = 10,
                               DWORD* error = nullptr) noexcept;

[[nodiscard]] bool deleteEntryNoFollow(std::wstring_view path,
                                       int maxattempts = 8,
                                       DWORD retrydelay = 10,
                                       DWORD* error = nullptr) noexcept;

[[nodiscard]] bool deletePathNoFollow(std::wstring_view path,
                                      DWORD* error = nullptr) noexcept;

[[nodiscard]] bool movePath(std::wstring_view from, std::wstring_view to,
                            DWORD flags = 0, int maxattempts = 1,
                            DWORD retrydelay = 50,
                            DWORD* error = nullptr) noexcept;

}  // namespace pmc::fs

#endif  // _WIN32
