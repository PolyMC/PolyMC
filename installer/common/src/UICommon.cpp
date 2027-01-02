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

#include "UICommon.h"

#include <commctrl.h>
#include <objbase.h>
#include <shellapi.h>
#include <shobjidl.h>
#include <wincodec.h>
#include <wrl/client.h>

#include <array>
#include <climits>
#include <stdint.h>
#include <cstring>
#include <cwchar>
#include <memory>
#include <utility>

#include <pmc/BitCast.h>
#include <pmc/WinDarkmode.h>
#include <pmc/WinHandle.h>

#include "Config.h"
#include "ResourceIds.h"
#include "WinUtil.h"

namespace Installer
{

namespace
{

using FnGetDpiForWindow = UINT(WINAPI*)(HWND hwnd);
using FnAdjustWindowRectExForDpi = BOOL(WINAPI*)(LPRECT rect, DWORD style,
                                                 BOOL menu, DWORD exstyle,
                                                 UINT dpi);
using FnLoadIconWithScaleDown = HRESULT(WINAPI*)(HINSTANCE inst, LPCWSTR name,
                                                 int cx, int cy, HICON* out);

[[nodiscard]] HFONT createScaledFont(UINT dpi, int pointsize,
                                     int weight) noexcept
{
    LOGFONTW lf{};
    NONCLIENTMETRICSW ncm{};
    ncm.cbSize = sizeof(ncm);
    if (SystemParametersInfoW(SPI_GETNONCLIENTMETRICS, sizeof(ncm), &ncm, 0) &&
        ncm.lfMessageFont.lfFaceName[0] != L'\0')
    {
        lf = ncm.lfMessageFont;
    }
    else
    {
        const wchar_t* face = L"Segoe UI";
        std::memcpy(lf.lfFaceName, face,
                    (std::wcslen(face) + 1) * sizeof(wchar_t));
    }
    lf.lfHeight = -MulDiv(pointsize, static_cast<int>(dpi), 72);
    lf.lfWeight = weight;
    lf.lfItalic = FALSE;
    lf.lfUnderline = FALSE;
    lf.lfStrikeOut = FALSE;
    lf.lfCharSet = DEFAULT_CHARSET;
    lf.lfQuality = CLEARTYPE_QUALITY;
    return CreateFontIndirectW(&lf);
}

constexpr UINT_PTR k_focus_btn_subclass_id = 1;
constexpr UINT_PTR k_focus_lbl_subclass_id = 2;

LRESULT CALLBACK focusButtonSubclassProc(HWND hwnd, UINT msg, WPARAM wparam,
                                         LPARAM lparam, UINT_PTR subid,
                                         DWORD_PTR refdata)
{
    HWND label = pmc::bitCast<HWND>(refdata);
    if (msg == WM_NCDESTROY)
    {
        RemoveWindowSubclass(hwnd, focusButtonSubclassProc, subid);
    }
    else if ((msg == WM_SETFOCUS || msg == WM_KILLFOCUS ||
              msg == WM_UPDATEUISTATE) &&
             label != nullptr && IsWindow(label))
    {
        InvalidateRect(label, nullptr, TRUE);
    }
    return DefSubclassProc(hwnd, msg, wparam, lparam);
}

LRESULT CALLBACK focusLabelSubclassProc(HWND hwnd, UINT msg, WPARAM wparam,
                                        LPARAM lparam, UINT_PTR subid,
                                        DWORD_PTR refdata)
{
    HWND button = pmc::bitCast<HWND>(refdata);
    if (msg == WM_NCDESTROY)
    {
        RemoveWindowSubclass(hwnd, focusLabelSubclassProc, subid);
        return DefSubclassProc(hwnd, msg, wparam, lparam);
    }
    if (msg == WM_PAINT)
    {
        const LRESULT lr = DefSubclassProc(hwnd, msg, wparam, lparam);
        if (button != nullptr && GetFocus() == button)
        {
            HWND parent = GetParent(hwnd);
            const LRESULT ui_state =
                parent != nullptr
                    ? SendMessageW(parent, WM_QUERYUISTATE, 0, 0)
                    : 0;
            if ((ui_state & UISF_HIDEFOCUS) == 0)
            {
                HDC dc = GetDC(hwnd);
                if (dc != nullptr)
                {
                    RECT rc{};
                    GetClientRect(hwnd, &rc);
                    DrawFocusRect(dc, &rc);
                    ReleaseDC(hwnd, dc);
                }
            }
        }
        return lr;
    }
    return DefSubclassProc(hwnd, msg, wparam, lparam);
}

[[nodiscard]] bool loadStringFromLanguage(HMODULE mod, UINT id, LANGID lang,
                                          std::wstring& out)
{
    const UINT block = (id / 16u) + 1u;
    const UINT index = id % 16u;
    HRSRC res = FindResourceExW(mod, RT_STRING, MAKEINTRESOURCEW(block), lang);
    if (res == nullptr)
    {
        return false;
    }
    HGLOBAL loaded = LoadResource(mod, res);
    if (loaded == nullptr)
    {
        return false;
    }
    const DWORD byte_size = SizeofResource(mod, res);
    const auto* ptr = static_cast<const wchar_t*>(LockResource(loaded));
    if (ptr == nullptr || byte_size < sizeof(wchar_t))
    {
        return false;
    }
    const size_t total_chars = byte_size / sizeof(wchar_t);
    size_t pos = 0;
    for (UINT i = 0; i <= index; ++i)
    {
        if (pos >= total_chars)
        {
            return false;
        }
        const size_t len = static_cast<size_t>(ptr[pos++]);
        if (pos + len > total_chars)
        {
            return false;
        }
        if (i == index)
        {
            if (len == 0)
            {
                return false;
            }
            out.assign(ptr + pos, len);
            return true;
        }
        pos += len;
    }
    return false;
}

}  // namespace

UITheme::~UITheme() noexcept
{
    destroyBrushes();
}

void UITheme::destroyBrushes() noexcept
{
    const std::array<HBRUSH*, 4> brushes = {
        &m_window_brush,
        &m_header_brush,
        &m_input_brush,
        &m_divider_brush,
    };
    for (HBRUSH* brush : brushes)
    {
        if (*brush != nullptr)
        {
            DeleteObject(*brush);
            *brush = nullptr;
        }
    }
}

void UITheme::reset(bool dark) noexcept
{
    const bool high_contrast = pmc::isHighContrastEnabled();
    m_dark = !high_contrast && dark;
    if (high_contrast)
    {
        m_window_bg = GetSysColor(COLOR_WINDOW);
        m_header_bg = GetSysColor(COLOR_WINDOW);
        m_input_bg = GetSysColor(COLOR_WINDOW);
        m_text = GetSysColor(COLOR_WINDOWTEXT);
        m_muted_text = GetSysColor(COLOR_WINDOWTEXT);
        m_accent_text = GetSysColor(COLOR_HOTLIGHT);
        m_warning_text = GetSysColor(COLOR_WINDOWTEXT);
        m_error_text = GetSysColor(COLOR_WINDOWTEXT);
        m_success_text = GetSysColor(COLOR_WINDOWTEXT);
        m_divider = GetSysColor(COLOR_WINDOWFRAME);
    }
    else if (dark)
    {
        m_window_bg = RGB(32, 32, 32);
        m_header_bg = RGB(40, 40, 40);
        m_input_bg = RGB(45, 45, 45);
        m_text = RGB(240, 240, 240);
        m_muted_text = RGB(178, 178, 178);
        m_accent_text = RGB(118, 185, 255);
        m_warning_text = RGB(255, 198, 92);
        m_error_text = RGB(255, 130, 122);
        m_success_text = RGB(108, 203, 95);
        m_divider = RGB(62, 62, 62);
    }
    else
    {
        m_window_bg = RGB(243, 243, 243);
        m_header_bg = RGB(255, 255, 255);
        m_input_bg = RGB(255, 255, 255);
        m_text = RGB(24, 24, 24);
        m_muted_text = RGB(96, 96, 96);
        m_accent_text = RGB(0, 103, 192);
        m_warning_text = RGB(157, 93, 0);
        m_error_text = RGB(196, 43, 28);
        m_success_text = RGB(15, 123, 15);
        m_divider = RGB(222, 222, 222);
    }

    const std::array<HBRUSH, 4> old_brushes = {
        std::exchange(m_window_brush, CreateSolidBrush(m_window_bg)),
        std::exchange(m_header_brush, CreateSolidBrush(m_header_bg)),
        std::exchange(m_input_brush, CreateSolidBrush(m_input_bg)),
        std::exchange(m_divider_brush, CreateSolidBrush(m_divider)),
    };
    for (HBRUSH old : old_brushes)
    {
        if (old != nullptr)
        {
            DeleteObject(old);
        }
    }
}

UIFonts::~UIFonts() noexcept
{
    destroy();
}

UIFonts::UIFonts(UIFonts&& other) noexcept
    : m_body(std::exchange(other.m_body, nullptr)),
      m_title(std::exchange(other.m_title, nullptr)),
      m_section(std::exchange(other.m_section, nullptr)),
      m_small(std::exchange(other.m_small, nullptr))
{
}

UIFonts& UIFonts::operator=(UIFonts&& other) noexcept
{
    if (this != &other)
    {
        destroy();
        m_body = std::exchange(other.m_body, nullptr);
        m_title = std::exchange(other.m_title, nullptr);
        m_section = std::exchange(other.m_section, nullptr);
        m_small = std::exchange(other.m_small, nullptr);
    }
    return *this;
}

void UIFonts::destroy() noexcept
{
    const std::array<HFONT*, 4> fonts = {
        &m_body,
        &m_title,
        &m_section,
        &m_small,
    };
    for (HFONT* font : fonts)
    {
        if (*font != nullptr)
        {
            DeleteObject(*font);
            *font = nullptr;
        }
    }
}

UIFonts UIFonts::recreate(UINT dpi) noexcept
{
    UIFonts next;
    next.m_body = createScaledFont(dpi, 9, FW_NORMAL);
    next.m_title = createScaledFont(dpi, 13, FW_SEMIBOLD);
    next.m_section = createScaledFont(dpi, 9, FW_SEMIBOLD);
    next.m_small = createScaledFont(dpi, 8, FW_NORMAL);

    UIFonts prev(std::move(*this));
    *this = std::move(next);
    return prev;
}

WizardChrome::~WizardChrome() noexcept
{
    const std::array<HICON*, 3> icons = {
        &m_header_icon,
        &m_big_icon,
        &m_small_icon,
    };
    for (HICON* icon : icons)
    {
        if (*icon != nullptr)
        {
            DestroyIcon(*icon);
            *icon = nullptr;
        }
    }
    if (m_banner_bitmap != nullptr)
    {
        DeleteObject(m_banner_bitmap);
        m_banner_bitmap = nullptr;
    }
}

void WizardChrome::reloadHeaderIcon() noexcept
{
    HICON next = loadAppIcon(m_instance, scaleDpi(40, m_dpi));
    HICON prev = std::exchange(m_header_icon, next);
    if (prev != nullptr)
    {
        DestroyIcon(prev);
    }
}

void WizardChrome::reloadBannerBitmap(int width, int height) noexcept
{
    if (m_banner_res_id == 0 || width <= 0 || height <= 0)
    {
        return;
    }
    if (m_banner_bitmap != nullptr && m_banner_width == width &&
        m_banner_height == height)
    {
        return;
    }
    HBITMAP next =
        loadResourceImageBitmap(m_instance, m_banner_res_id, width, height);
    if (next == nullptr)
    {
        return;
    }
    HBITMAP prev = std::exchange(m_banner_bitmap, next);
    if (prev != nullptr)
    {
        DeleteObject(prev);
    }
    m_banner_width = width;
    m_banner_height = height;
}

void initCommonControls() noexcept
{
    INITCOMMONCONTROLSEX icc{};
    icc.dwSize = sizeof(icc);
    icc.dwICC = ICC_STANDARD_CLASSES | ICC_PROGRESS_CLASS;
    InitCommonControlsEx(&icc);
}

void adjustWindowRectForDpi(RECT& rc, DWORD style, DWORD exstyle,
                            UINT dpi) noexcept
{
    const HMODULE user32 = GetModuleHandleW(L"user32.dll");
    const auto adjust_dpi = pmc::loadProc<FnAdjustWindowRectExForDpi>(
        user32, "AdjustWindowRectExForDpi");
    if (adjust_dpi != nullptr && dpi > 0 &&
        adjust_dpi(&rc, style, FALSE, exstyle, dpi))
    {
        return;
    }
    AdjustWindowRectEx(&rc, style, FALSE, exstyle);
}

UINT getWindowDpi(HWND hwnd) noexcept
{
    const HMODULE user32 = GetModuleHandleW(L"user32.dll");
    auto get_dpi = pmc::loadProc<FnGetDpiForWindow>(user32, "GetDpiForWindow");
    if (get_dpi != nullptr && hwnd != nullptr)
    {
        const UINT dpi = get_dpi(hwnd);
        if (dpi != 0)
        {
            return dpi;
        }
    }

    HDC dc = GetDC(hwnd);
    if (dc != nullptr)
    {
        const int dpi = GetDeviceCaps(dc, LOGPIXELSX);
        ReleaseDC(hwnd, dc);
        if (dpi > 0)
        {
            return static_cast<UINT>(dpi);
        }
    }
    return 96;
}

int scaleDpi(int px, UINT dpi) noexcept
{
    return MulDiv(px, static_cast<int>(dpi), 96);
}

HICON loadAppIcon(HINSTANCE inst, int size) noexcept
{
    const LPCWSTR res =
        pmc::bitCast<LPCWSTR>(static_cast<uintptr_t>(IDI_APP_ICON));
    if (HMODULE comctl = GetModuleHandleW(L"comctl32.dll"))
    {
        auto load_scaled = pmc::loadProc<FnLoadIconWithScaleDown>(
            comctl, "LoadIconWithScaleDown");
        if (load_scaled != nullptr)
        {
            HICON icon = nullptr;
            if (SUCCEEDED(load_scaled(inst, res, size, size, &icon)) &&
                icon != nullptr)
            {
                return icon;
            }
        }
    }
    HANDLE raw = LoadImageW(inst, res, IMAGE_ICON, size, size, LR_DEFAULTCOLOR);
    return static_cast<HICON>(raw);
}

HBITMAP loadResourceImageBitmap(HINSTANCE inst, UINT resid, int width,
                                int height) noexcept
{
    if (inst == nullptr || resid == 0 || width <= 0 || height <= 0)
    {
        return nullptr;
    }

    const LPCWSTR res_name =
        pmc::bitCast<LPCWSTR>(static_cast<uintptr_t>(resid));
    HRSRC res_info = FindResourceW(inst, res_name, RT_RCDATA);
    if (res_info == nullptr)
    {
        return nullptr;
    }
    const DWORD res_size = SizeofResource(inst, res_info);
    if (res_size == 0)
    {
        return nullptr;
    }
    HGLOBAL res_data = LoadResource(inst, res_info);
    if (res_data == nullptr)
    {
        return nullptr;
    }
    void* raw_bytes = LockResource(res_data);
    if (raw_bytes == nullptr)
    {
        return nullptr;
    }

    Microsoft::WRL::ComPtr<IWICImagingFactory> factory;
    HRESULT hr =
        CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER,
                         IID_IWICImagingFactory, &factory);
    if (FAILED(hr) || !factory)
    {
        return nullptr;
    }

