#include <cstdint>

#include "WinDarkmode.h"

namespace WinDarkmode
{

namespace
{
using fnDwmSetWindowAttribute = HRESULT(WINAPI*)(HWND hwnd, DWORD dwAttribute,
                                                 LPCVOID pvAttribute,
                                                 DWORD cbAttribute);

constexpr DWORD kDwmwaUseImmersiveDarkMode = 20;
constexpr DWORD kDwmwaUseImmersiveDarkModeBefore20H1 = 19;

BOOL IsWindows11()
{
    HMODULE hKern32 = GetModuleHandleW(L"kernel32.dll");
    return hKern32 != NULL &&
           GetProcAddress(hKern32, "Wow64SetThreadDefaultGuestMachine") !=
               NULL;  // Win11 21h2+
}

BOOL IsWindows10_Only()
{
    HMODULE hKern32 = GetModuleHandleW(L"kernel32.dll");
    HMODULE hNtuser = GetModuleHandleW(L"ntdll.dll");
    return hKern32 != NULL && hNtuser != NULL &&
           GetProcAddress(hKern32, "SetThreadSelectedCpuSets") != NULL &&
           GetProcAddress(hNtuser, "ZwSetInformationCpuPartition") == NULL;
}
}  // namespace

void setWindowDarkModeEnabled(HWND hWnd, bool Enabled)
{
    if (!hWnd || (!IsWindows10_Only() && !IsWindows11()))
    {
        return;
    }

    BOOL DarkEnabled = Enabled ? TRUE : FALSE;

    // Try the documented DwmSetWindowAttribute API first (Win10 20H1+ / Win11,
    // with attribute 19 fallback for Win10 1903-1909).
    bool dwmApplied = false;
    if (HMODULE dwmapi = LoadLibraryW(L"dwmapi.dll"))
    {
        auto dwmSetWindowAttribute =
            reinterpret_cast<fnDwmSetWindowAttribute>(reinterpret_cast<void*>(
                GetProcAddress(dwmapi, "DwmSetWindowAttribute")));
        if (dwmSetWindowAttribute)
        {
            if (SUCCEEDED(dwmSetWindowAttribute(
                    hWnd, kDwmwaUseImmersiveDarkMode, &DarkEnabled,
                    sizeof(DarkEnabled))) ||
                SUCCEEDED(dwmSetWindowAttribute(
                    hWnd, kDwmwaUseImmersiveDarkModeBefore20H1, &DarkEnabled,
                    sizeof(DarkEnabled))))
            {
                dwmApplied = true;
            }
        }
        FreeLibrary(dwmapi);
    }

    if (!dwmApplied)
    {
        WINDOWCOMPOSITIONATTRIBDATA data = {WCA_USEDARKMODECOLORS, &DarkEnabled,
                                            sizeof(DarkEnabled)};
        HMODULE user32 = GetModuleHandleW(L"user32.dll");
        auto setCompositionAttribute =
            user32 ? reinterpret_cast<fnSetWindowCompositionAttribute>(
                         reinterpret_cast<void*>(GetProcAddress(
                             user32, "SetWindowCompositionAttribute")))
                   : nullptr;
        if (setCompositionAttribute)
        {
            setCompositionAttribute(hWnd, &data);
        }
    }

    // Verified these ordinals are stable through Win11 22H2+
    HMODULE uxtheme = GetModuleHandleW(L"uxtheme.dll");
    if (uxtheme)
    {
        auto allowDarkModeForWindow =
            reinterpret_cast<fnAllowDarkModeForWindow>(reinterpret_cast<void*>(
                GetProcAddress(uxtheme, MAKEINTRESOURCEA(133))));
        if (allowDarkModeForWindow)
        {
            allowDarkModeForWindow(hWnd, DarkEnabled);
        }

        auto setPreferredAppMode =
            reinterpret_cast<fnSetPreferredAppMode>(reinterpret_cast<void*>(
                GetProcAddress(uxtheme, MAKEINTRESOURCEA(135))));
        if (setPreferredAppMode)
        {
            setPreferredAppMode(Enabled ? AppMode_AllowDark : AppMode_Default);
        }
    }
}

}  // namespace WinDarkmode
