#include <cstdint>
#include <windows.h>

#include "BitCast.h"
#include "WinDarkmode.h"

namespace WinDarkmode
{

namespace
{
enum PreferredAppMode
{
    AppMode_Default = 0,
    AppMode_AllowDark = 1,
};

struct WindowCompositionAttribData
{
    DWORD m_attrib;
    PVOID m_data;
    SIZE_T m_size;
};

using fnDwmSetWindowAttribute = HRESULT(WINAPI*)(HWND hwnd, DWORD attribute,
                                                 LPCVOID value, DWORD size);
using fnAllowDarkModeForWindow = BOOL(WINAPI*)(HWND hwnd, BOOL allow);
using fnSetPreferredAppMode = PreferredAppMode(WINAPI*)(PreferredAppMode mode);
using fnSetWindowCompositionAttribute =
    BOOL(WINAPI*)(HWND hwnd, WindowCompositionAttribData* data);

constexpr DWORD g_wca_usedarkmodecolors = 26;

template <typename Fn>
Fn loadProc(HMODULE module, LPCSTR name) noexcept
{
    return module ? bitCast<Fn>(GetProcAddress(module, name)) : nullptr;
}

constexpr DWORD g_dwmwa_use_immersive_dark_mode = 20;
constexpr DWORD g_dwmwa_use_immersive_dark_mode_before_20h1 = 19;

BOOL IsWindows11()
{
    const HMODULE kernel32 = GetModuleHandleW(L"kernel32.dll");
    return kernel32 != nullptr &&
           GetProcAddress(kernel32, "Wow64SetThreadDefaultGuestMachine") !=
               nullptr;  // Win11 21h2+
}

BOOL IsWindows10_Only()
{
    const HMODULE kernel32 = GetModuleHandleW(L"kernel32.dll");
    const HMODULE ntdll = GetModuleHandleW(L"ntdll.dll");
    return kernel32 != nullptr && ntdll != nullptr &&
           GetProcAddress(kernel32, "SetThreadSelectedCpuSets") != nullptr &&
           GetProcAddress(ntdll, "ZwSetInformationCpuPartition") == nullptr;
}
}  // namespace

void setWindowDarkModeEnabled(WId winid, bool enabled)
{
    const auto hwnd = bitCast<HWND>(winid);
    if (!hwnd || (!IsWindows10_Only() && !IsWindows11()))
    {
        return;
    }

    BOOL dark_enabled = enabled ? TRUE : FALSE;

    // Try the documented DwmSetWindowAttribute API first (Win10 20H1+ / Win11,
    // with attribute 19 fallback for Win10 1903-1909).
    bool dwm_applied = false;
    if (HMODULE dwmapi = LoadLibraryW(L"dwmapi.dll"))
    {
        auto dwm_set_window_attribute =
            loadProc<fnDwmSetWindowAttribute>(dwmapi, "DwmSetWindowAttribute");
        if (dwm_set_window_attribute)
        {
            if (SUCCEEDED(dwm_set_window_attribute(
                    hwnd, g_dwmwa_use_immersive_dark_mode, &dark_enabled,
                    sizeof(dark_enabled))) ||
                SUCCEEDED(dwm_set_window_attribute(
                    hwnd, g_dwmwa_use_immersive_dark_mode_before_20h1,
                    &dark_enabled, sizeof(dark_enabled))))
            {
                dwm_applied = true;
            }
        }
        FreeLibrary(dwmapi);
    }

    if (!dwm_applied)
    {
        WindowCompositionAttribData data = {
            g_wca_usedarkmodecolors, &dark_enabled, sizeof(dark_enabled)};
        const HMODULE user32 = GetModuleHandleW(L"user32.dll");
        auto set_composition_attribute =
            loadProc<fnSetWindowCompositionAttribute>(
                user32, "SetWindowCompositionAttribute");
        if (set_composition_attribute)
        {
            set_composition_attribute(hwnd, &data);
        }
    }

    // Verified these ordinals are stable through Win11 22H2+
    const HMODULE uxtheme = GetModuleHandleW(L"uxtheme.dll");
    if (uxtheme)
    {
        auto allow_dark_mode = loadProc<fnAllowDarkModeForWindow>(
            uxtheme, MAKEINTRESOURCEA(133));
        if (allow_dark_mode)
        {
            allow_dark_mode(hwnd, dark_enabled);
        }

        auto set_preferred_app_mode = loadProc<fnSetPreferredAppMode>(
            uxtheme, MAKEINTRESOURCEA(135));
        if (set_preferred_app_mode)
        {
            set_preferred_app_mode(enabled ? AppMode_AllowDark
                                           : AppMode_Default);
        }
    }
}

}  // namespace WinDarkmode