    Microsoft::WRL::ComPtr<IWICStream> stream;
    hr = factory->CreateStream(&stream);
    if (FAILED(hr) || !stream)
    {
        return nullptr;
    }
    hr = stream->InitializeFromMemory(static_cast<BYTE*>(raw_bytes), res_size);
    if (FAILED(hr))
    {
        return nullptr;
    }

    Microsoft::WRL::ComPtr<IWICBitmapDecoder> decoder;
    hr = factory->CreateDecoderFromStream(
        stream.Get(), nullptr, WICDecodeMetadataCacheOnDemand, &decoder);
    if (FAILED(hr) || !decoder)
    {
        return nullptr;
    }

    Microsoft::WRL::ComPtr<IWICBitmapFrameDecode> frame;
    hr = decoder->GetFrame(0, &frame);
    if (FAILED(hr) || !frame)
    {
        return nullptr;
    }

    UINT src_w = 0;
    UINT src_h = 0;
    if (FAILED(frame->GetSize(&src_w, &src_h)) || src_w == 0 || src_h == 0)
    {
        return nullptr;
    }

    Microsoft::WRL::ComPtr<IWICBitmapSource> source = frame;

    // Aspect-fill center crop so fractional DPI rounding never stretches the
    // banner.
    const uint64_t lhs =
        static_cast<uint64_t>(src_w) * static_cast<uint64_t>(height);
    const uint64_t rhs =
        static_cast<uint64_t>(src_h) * static_cast<uint64_t>(width);
    if (lhs != rhs)
    {
        WICRect crop{};
        if (lhs > rhs)
        {
            const UINT crop_w = static_cast<UINT>(
                rhs / static_cast<uint64_t>(height));
            crop.Width = crop_w > 0 ? static_cast<INT>(crop_w) : 1;
            crop.Height = static_cast<INT>(src_h);
            crop.X = static_cast<INT>((src_w - static_cast<UINT>(crop.Width)) /
                                      2u);
            crop.Y = 0;
        }
        else
        {
            const UINT crop_h = static_cast<UINT>(
                lhs / static_cast<uint64_t>(width));
            crop.Width = static_cast<INT>(src_w);
            crop.Height = crop_h > 0 ? static_cast<INT>(crop_h) : 1;
            crop.X = 0;
            crop.Y = static_cast<INT>((src_h - static_cast<UINT>(crop.Height)) /
                                      2u);
        }

        Microsoft::WRL::ComPtr<IWICBitmapClipper> clipper;
        if (SUCCEEDED(factory->CreateBitmapClipper(&clipper)) && clipper &&
            SUCCEEDED(clipper->Initialize(source.Get(), &crop)))
        {
            source = clipper;
        }
    }

