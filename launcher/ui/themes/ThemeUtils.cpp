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

#include "ThemeUtils.h"
#include "MinMax.h"

#include <QGuiApplication>
#include <QStyleHints>
#include <QVariant>
#include <QWidget>
#include <QWindow>

#ifdef Q_OS_WIN
#include "BitCast.h"
#include <cstdint>
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#endif

#if QT_VERSION >= QT_VERSION_CHECK(6, 10, 0)
#include <QAccessibilityHints>
#endif

#include <algorithm>
#include <cmath>

namespace
{
double srgbToLinear(double channel)
{
    const double clamped = std::clamp(channel, 0.0, 1.0);
    if (clamped <= 0.04045)
    {
        return clamped / 12.92;
    }
    return std::pow((clamped + 0.055) / 1.055, 2.4);
}

double linearToSrgb(double channel)
{
    const double clamped = std::clamp(channel, 0.0, 1.0);
    if (clamped <= 0.0031308)
    {
        return 12.92 * clamped;
    }
    return 1.055 * std::pow(clamped, 1.0 / 2.4) - 0.055;
}

bool oklabToLinearRgb(const ThemeUtils::OklabColor& lab, double& red,
                      double& green, double& blue)
{
    const double l_c =
        lab.m_l + 0.3963377774 * lab.m_a + 0.2158037573 * lab.m_b;
    const double m_c =
        lab.m_l - 0.1055613458 * lab.m_a - 0.0638541728 * lab.m_b;
    const double s_c =
        lab.m_l - 0.0894841775 * lab.m_a - 1.2914855480 * lab.m_b;

    const double l = l_c * l_c * l_c;
    const double m = m_c * m_c * m_c;
    const double s = s_c * s_c * s_c;

    red = 4.0767416621 * l - 3.3077115913 * m + 0.2309699292 * s;
    green = -1.2684380046 * l + 2.6097574011 * m - 0.3413193965 * s;
    blue = -0.0041960863 * l - 0.7034186147 * m + 1.7076147010 * s;

    constexpr double eps = 1e-4;
    return red >= -eps && red <= 1.0 + eps && green >= -eps &&
           green <= 1.0 + eps && blue >= -eps && blue <= 1.0 + eps;
}

void setAccentRole(QPalette& palette, QPalette::ColorRole role,
                   const QColor& color, qreal fadeamount,
                   const QColor& fadecolor)
{
    palette.setColor(QPalette::Active, role, color);
    palette.setColor(QPalette::Inactive, role, color);
    if (fadecolor.isValid() && fadeamount > 0.0)
    {
        palette.setColor(QPalette::Disabled, role,
                         ThemeUtils::mixColors(color, fadecolor, fadeamount));
    }
    else
    {
        palette.setColor(QPalette::Disabled, role, color);
    }
}

void writeAccentRoles(QPalette& target, const QColor& accent,
                      const QColor& windowbg, const QColor& basebg,
                      qreal fadeamount, const QColor& fadecolor)
{
    const QColor effective_fade = fadecolor.isValid() ? fadecolor : windowbg;
    const QColor highlight_text = ThemeUtils::contrastingTextColor(accent);
    QColor link_color = ThemeUtils::ensureContrast(accent, basebg, 4.5);
    link_color = ThemeUtils::ensureContrast(link_color, windowbg, 4.5);

    setAccentRole(target, QPalette::Highlight, accent, fadeamount,
                  effective_fade);
#if QT_VERSION >= QT_VERSION_CHECK(6, 6, 0)
    setAccentRole(target, QPalette::Accent, accent, fadeamount, effective_fade);
#endif
    setAccentRole(target, QPalette::HighlightedText, highlight_text, fadeamount,
                  effective_fade);
    setAccentRole(target, QPalette::Link, link_color, fadeamount,
                  effective_fade);
}
}  // namespace

