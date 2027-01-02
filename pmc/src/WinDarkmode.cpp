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

#include <pmc/WinDarkmode.h>

#ifdef _WIN32

#include <cstdint>

#include <pmc/BitCast.h>
#include <pmc/WinHandle.h>

namespace pmc
{

namespace
{

enum class PreferredAppMode : int
{
    Default = 0,
    AllowDark = 1,
};

struct WindowCompositionAttribData
{
    DWORD m_attrib;
    PVOID m_data;
    SIZE_T m_size;
};

using FnRtlGetVersion = LONG(WINAPI*)(PRTL_OSVERSIONINFOW info);
using FnDwmSetWindowAttribute = HRESULT(WINAPI*)(HWND hwnd, DWORD attr,
                                                 LPCVOID val, DWORD size);
using FnAllowDarkModeForWindow = BOOL(WINAPI*)(HWND hwnd, BOOL allow);
using FnAllowDarkModeForApp = BOOL(WINAPI*)(BOOL allow);
using FnSetPreferredAppMode = PreferredAppMode(WINAPI*)(PreferredAppMode mode);
using FnFlushMenuThemes = void(WINAPI*)();
using FnSetWindowCompositionAttribute =
    BOOL(WINAPI*)(HWND hwnd, WindowCompositionAttribData* data);
using FnSetWindowTheme = HRESULT(WINAPI*)(HWND hwnd, LPCWSTR subapp,
                                          LPCWSTR subid);

constexpr DWORD k_dwmwa_dark_mode = 20;
constexpr DWORD k_dwmwa_dark_mode_legacy = 19;
constexpr DWORD k_wca_use_dark_mode_colors = 26;

[[nodiscard]] DWORD queryWindows10Build() noexcept
{
    const HMODULE ntdll = GetModuleHandleW(L"ntdll.dll");
    const auto rtl_get_version =
        loadProc<FnRtlGetVersion>(ntdll, "RtlGetVersion");
    if (rtl_get_version == nullptr)
    {
        return 0;
    }
    RTL_OSVERSIONINFOW ver{};
    ver.dwOSVersionInfoSize = sizeof(ver);
    if (rtl_get_version(&ver) != 0)
    {
        return 0;
    }
    if (ver.dwMajorVersion > 10)
    {
        return 0xFFFFFFFFu;
    }
    return ver.dwMajorVersion == 10 ? ver.dwBuildNumber : 0;
}

[[nodiscard]] DWORD windows10Build() noexcept
{
    static const DWORD build = queryWindows10Build();
    return build;
}

}  // namespace

bool isHighContrastEnabled() noexcept
{
    HIGHCONTRASTW hc{};
    hc.cbSize = sizeof(hc);
    if (!SystemParametersInfoW(SPI_GETHIGHCONTRAST, sizeof(hc), &hc, 0))
    {
        return false;
    }
    return (hc.dwFlags & HCF_HIGHCONTRASTON) != 0;
}

bool isSystemDarkMode() noexcept
{
    // Windows 10 1809 (build 17763) introduced dark titlebars and
    // DarkMode_Explorer controls; earlier 1607-1803 builds expose
    // AppsUseLightTheme without Win32 dark control theme support.
    if (windows10Build() < 17763 || isHighContrastEnabled())
    {
        return false;
    }

    UniqueHKey key;
    const LSTATUS st = RegOpenKeyExW(
        HKEY_CURRENT_USER,
        L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize", 0,
        KEY_READ, key.put());
    if (st != ERROR_SUCCESS)
    {
        return false;
    }

    DWORD value = 1;
    DWORD type = 0;
    DWORD size = sizeof(value);
    auto* raw = static_cast<BYTE*>(static_cast<void*>(&value));
    if (RegQueryValueExW(key.get(), L"AppsUseLightTheme", nullptr, &type, raw,
                         &size) == ERROR_SUCCESS &&
        type == REG_DWORD)
    {
        return value == 0;
    }
    return false;
}

HRESULT setDwmWindowAttribute(HWND hwnd, DWORD attr, LPCVOID val,
                              DWORD size) noexcept
{
    if (hwnd == nullptr)
    {
        return E_INVALIDARG;
    }
    static const FnDwmSetWindowAttribute fn = loadProc<FnDwmSetWindowAttribute>(
        loadSystemLibrary(L"dwmapi.dll", true), "DwmSetWindowAttribute");
    if (fn == nullptr)
    {
        return E_NOTIMPL;
    }
    return fn(hwnd, attr, val, size);
}

void applyWindowDarkMode(HWND hwnd, bool enabled) noexcept
{
    // Dark mode DWM attributes and uxtheme ordinals 133/135/136 were introduced
    // in Windows 10 1809 (build 17763). Calling those ordinals on older Windows
    // hits unrelated undocumented exports.
    const DWORD build = windows10Build();
    if (hwnd == nullptr || build < 17763)
    {
        return;
    }

    BOOL dark = enabled ? TRUE : FALSE;
    const bool dwm_applied =
        SUCCEEDED(setDwmWindowAttribute(hwnd, k_dwmwa_dark_mode, &dark,
                                        sizeof(dark))) ||
        SUCCEEDED(setDwmWindowAttribute(hwnd, k_dwmwa_dark_mode_legacy, &dark,
                                        sizeof(dark)));

    if (!dwm_applied)
    {
        WindowCompositionAttribData data = {k_wca_use_dark_mode_colors, &dark,
                                            sizeof(dark)};
        const HMODULE user32 = GetModuleHandleW(L"user32.dll");
        const auto set_comp = loadProc<FnSetWindowCompositionAttribute>(
            user32, "SetWindowCompositionAttribute");
        if (set_comp != nullptr)
        {
            set_comp(hwnd, &data);
        }
    }

    const HMODULE uxtheme = loadSystemLibrary(L"uxtheme.dll", true);
    if (uxtheme != nullptr)
    {
        if (build >= 18362)
        {
            const auto set_mode = loadProc<FnSetPreferredAppMode>(
                uxtheme, bitCast<LPCSTR>(static_cast<uintptr_t>(135)));
            if (set_mode != nullptr)
            {
                set_mode(enabled ? PreferredAppMode::AllowDark
                                 : PreferredAppMode::Default);
            }
        }
        else
        {
            const auto allow_app = loadProc<FnAllowDarkModeForApp>(
                uxtheme, bitCast<LPCSTR>(static_cast<uintptr_t>(135)));
            if (allow_app != nullptr)
            {
                allow_app(dark);
            }
        }
        const auto allow_wnd = loadProc<FnAllowDarkModeForWindow>(
            uxtheme, bitCast<LPCSTR>(static_cast<uintptr_t>(133)));
        if (allow_wnd != nullptr)
        {
            allow_wnd(hwnd, dark);
        }
        const auto flush_menus = loadProc<FnFlushMenuThemes>(
            uxtheme, bitCast<LPCSTR>(static_cast<uintptr_t>(136)));
        if (flush_menus != nullptr)
        {
            flush_menus();
        }
    }
}

void applyControlTheme(HWND ctrl, bool dark) noexcept
{
    if (ctrl == nullptr)
    {
        return;
    }
    const HMODULE uxtheme = loadSystemLibrary(L"uxtheme.dll", true);
    const auto set_theme =
        loadProc<FnSetWindowTheme>(uxtheme, "SetWindowTheme");
    if (set_theme != nullptr)
    {
        const bool use_dark = dark && windows10Build() >= 17763;
        const wchar_t* theme_name = use_dark ? L"DarkMode_Explorer" : L"Explorer";
        if (use_dark)
        {
            wchar_t cls[32]{};
            if (GetClassNameW(ctrl, cls, 32) > 0 &&
                _wcsicmp(cls, L"Edit") == 0)
            {
                theme_name = L"DarkMode_CFD";
            }
        }
        set_theme(ctrl, theme_name, nullptr);
    }
}

}  // namespace pmc

#endif  // _WIN32