    Microsoft::WRL::ComPtr<IWICBitmapScaler> scaler;
    hr = factory->CreateBitmapScaler(&scaler);
    if (FAILED(hr) || !scaler)
    {
        return nullptr;
    }
    hr = scaler->Initialize(source.Get(), static_cast<UINT>(width),
                            static_cast<UINT>(height),
                            WICBitmapInterpolationModeFant);
    if (FAILED(hr))
    {
        return nullptr;
    }

    Microsoft::WRL::ComPtr<IWICFormatConverter> converter;
    hr = factory->CreateFormatConverter(&converter);
    if (FAILED(hr) || !converter)
    {
        return nullptr;
    }
    hr = converter->Initialize(scaler.Get(), GUID_WICPixelFormat32bppBGR,
                               WICBitmapDitherTypeNone, nullptr, 0.0,
                               WICBitmapPaletteTypeCustom);
    if (FAILED(hr))
    {
        return nullptr;
    }

    const uint64_t stride64 = static_cast<uint64_t>(width) * 4u;
    const uint64_t total64 = stride64 * static_cast<uint64_t>(height);
    if (stride64 > static_cast<uint64_t>(UINT_MAX) ||
        total64 > static_cast<uint64_t>(UINT_MAX))
    {
        return nullptr;
    }