namespace ThemeUtils
{

QColor mixColors(const QColor& first, const QColor& second, qreal bias)
{
    if (std::isnan(bias) || bias <= 0.0)
    {
        return first;
    }
    if (bias >= 1.0)
    {
        return second;
    }
    const QColor a = first.toRgb();
    const QColor b = second.toRgb();
    const qreal r = a.redF() + (b.redF() - a.redF()) * bias;
    const qreal g = a.greenF() + (b.greenF() - a.greenF()) * bias;
    const qreal bl = a.blueF() + (b.blueF() - a.blueF()) * bias;
    const qreal al = a.alphaF() + (b.alphaF() - a.alphaF()) * bias;
    return QColor::fromRgbF(static_cast<float>(r), static_cast<float>(g),
                            static_cast<float>(bl), static_cast<float>(al));
}

OklabColor rgbToOklab(double red, double green, double blue)
{
    const double r = srgbToLinear(red);
    const double g = srgbToLinear(green);
    const double b = srgbToLinear(blue);

    const double l = 0.4122214708 * r + 0.5363325363 * g + 0.0514459929 * b;
    const double m = 0.2119034982 * r + 0.6806995451 * g + 0.1073969566 * b;
    const double s = 0.0883024619 * r + 0.2817188376 * g + 0.6299787005 * b;

    const double l_c = std::cbrt(PMC_MAX(0.0, l));
    const double m_c = std::cbrt(PMC_MAX(0.0, m));
    const double s_c = std::cbrt(PMC_MAX(0.0, s));

    OklabColor out;
    out.m_l = 0.2104542553 * l_c + 0.7936177850 * m_c - 0.0040720468 * s_c;
    out.m_a = 1.9779984951 * l_c - 2.4285922050 * m_c + 0.4505937099 * s_c;
    out.m_b = 0.0259040371 * l_c + 0.7827717662 * m_c - 0.8086757660 * s_c;
    return out;
}

QColor oklchToSrgb(double lightness, double chroma, double hue)
{
    const double cos_h = std::cos(hue);
    const double sin_h = std::sin(hue);
    const double clamped_l = std::clamp(lightness, 0.0, 1.0);
    double r = 0.0;
    double g = 0.0;
    double b = 0.0;

    OklabColor candidate{clamped_l, chroma * cos_h, chroma * sin_h};
    if (!oklabToLinearRgb(candidate, r, g, b))
    {
        double low = 0.0;
        double high = PMC_MAX(0.0, chroma);
        for (int i = 0; i < 14; ++i)
        {
            const double mid = 0.5 * (low + high);
            const OklabColor probe{clamped_l, mid * cos_h, mid * sin_h};
            double pr = 0.0;
            double pg = 0.0;
            double pb = 0.0;
            if (oklabToLinearRgb(probe, pr, pg, pb))
            {
                low = mid;
                r = pr;
                g = pg;
                b = pb;
            }
            else
            {
                high = mid;
            }
        }
        const OklabColor final_lab{clamped_l, low * cos_h, low * sin_h};
        oklabToLinearRgb(final_lab, r, g, b);
    }

    return QColor::fromRgbF(static_cast<float>(linearToSrgb(r)),
                            static_cast<float>(linearToSrgb(g)),
                            static_cast<float>(linearToSrgb(b)));
}

bool isHighContrast()
{
#if QT_VERSION >= QT_VERSION_CHECK(6, 10, 0)
    if (const QStyleHints* hints = QGuiApplication::styleHints())
    {
        if (const QAccessibilityHints* accessibility = hints->accessibility())
        {
            return accessibility->contrastPreference() ==
                   Qt::ContrastPreference::HighContrast;
        }
    }
#endif
    return false;
}

bool isDarkPalette(const QPalette& palette)
{
    return palette.color(QPalette::Active, QPalette::WindowText).lightness() >
           palette.color(QPalette::Active, QPalette::Window).lightness();
}

QColor paletteAccentColor(const QPalette& palette, QPalette::ColorGroup group)
{
#if QT_VERSION >= QT_VERSION_CHECK(6, 6, 0)
    const QColor accent = palette.color(group, QPalette::Accent);
    if (accent.isValid())
    {
        return accent;
    }
#endif
    return palette.color(group, QPalette::Highlight);
}

qreal wcagLuminance(const QColor& color)
{
    const QColor rgb = color.toRgb();
    const double r = srgbToLinear(rgb.redF());
    const double g = srgbToLinear(rgb.greenF());
    const double b = srgbToLinear(rgb.blueF());
    return 0.2126 * r + 0.7152 * g + 0.0722 * b;
}

qreal wcagContrastRatio(const QColor& first, const QColor& second)
{
    const qreal l1 = wcagLuminance(first);
    const qreal l2 = wcagLuminance(second);
    const qreal lighter = PMC_MAX(l1, l2);
    const qreal darker = PMC_MIN(l1, l2);
    return (lighter + 0.05) / (darker + 0.05);
}

QColor contrastingTextColor(const QColor& background)
{
    const QColor light_text(Qt::white);
    const QColor dark_text(Qt::black);
    if (wcagContrastRatio(light_text, background) >=
        wcagContrastRatio(dark_text, background))
    {
        return light_text;
    }
    return dark_text;
}

QColor ensureContrast(const QColor& foreground, const QColor& background,
                      qreal ratio)
{
    if (!foreground.isValid() || !background.isValid())
    {
        return foreground;
    }
    if (wcagContrastRatio(foreground, background) >= ratio)
    {
        return foreground;
    }

    const QColor fallback = contrastingTextColor(background);
    const bool should_lighten = wcagLuminance(background) < 0.179;
    const QColor rgb = foreground.toRgb();
    const OklabColor lab = rgbToOklab(rgb.redF(), rgb.greenF(), rgb.blueF());
    const double chroma = std::hypot(lab.m_a, lab.m_b);
    const double hue = std::atan2(lab.m_b, lab.m_a);
    const double target_edge = should_lighten ? 1.0 : 0.0;

    double low = 0.0;
    double high = 1.0;
    QColor best = fallback;

    for (int i = 0; i < 16; ++i)
    {
        const double mid = 0.5 * (low + high);
        const double candidate_l = lab.m_l + (target_edge - lab.m_l) * mid;
        const QColor candidate = oklchToSrgb(candidate_l, chroma, hue);
        if (wcagContrastRatio(candidate, background) >= ratio)
        {
            best = candidate;
            high = mid;
        }
        else
        {
            low = mid;
        }
    }

    if (wcagContrastRatio(best, background) >= ratio)
    {
        return best;
    }

    // If chromatic lightness adjustment could not reach the target ratio, fall
    // back to mixing toward the highest-contrast neutral endpoint.
    low = 0.0;
    high = 1.0;
    best = fallback;
    for (int i = 0; i < 16; ++i)
    {
        const double mid = 0.5 * (low + high);
        const QColor candidate = mixColors(foreground, fallback, mid);
        if (wcagContrastRatio(candidate, background) >= ratio)
        {
            best = candidate;
            high = mid;
        }
        else
        {
            low = mid;
        }
    }
    return best;
}

void applyAccentToPalette(QPalette& palette, const QColor& accent,
                          qreal fadeamount, const QColor& fadecolor)
{
    if (!accent.isValid())
    {
        return;
    }
    writeAccentRoles(
        palette, accent, palette.color(QPalette::Active, QPalette::Window),
        palette.color(QPalette::Active, QPalette::Base), fadeamount, fadecolor);
}

void applySparseAccentPalette(QWidget* widget, const QColor& accent,
                              const QPalette& base)
{
    if (!widget || !accent.isValid())
    {
        return;
    }
    const QColor window_bg = base.color(QPalette::Active, QPalette::Window);
    QPalette sparse;
    writeAccentRoles(sparse, accent, window_bg,
                     base.color(QPalette::Active, QPalette::Base), 0.5,
                     window_bg);
    widget->setPalette(sparse);
}

void clearSparseAccentPalette(QWidget* widget)
{
    if (widget)
    {
        widget->setPalette(QPalette());
    }
}

namespace
{
#ifdef Q_OS_WIN
using FnDwmSetWindowAttribute = HRESULT(WINAPI*)(HWND, DWORD, LPCVOID, DWORD);

FnDwmSetWindowAttribute loadDwmSetWindowAttribute()
{
    HMODULE dwmapi = GetModuleHandleW(L"dwmapi.dll");
    if (!dwmapi)
    {
        dwmapi = LoadLibraryW(L"dwmapi.dll");
    }
    if (!dwmapi)
    {
        return nullptr;
    }
    return bitCast<FnDwmSetWindowAttribute>(
        GetProcAddress(dwmapi, "DwmSetWindowAttribute"));
}

FnDwmSetWindowAttribute resolveDwmSetWindowAttribute()
{
    static const FnDwmSetWindowAttribute fn = loadDwmSetWindowAttribute();
    return fn;
}

constexpr DWORD k_dwmwa_color_default = 0xFFFFFFFFu;

DWORD toDwmColorRef(const QColor& color)
{
    if (!color.isValid())
    {
        return k_dwmwa_color_default;
    }
    const QColor rgb = color.toRgb();
    return RGB(rgb.red(), rgb.green(), rgb.blue());
}

DWORD cachedDwmColor(const QWindow* window, const char* prop)
{
    const QVariant cached = window->property(prop);
    return cached.isValid() ? static_cast<DWORD>(cached.toUInt())
                            : k_dwmwa_color_default;
}

bool isTitledTopLevelWindow(const QWindow* window)
{
    if (!window || !window->isTopLevel())
    {
        return false;
    }
    const Qt::WindowFlags flags = window->flags();
    return !flags.testFlag(Qt::Popup) && !flags.testFlag(Qt::ToolTip) &&
           !flags.testFlag(Qt::SplashScreen) &&
           !flags.testFlag(Qt::FramelessWindowHint);
}
#endif
}  // namespace

void applyWin11WindowChrome(QWindow* window, const QColor& caption,
                            const QColor& border, const QColor& text)
{
#ifdef Q_OS_WIN
    if (!isTitledTopLevelWindow(window))
    {
        return;
    }

    const bool high_contrast = isHighContrast();
    const DWORD caption_ref = toDwmColorRef(high_contrast ? QColor() : caption);
    const DWORD text_ref = toDwmColorRef(high_contrast ? QColor() : text);
    const bool update_border =
        !window->property("polymc_custom_border_color").toBool();
    const DWORD border_ref =
        update_border ? toDwmColorRef(high_contrast ? QColor() : border)
                      : k_dwmwa_color_default;

    const bool caption_changed =
        cachedDwmColor(window, "polymc_dwm_caption") != caption_ref;
    const bool text_changed =
        cachedDwmColor(window, "polymc_dwm_text") != text_ref;
    const bool border_changed =
        update_border &&
        cachedDwmColor(window, "polymc_dwm_border") != border_ref;
    if (!caption_changed && !text_changed && !border_changed)
    {
        return;
    }

    const WId wid = window->winId();
    if (!wid)
    {
        return;
    }
    const HWND hwnd = bitCast<HWND>(wid);
    if (!hwnd)
    {
        return;
    }
    const auto dwm_set_attr = resolveDwmSetWindowAttribute();
    if (!dwm_set_attr)
    {
        return;
    }

    constexpr DWORD k_dwmwa_border_color = 34;
    constexpr DWORD k_dwmwa_caption_color = 35;
    constexpr DWORD k_dwmwa_text_color = 36;

    if (caption_changed)
    {
        dwm_set_attr(hwnd, k_dwmwa_caption_color, &caption_ref,
                     sizeof(caption_ref));
        window->setProperty("polymc_dwm_caption",
                            static_cast<quint32>(caption_ref));
    }
    if (text_changed)
    {
        dwm_set_attr(hwnd, k_dwmwa_text_color, &text_ref, sizeof(text_ref));
        window->setProperty("polymc_dwm_text", static_cast<quint32>(text_ref));
    }
    if (border_changed)
    {
        dwm_set_attr(hwnd, k_dwmwa_border_color, &border_ref,
                     sizeof(border_ref));
        window->setProperty("polymc_dwm_border",
                            static_cast<quint32>(border_ref));
    }
#else
    Q_UNUSED(window);
    Q_UNUSED(caption);
    Q_UNUSED(border);
    Q_UNUSED(text);
#endif
}

void applyWin11BorderTint(QWidget* widget, const QColor& border,
                          const QColor& fallback)
{
#ifdef Q_OS_WIN
    if (!widget || !widget->testAttribute(Qt::WA_WState_Created))
    {
        return;
    }
    QWindow* window = widget->windowHandle();
    const bool high_contrast = isHighContrast();
    const bool has_custom = border.isValid() && !high_contrast;
    if (window)
    {
        window->setProperty("polymc_custom_border_color", has_custom);
    }
    const QColor effective =
        high_contrast ? QColor() : (has_custom ? border : fallback);
    const DWORD border_ref = toDwmColorRef(effective);
    if (window && cachedDwmColor(window, "polymc_dwm_border") == border_ref)
    {
        return;
    }
    const HWND hwnd = bitCast<HWND>(widget->winId());
    if (!hwnd)
    {
        return;
    }
    const auto dwm_set_attr = resolveDwmSetWindowAttribute();
    if (!dwm_set_attr)
    {
        return;
    }
    constexpr DWORD k_dwmwa_border_color = 34;
    dwm_set_attr(hwnd, k_dwmwa_border_color, &border_ref, sizeof(border_ref));
    if (window)
    {
        window->setProperty("polymc_dwm_border",
                            static_cast<quint32>(border_ref));
    }
#else
    Q_UNUSED(widget);
    Q_UNUSED(border);
    Q_UNUSED(fallback);
#endif
}

QImage scaleCrispIconImage(const QImage& image, const QSize& targetsize)
{
    if (image.isNull() || targetsize.isEmpty())
    {
        return image;
    }

    const QSize raw_px = image.size();
    if (raw_px.width() < targetsize.width() &&
        raw_px.height() < targetsize.height())
    {
        const bool pixel_art = qMax(raw_px.width(), raw_px.height()) <= 32;
        const Qt::TransformationMode transform =
            pixel_art ? Qt::FastTransformation : Qt::SmoothTransformation;
        return image.scaled(targetsize, Qt::KeepAspectRatio, transform);
    }
    return image;
}

QPixmap renderCrispIconPixmap(const QIcon& icon, const QSize& size, qreal dpr,
                              QIcon::Mode mode, QIcon::State state)
{
    if (icon.isNull() || size.isEmpty())
    {
        return {};
    }

    const qreal scale = dpr > 0.0 ? dpr : 1.0;
    const QSize target_px(qMax(1, qRound(size.width() * scale)),
                          qMax(1, qRound(size.height() * scale)));

    QPixmap pixmap = icon.pixmap(size, scale, mode, state);
    if (pixmap.isNull())
    {
        return pixmap;
    }

    const QSize raw_px = pixmap.size();
    if (raw_px.width() < target_px.width() &&
        raw_px.height() < target_px.height())
    {
        const bool pixel_art = qMax(raw_px.width(), raw_px.height()) <= 32;
        const Qt::TransformationMode transform =
            pixel_art ? Qt::FastTransformation : Qt::SmoothTransformation;
        pixmap = pixmap.scaled(target_px, Qt::KeepAspectRatio, transform);
        pixmap.setDevicePixelRatio(scale);
    }

    return pixmap;
}

}  // namespace ThemeUtils
