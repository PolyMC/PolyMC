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

#include <pmc/WinHandle.h>

#ifdef _WIN32

#include <array>
#include <cstddef>
#include <cwchar>

namespace pmc
{

HMODULE loadSystemLibrary(const wchar_t* name, bool cached) noexcept
{
    if (name == nullptr || name[0] == L'\0')
    {
        return nullptr;
    }
    if (cached)
    {
        if (HMODULE existing = GetModuleHandleW(name))
        {
            return existing;
        }
    }

    HMODULE mod = LoadLibraryExW(name, nullptr, k_load_library_search_system32);
    if (mod != nullptr)
    {
        return mod;
    }

    // Unpatched Windows 7 SP1 without KB2533623 rejects
    // LOAD_LIBRARY_SEARCH_SYSTEM32 with ERROR_INVALID_PARAMETER.
    if (GetLastError() == ERROR_INVALID_PARAMETER)
    {
        std::array<wchar_t, MAX_PATH + 64> full{};
        const UINT len = GetSystemDirectoryW(full.data(), MAX_PATH);
        const size_t name_len = std::wcslen(name);
        if (len > 0 && len < MAX_PATH &&
            static_cast<size_t>(len) + 1 + name_len < full.size())
        {
            size_t pos = len;
            if (full[pos - 1] != L'\\')
            {
                full[pos++] = L'\\';
            }
            for (size_t i = 0; i <= name_len; ++i)
            {
                full[pos + i] = name[i];
            }
            mod = LoadLibraryExW(full.data(), nullptr,
                                 LOAD_WITH_ALTERED_SEARCH_PATH);
        }
    }
    return mod;
}

}  // namespace pmc

#endif  // _WIN32