    BITMAPINFO bmi{};
    bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bmi.bmiHeader.biWidth = width;
    bmi.bmiHeader.biHeight = -height;
    bmi.bmiHeader.biPlanes = 1;
    bmi.bmiHeader.biBitCount = 32;
    bmi.bmiHeader.biCompression = BI_RGB;

    void* dib_bits = nullptr;
    HBITMAP bmp =
        CreateDIBSection(nullptr, &bmi, DIB_RGB_COLORS, &dib_bits, nullptr, 0);
    if (bmp == nullptr || dib_bits == nullptr)
    {
        if (bmp != nullptr)
        {
            DeleteObject(bmp);
        }
        return nullptr;
    }

    WICRect copy_rc = {0, 0, width, height};
    hr = converter->CopyPixels(&copy_rc, static_cast<UINT>(stride64),
                               static_cast<UINT>(total64),
                               static_cast<BYTE*>(dib_bits));
    if (FAILED(hr))
    {
        DeleteObject(bmp);
        return nullptr;
    }
    return bmp;
}

HWND createChildControl(HWND parent, HINSTANCE inst, LPCWSTR cls, LPCWSTR text,
                        DWORD style, int id, DWORD exstyle) noexcept
{
    return CreateWindowExW(
        exstyle, cls, text, WS_CHILD | style, 0, 0, 10, 10, parent,
        pmc::bitCast<HMENU>(static_cast<intptr_t>(id)), inst, nullptr);
}

