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

#include <initializer_list>
#include <optional>
#include <span>
#include <string>
#include <string_view>

#include "Types.h"

namespace Installer
{

struct UITheme
{
    bool m_dark = false;
    COLORREF m_window_bg = RGB(243, 243, 243);
    COLORREF m_header_bg = RGB(255, 255, 255);
    COLORREF m_input_bg = RGB(255, 255, 255);
    COLORREF m_text = RGB(24, 24, 24);
    COLORREF m_muted_text = RGB(96, 96, 96);
    COLORREF m_accent_text = RGB(16, 110, 190);
    COLORREF m_warning_text = RGB(157, 93, 0);
    COLORREF m_error_text = RGB(196, 43, 28);
    COLORREF m_success_text = RGB(15, 123, 15);
    COLORREF m_divider = RGB(220, 220, 220);

    HBRUSH m_window_brush = nullptr;
    HBRUSH m_header_brush = nullptr;
    HBRUSH m_input_brush = nullptr;
    HBRUSH m_divider_brush = nullptr;

    UITheme() noexcept = default;
    ~UITheme() noexcept;

    UITheme(const UITheme&) = delete;
    UITheme& operator=(const UITheme&) = delete;

    void reset(bool dark) noexcept;
    void destroyBrushes() noexcept;
};

struct UIFonts
{
    HFONT m_body = nullptr;
    HFONT m_title = nullptr;
    HFONT m_section = nullptr;
    HFONT m_small = nullptr;

    UIFonts() noexcept = default;
    ~UIFonts() noexcept;

    UIFonts(const UIFonts&) = delete;
    UIFonts& operator=(const UIFonts&) = delete;

    UIFonts(UIFonts&& other) noexcept;
    UIFonts& operator=(UIFonts&& other) noexcept;

    // Creates new DPI-scaled fonts, swaps them into *this, and returns the
    // previous font handles so callers can keep them alive until every child
    // control has received its new WM_SETFONT.
    [[nodiscard]] UIFonts recreate(UINT dpi) noexcept;
    void destroy() noexcept;
};

struct WizardChrome
{
    HINSTANCE m_instance = nullptr;
    HWND m_hwnd = nullptr;
    UINT m_dpi = 96;
    UITheme m_theme;
    UIFonts m_fonts;
    HICON m_header_icon = nullptr;
    HICON m_big_icon = nullptr;
    HICON m_small_icon = nullptr;
    UINT m_banner_res_id = 0;
    HBITMAP m_banner_bitmap = nullptr;
    int m_banner_width = 0;
    int m_banner_height = 0;

    WizardChrome() noexcept = default;
    ~WizardChrome() noexcept;

    WizardChrome(const WizardChrome&) = delete;
    WizardChrome& operator=(const WizardChrome&) = delete;

    void reloadHeaderIcon() noexcept;
    void reloadBannerBitmap(int width, int height) noexcept;
};

struct ProgressMessage
{
    std::wstring m_status;
    int m_percent = 0;
};

using WizardDpiRefreshFn = void (*)(void* ctx) noexcept;

struct WizardWindowSpec
{
    HINSTANCE m_instance = nullptr;
    int m_show_cmd = SW_SHOWNORMAL;
    std::wstring m_class_name;
    std::wstring m_title;
    WNDPROC m_wnd_proc = nullptr;
    WizardChrome* m_chrome = nullptr;
    void* m_create_param = nullptr;
    WizardDpiRefreshFn m_on_dpi_changed = nullptr;
    int m_client_width = 500;
    int m_client_height = 360;
};

void initCommonControls() noexcept;
void adjustWindowRectForDpi(RECT& rc, DWORD style, DWORD exstyle,
                            UINT dpi) noexcept;
[[nodiscard]] UINT getWindowDpi(HWND hwnd) noexcept;
[[nodiscard]] int scaleDpi(int px, UINT dpi) noexcept;

[[nodiscard]] HICON loadAppIcon(HINSTANCE inst, int size) noexcept;
[[nodiscard]] HBITMAP loadResourceImageBitmap(HINSTANCE inst, UINT resid,
                                              int width, int height) noexcept;
[[nodiscard]] HWND createChildControl(HWND parent, HINSTANCE inst, LPCWSTR cls,
                                      LPCWSTR text, DWORD style, int id = 0,
                                      DWORD exstyle = 0) noexcept;
void showControl(HWND ctrl, bool visible) noexcept;
void showControls(std::span<const HWND> ctrls, bool visible) noexcept;
void safeEnableControl(HWND ctrl, bool enable,
                       HWND fallback_focus = nullptr) noexcept;
void bindFocusLabel(HWND button, HWND label) noexcept;
void setChecked(HWND btn, bool checked) noexcept;
[[nodiscard]] bool isChecked(HWND btn) noexcept;
void moveControl(HWND ctrl, int x, int y, int w, int h, UINT dpi) noexcept;
void setButtonShield(HWND button, bool show) noexcept;
void setWindowFont(HWND ctrl, HFONT font) noexcept;
void setControlsFont(std::span<const HWND> ctrls, HFONT font) noexcept;
void applyControlsTheme(std::span<const HWND> ctrls, bool dark) noexcept;
[[nodiscard]] bool isThemeSettingChange(LPARAM lparam) noexcept;
void paintWizardBackground(HWND hwnd, const WizardChrome& chrome,
                           int headerheight, int footertop,
                           int sidebarwidth = 0) noexcept;
void postProgressMessage(HWND hwnd, UINT msg, std::wstring_view status,
                         int percent);
[[nodiscard]] int runWizardWindow(const WizardWindowSpec& spec);
void showErrorBox(HWND owner, std::wstring_view text) noexcept;
[[nodiscard]] std::wstring getWindowTextString(HWND hwnd);
void centerWindowOnWorkArea(HWND hwnd) noexcept;

[[nodiscard]] std::wstring loadString(UINT id);
[[nodiscard]] std::wstring formatString(
    UINT id, std::initializer_list<std::wstring_view> args);

[[nodiscard]] Result<std::optional<std::wstring>> pickFolderDialog(
    HWND owner, std::wstring_view initialdir);

[[nodiscard]] Result<std::optional<int>> relaunchElevatedAndWait(
    std::wstring_view exe, std::wstring_view args, HWND owner);

}  // namespace Installer