void showControl(HWND ctrl, bool visible) noexcept
{
    if (ctrl != nullptr)
    {
        ShowWindow(ctrl, visible ? SW_SHOW : SW_HIDE);
    }
}

void showControls(std::span<const HWND> ctrls, bool visible) noexcept
{
    for (HWND ctrl : ctrls)
    {
        showControl(ctrl, visible);
    }
}

void setChecked(HWND btn, bool checked) noexcept
{
    if (btn != nullptr)
    {
        SendMessageW(btn, BM_SETCHECK, checked ? BST_CHECKED : BST_UNCHECKED, 0);
    }
}

bool isChecked(HWND btn) noexcept
{
    return btn != nullptr && SendMessageW(btn, BM_GETCHECK, 0, 0) == BST_CHECKED;
}

void moveControl(HWND ctrl, int x, int y, int w, int h, UINT dpi) noexcept
{
    if (ctrl != nullptr)
    {
        MoveWindow(ctrl, scaleDpi(x, dpi), scaleDpi(y, dpi), scaleDpi(w, dpi),
                   scaleDpi(h, dpi), TRUE);
    }
}

void setButtonShield(HWND button, bool show) noexcept
{
    if (button != nullptr)
    {
        SendMessageW(button, BCM_SETSHIELD, 0, show ? TRUE : FALSE);
    }
}

void setWindowFont(HWND ctrl, HFONT font) noexcept
{
    if (ctrl != nullptr && font != nullptr)
    {
        SendMessageW(ctrl, WM_SETFONT, pmc::bitCast<WPARAM>(font), TRUE);
    }
}

void setControlsFont(std::span<const HWND> ctrls, HFONT font) noexcept
{
    for (HWND ctrl : ctrls)
    {
        setWindowFont(ctrl, font);
    }
}

void applyControlsTheme(std::span<const HWND> ctrls, bool dark) noexcept
{
    for (HWND ctrl : ctrls)
    {
        pmc::applyControlTheme(ctrl, dark);
    }
}

void safeEnableControl(HWND ctrl, bool enable, HWND fallback_focus) noexcept
{
    if (ctrl == nullptr)
    {
        return;
    }
    if (!enable && GetFocus() == ctrl)
    {
        HWND next = fallback_focus;
        if (next == nullptr || next == ctrl || !IsWindowVisible(next) ||
            !IsWindowEnabled(next))
        {
            HWND parent = GetParent(ctrl);
            if (parent != nullptr)
            {
                next = GetNextDlgTabItem(parent, ctrl, FALSE);
            }
        }
        if (next != nullptr && next != ctrl && IsWindowVisible(next) &&
            IsWindowEnabled(next))
        {
            SetFocus(next);
        }
    }
    EnableWindow(ctrl, enable ? TRUE : FALSE);
}

void bindFocusLabel(HWND button, HWND label) noexcept
{
    if (button == nullptr || label == nullptr)
    {
        return;
    }
    (void)SetWindowSubclass(button, focusButtonSubclassProc,
                            k_focus_btn_subclass_id,
                            pmc::bitCast<DWORD_PTR>(label));
    (void)SetWindowSubclass(label, focusLabelSubclassProc,
                            k_focus_lbl_subclass_id,
                            pmc::bitCast<DWORD_PTR>(button));
}

bool isThemeSettingChange(LPARAM lparam) noexcept
{
    if (lparam == 0)
    {
        return true;
    }
    const auto* section = pmc::bitCast<const wchar_t*>(lparam);
    return equalsIgnoreCase(section, L"ImmersiveColorSet") ||
           equalsIgnoreCase(section, L"WindowMetrics");
}

void paintWizardBackground(HWND hwnd, const WizardChrome& chrome,
                           int headerheight, int footertop,
                           int sidebarwidth) noexcept
{
    PAINTSTRUCT ps{};
    HDC screen_dc = BeginPaint(hwnd, &ps);
    if (screen_dc != nullptr)
    {
        RECT client{};
        GetClientRect(hwnd, &client);
        const int cw = client.right - client.left;
        const int ch = client.bottom - client.top;

        HDC dc = screen_dc;
        HDC back_dc = nullptr;
        HBITMAP back_bmp = nullptr;
        HGDIOBJ prev_back_bmp = nullptr;
        if (cw > 0 && ch > 0)
        {
            back_dc = CreateCompatibleDC(screen_dc);
            if (back_dc != nullptr)
            {
                back_bmp = CreateCompatibleBitmap(screen_dc, cw, ch);
                if (back_bmp != nullptr)
                {
                    prev_back_bmp = SelectObject(back_dc, back_bmp);
                    dc = back_dc;
                }
            }
        }

        const int hdr_h = scaleDpi(headerheight, chrome.m_dpi);
        const int ftr_y = scaleDpi(footertop, chrome.m_dpi);
        const int side_w =
            sidebarwidth > 0 ? scaleDpi(sidebarwidth, chrome.m_dpi) : 0;
        const int content_x = side_w > 0 ? side_w + 1 : 0;

        if (side_w > 0)
        {
            bool painted_banner = false;
            if (chrome.m_banner_bitmap != nullptr &&
                chrome.m_banner_width > 0 && chrome.m_banner_height > 0)
            {
                HDC mem_dc = CreateCompatibleDC(dc);
                if (mem_dc != nullptr)
                {
                    HGDIOBJ prev = SelectObject(mem_dc, chrome.m_banner_bitmap);
                    if (chrome.m_banner_width == side_w &&
                        chrome.m_banner_height == client.bottom)
                    {
                        BitBlt(dc, 0, 0, side_w, client.bottom, mem_dc, 0, 0,
                               SRCCOPY);
                    }
                    else
                    {
                        SetStretchBltMode(dc, HALFTONE);
                        StretchBlt(dc, 0, 0, side_w, client.bottom, mem_dc, 0,
                                   0, chrome.m_banner_width,
                                   chrome.m_banner_height, SRCCOPY);
                    }
                    SelectObject(mem_dc, prev);
                    DeleteDC(mem_dc);
                    painted_banner = true;
                }
            }
            if (!painted_banner)
            {
                RECT side_rc = {0, 0, side_w, client.bottom};
                FillRect(dc, &side_rc, chrome.m_theme.m_header_brush);
            }
            if (chrome.m_theme.m_divider_brush != nullptr)
            {
                RECT vdiv = {side_w, 0, side_w + 1, client.bottom};
                FillRect(dc, &vdiv, chrome.m_theme.m_divider_brush);
            }
        }

        RECT hdr_rc = {content_x, 0, client.right, hdr_h};
        FillRect(dc, &hdr_rc, chrome.m_theme.m_header_brush);

        RECT body_rc = {content_x, hdr_h, client.right, client.bottom};
        FillRect(dc, &body_rc, chrome.m_theme.m_window_brush);

        if (chrome.m_theme.m_divider_brush != nullptr)
        {
            RECT div1 = {content_x, hdr_h, client.right, hdr_h + 1};
            RECT div2 = {content_x, ftr_y, client.right, ftr_y + 1};
            FillRect(dc, &div1, chrome.m_theme.m_divider_brush);
            FillRect(dc, &div2, chrome.m_theme.m_divider_brush);
        }

        if (chrome.m_header_icon != nullptr)
        {
            const int icon_sz = scaleDpi(40, chrome.m_dpi);
            DrawIconEx(dc, scaleDpi(sidebarwidth + 20, chrome.m_dpi),
                       scaleDpi(16, chrome.m_dpi), chrome.m_header_icon,
                       icon_sz, icon_sz, 0, nullptr, DI_NORMAL);
        }

        if (back_dc != nullptr && back_bmp != nullptr)
        {
            BitBlt(screen_dc, ps.rcPaint.left, ps.rcPaint.top,
                   ps.rcPaint.right - ps.rcPaint.left,
                   ps.rcPaint.bottom - ps.rcPaint.top, back_dc,
                   ps.rcPaint.left, ps.rcPaint.top, SRCCOPY);
            SelectObject(back_dc, prev_back_bmp);
        }
        if (back_bmp != nullptr)
        {
            DeleteObject(back_bmp);
        }
        if (back_dc != nullptr)
        {
            DeleteDC(back_dc);
        }
    }
    EndPaint(hwnd, &ps);
}

void postProgressMessage(HWND hwnd, UINT msg, std::wstring_view status,
                         int percent)
{
    auto payload = std::make_unique<ProgressMessage>();
    payload->m_status = std::wstring(status);
    payload->m_percent = percent;
    if (PostMessageW(hwnd, msg, 0, pmc::bitCast<LPARAM>(payload.get())))
    {
        (void)payload.release();
    }
}

int runWizardWindow(const WizardWindowSpec& spec)
{
    if (spec.m_chrome == nullptr || spec.m_wnd_proc == nullptr)
    {
        return 1;
    }

    WizardChrome& chrome = *spec.m_chrome;
    chrome.m_instance = spec.m_instance;

    const int big_icon_sz = GetSystemMetrics(SM_CXICON);
    const int small_icon_sz = GetSystemMetrics(SM_CXSMICON);
    chrome.m_big_icon =
        loadAppIcon(spec.m_instance, big_icon_sz > 0 ? big_icon_sz : 32);
    chrome.m_small_icon =
        loadAppIcon(spec.m_instance, small_icon_sz > 0 ? small_icon_sz : 16);

    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.style = CS_HREDRAW | CS_VREDRAW;
    wc.lpfnWndProc = spec.m_wnd_proc;
    wc.hInstance = spec.m_instance;
    wc.hIcon = chrome.m_big_icon;
    wc.hIconSm = chrome.m_small_icon;
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.lpszClassName = spec.m_class_name.c_str();
    if (RegisterClassExW(&wc) == 0)
    {
        return 1;
    }

    const UINT init_dpi = getWindowDpi(nullptr);
    const DWORD style = WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU |
                        WS_MINIMIZEBOX | WS_CLIPCHILDREN;
    RECT rc = {0, 0, scaleDpi(spec.m_client_width, init_dpi),
               scaleDpi(spec.m_client_height, init_dpi)};
    adjustWindowRectForDpi(rc, style, 0, init_dpi);

    HWND hwnd = CreateWindowExW(
        0, spec.m_class_name.c_str(), spec.m_title.c_str(), style,
        CW_USEDEFAULT, CW_USEDEFAULT, rc.right - rc.left, rc.bottom - rc.top,
        nullptr, nullptr, spec.m_instance, spec.m_create_param);
    if (hwnd == nullptr)
    {
        UnregisterClassW(spec.m_class_name.c_str(), spec.m_instance);
        return 1;
    }

    // Re-adjust exact client size for the actual monitor DPI.
    const UINT actual_dpi = getWindowDpi(hwnd);
    if (actual_dpi != init_dpi)
    {
        chrome.m_dpi = actual_dpi;
        RECT adj = {0, 0, scaleDpi(spec.m_client_width, actual_dpi),
                    scaleDpi(spec.m_client_height, actual_dpi)};
        adjustWindowRectForDpi(adj, style, 0, actual_dpi);
        SetWindowPos(hwnd, nullptr, 0, 0, adj.right - adj.left,
                     adj.bottom - adj.top,
                     SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
        if (spec.m_on_dpi_changed != nullptr)
        {
            spec.m_on_dpi_changed(spec.m_create_param);
        }
    }

    centerWindowOnWorkArea(hwnd);
    ShowWindow(hwnd, spec.m_show_cmd);
    UpdateWindow(hwnd);

    MSG msg{};
    while (GetMessageW(&msg, nullptr, 0, 0) > 0)
    {
        if (!IsDialogMessageW(hwnd, &msg))
        {
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
    }
    UnregisterClassW(spec.m_class_name.c_str(), spec.m_instance);
    return static_cast<int>(msg.wParam);
}

void showErrorBox(HWND owner, std::wstring_view text) noexcept
{
    const std::wstring wide(text);
    MessageBoxW(owner, wide.c_str(), InstallerConfig::k_app_name_z,
                MB_OK | MB_ICONERROR);
}

std::wstring getWindowTextString(HWND hwnd)
{
    if (hwnd == nullptr)
    {
        return {};
    }
    const int len = GetWindowTextLengthW(hwnd);
    if (len <= 0)
    {
        return {};
    }
    std::wstring text(static_cast<size_t>(len) + 1, L'\0');
    const int copied = GetWindowTextW(hwnd, text.data(), len + 1);
    if (copied < 0)
    {
        return {};
    }
    text.resize(static_cast<size_t>(copied));
    return text;
}

void centerWindowOnWorkArea(HWND hwnd) noexcept
{
    if (hwnd == nullptr)
    {
        return;
    }
    RECT rc{};
    if (!GetWindowRect(hwnd, &rc))
    {
        return;
    }
    HMONITOR mon = MonitorFromWindow(hwnd, MONITOR_DEFAULTTONEAREST);
    MONITORINFO mi{};
    mi.cbSize = sizeof(mi);
    if (!GetMonitorInfoW(mon, &mi))
    {
        return;
    }

    const int width = rc.right - rc.left;
    const int height = rc.bottom - rc.top;
    int x = mi.rcWork.left + ((mi.rcWork.right - mi.rcWork.left) - width) / 2;
    int y = mi.rcWork.top + ((mi.rcWork.bottom - mi.rcWork.top) - height) / 2;
    if (x + width > mi.rcWork.right)
    {
        x = mi.rcWork.right - width;
    }
    if (y + height > mi.rcWork.bottom)
    {
        y = mi.rcWork.bottom - height;
    }
    if (x < mi.rcWork.left)
    {
        x = mi.rcWork.left;
    }
    if (y < mi.rcWork.top)
    {
        y = mi.rcWork.top;
    }
    SetWindowPos(hwnd, nullptr, x, y, 0, 0,
                 SWP_NOZORDER | SWP_NOSIZE | SWP_NOACTIVATE);
}

std::wstring loadString(UINT id)
{
    HMODULE mod = GetModuleHandleW(nullptr);
    std::wstring out;
    const LANGID ui_lang = GetUserDefaultUILanguage();
    if (loadStringFromLanguage(mod, id, ui_lang, out))
    {
        return out;
    }
    const LANGID primary = MAKELANGID(PRIMARYLANGID(ui_lang), SUBLANG_DEFAULT);
    if (primary != ui_lang && loadStringFromLanguage(mod, id, primary, out))
    {
        return out;
    }
    const LANGID en_us = MAKELANGID(LANG_ENGLISH, SUBLANG_ENGLISH_US);
    if (loadStringFromLanguage(mod, id, en_us, out))
    {
        return out;
    }
    const wchar_t* raw = nullptr;
    const int len = LoadStringW(mod, id, pmc::bitCast<LPWSTR>(&raw), 0);
    if (len <= 0 || raw == nullptr)
    {
        return {};
    }
    return std::wstring(raw, static_cast<size_t>(len));
}

std::wstring formatString(UINT id, std::initializer_list<std::wstring_view> args)
{
    const std::wstring tmpl = loadString(id);
    std::wstring out;
    out.reserve(tmpl.size() + 32);

    for (size_t i = 0; i < tmpl.size(); ++i)
    {
        if (tmpl[i] == L'%' && i + 1 < tmpl.size())
        {
            const wchar_t next = tmpl[i + 1];
            if (next == L'%')
            {
                out.push_back(L'%');
                ++i;
                continue;
            }
            if (next >= L'1' && next <= L'9')
            {
                const size_t idx = static_cast<size_t>(next - L'1');
                if (idx < args.size())
                {
                    out.append(args.begin()[idx]);
                }
                ++i;
                continue;
            }
        }
        out.push_back(tmpl[i]);
    }
    return out;
}

Result<std::optional<std::wstring>> pickFolderDialog(
    HWND owner, std::wstring_view initialdir)
{
    Microsoft::WRL::ComPtr<IFileOpenDialog> dlg;
    HRESULT hr =
        CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER,
                         IID_IFileOpenDialog, &dlg);
    if (FAILED(hr) || !dlg)
    {
        return Unexpected(formatString(
            IDS_ERR_BROWSE_FAILED, {formatWin32Error(static_cast<DWORD>(hr))}));
    }

    DWORD opts = 0;
    if (SUCCEEDED(dlg->GetOptions(&opts)))
    {
        dlg->SetOptions(opts | FOS_PICKFOLDERS | FOS_FORCEFILESYSTEM |
                        FOS_PATHMUSTEXIST);
    }
    const std::wstring title = loadString(IDS_BROWSE_TITLE);
    dlg->SetTitle(title.empty() ? L"Select Installation Folder" : title.c_str());

    const std::wstring probe = findNearestExistingDirectory(initialdir);
    if (!probe.empty() && directoryExists(probe))
    {
        Microsoft::WRL::ComPtr<IShellItem> item;
        if (SUCCEEDED(SHCreateItemFromParsingName(probe.c_str(), nullptr,
                                                  IID_IShellItem, &item)) &&
            item)
        {
            dlg->SetFolder(item.Get());
        }
    }

    hr = dlg->Show(owner);
    if (hr == HRESULT_FROM_WIN32(ERROR_CANCELLED))
    {
        return std::optional<std::wstring>{};
    }
    if (FAILED(hr))
    {
        return Unexpected(L"Folder dialog failed: " +
                          formatWin32Error(static_cast<DWORD>(hr)));
    }

    Microsoft::WRL::ComPtr<IShellItem> result_item;
    hr = dlg->GetResult(&result_item);
    if (FAILED(hr) || !result_item)
    {
        return Unexpected(L"Failed to read selected folder: " +
                          formatWin32Error(static_cast<DWORD>(hr)));
    }

    PWSTR raw_path = nullptr;
    hr = result_item->GetDisplayName(SIGDN_FILESYSPATH, &raw_path);
    std::wstring chosen;
    if (SUCCEEDED(hr) && raw_path != nullptr)
    {
        chosen = normalizePath(raw_path);
    }
    CoTaskMemFree(raw_path);
    if (FAILED(hr) || chosen.empty())
    {
        return Unexpected(L"Failed to resolve selected folder path: " +
                          formatWin32Error(static_cast<DWORD>(hr)));
    }

    return std::optional<std::wstring>(std::move(chosen));
}

Result<std::optional<int>> relaunchElevatedAndWait(std::wstring_view exe,
                                                   std::wstring_view args,
                                                   HWND owner)
{
    const std::wstring exe_str(exe);
    const std::wstring args_str(args);
    const std::wstring sys_dir = getSystemDirectoryPath();

    SHELLEXECUTEINFOW sei{};
    sei.cbSize = sizeof(sei);
    sei.fMask = SEE_MASK_NOCLOSEPROCESS;
    sei.hwnd = owner;
    sei.lpVerb = L"runas";
    sei.lpFile = exe_str.c_str();
    sei.lpParameters = args_str.c_str();
    sei.lpDirectory = sys_dir.empty() ? nullptr : sys_dir.c_str();
    sei.nShow = SW_SHOWNORMAL;

    if (!ShellExecuteExW(&sei))
    {
        const DWORD err = GetLastError();
        if (err == ERROR_CANCELLED)
        {
            return std::optional<int>{};
        }
        return Unexpected(
            formatString(IDS_ERR_ELEVATE_FAILED, {formatWin32Error(err)}));
    }

    UniqueHandle child(sei.hProcess);
    if (owner != nullptr && IsWindow(owner))
    {
        ShowWindow(owner, SW_HIDE);
    }

    DWORD exit_code = 0;
    if (child)
    {
        HANDLE wait_handle = child.get();
        for (;;)
        {
            const DWORD res = MsgWaitForMultipleObjects(
                1, &wait_handle, FALSE, INFINITE, QS_ALLINPUT);
            if (res == WAIT_OBJECT_0)
            {
                break;
            }
            if (res == WAIT_OBJECT_0 + 1)
            {
                MSG msg{};
                while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE))
                {
                    TranslateMessage(&msg);
                    DispatchMessageW(&msg);
                }
            }
            else
            {
                break;
            }
        }
        if (!GetExitCodeProcess(child.get(), &exit_code))
        {
            exit_code = 1;
        }
    }
    return std::optional<int>(static_cast<int>(exit_code));
}

}  // namespace Installer
