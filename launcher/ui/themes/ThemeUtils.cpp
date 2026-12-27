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

#include "rainbow.h"

#include <QGuiApplication>
#include <QStyleHints>
#include <QWidget>

#if QT_VERSION >= QT_VERSION_CHECK(6, 10, 0)
#include <QAccessibilityHints>
#endif

#include <algorithm>
#include <cmath>

namespace
{
qreal linearizeSrgbChannel(qreal value)
{
    const qreal clamped = std::clamp(value, qreal(0.0), qreal(1.0));
    if (clamped <= 0.04045)
    {
        return clamped / 12.92;
    }
    return std::pow((clamped + 0.055) / 1.055, 2.4);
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
                         Rainbow::mix(color, fadecolor, fadeamount));
    }
    else
    {
        palette.setColor(QPalette::Disabled, role, color);
    }
}
}  // namespace

namespace ThemeUtils
{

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
    const qreal r = linearizeSrgbChannel(rgb.redF());
    const qreal g = linearizeSrgbChannel(rgb.greenF());
    const qreal b = linearizeSrgbChannel(rgb.blueF());
    return 0.2126 * r + 0.7152 * g + 0.0722 * b;
}

qreal wcagContrastRatio(const QColor& first, const QColor& second)
{
    const qreal l1 = wcagLuminance(first);
    const qreal l2 = wcagLuminance(second);
    const qreal lighter = std::max(l1, l2);
    const qreal darker = std::min(l1, l2);
    return (lighter + 0.05) / (darker + 0.05);
}

qreal effectiveContrastRatio(const QColor& first, const QColor& second)
{
    return std::min(wcagContrastRatio(first, second),
                    Rainbow::contrastRatio(first, second));
}

QColor contrastingTextColor(const QColor& background)
{
    const QColor light_text(Qt::white);
    const QColor dark_text(Qt::black);
    if (effectiveContrastRatio(light_text, background) >=
        effectiveContrastRatio(dark_text, background))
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
    if (effectiveContrastRatio(foreground, background) >= ratio)
    {
        return foreground;
    }

    const QColor fallback = contrastingTextColor(background);
    const bool should_lighten = wcagLuminance(background) < 0.179;

    qreal low = 0.0;
    qreal high = 1.0;
    QColor best = fallback;

    for (int i = 0; i < 16; ++i)
    {
        const qreal mid = 0.5 * (low + high);
        const QColor candidate = should_lighten
                                     ? Rainbow::lighten(foreground, mid, 0.9)
                                     : Rainbow::darken(foreground, mid, 0.9);
        if (effectiveContrastRatio(candidate, background) >= ratio)
        {
            best = candidate;
            high = mid;
        }
        else
        {
            low = mid;
        }
    }

    if (effectiveContrastRatio(best, background) >= ratio)
    {
        return best;
    }

    // If chromatic lighten/darken could not reach the target ratio, fall back
    // to mixing toward the highest-contrast neutral endpoint.
    low = 0.0;
    high = 1.0;
    best = fallback;
    for (int i = 0; i < 16; ++i)
    {
        const qreal mid = 0.5 * (low + high);
        const QColor candidate = Rainbow::mix(foreground, fallback, mid);
        if (effectiveContrastRatio(candidate, background) >= ratio)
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

    const QColor window_bg = palette.color(QPalette::Active, QPalette::Window);
    const QColor base_bg = palette.color(QPalette::Active, QPalette::Base);
    const QColor effective_fade = fadecolor.isValid() ? fadecolor : window_bg;

    const QColor highlight_text = contrastingTextColor(accent);
    QColor link_color = ensureContrast(accent, base_bg, 4.5);
    link_color = ensureContrast(link_color, window_bg, 4.5);

    setAccentRole(palette, QPalette::Highlight, accent, fadeamount,
                  effective_fade);
#if QT_VERSION >= QT_VERSION_CHECK(6, 6, 0)
    setAccentRole(palette, QPalette::Accent, accent, fadeamount,
                  effective_fade);
#endif
    setAccentRole(palette, QPalette::HighlightedText, highlight_text,
                  fadeamount, effective_fade);
    setAccentRole(palette, QPalette::Link, link_color, fadeamount,
                  effective_fade);
}

void applySparseAccentPalette(QWidget* widget, const QColor& accent,
                              const QPalette& base)
{
    if (!widget || !accent.isValid())
    {
        return;
    }

    const QColor window_bg = base.color(QPalette::Active, QPalette::Window);
    const QColor base_bg = base.color(QPalette::Active, QPalette::Base);
    const QColor highlight_text = contrastingTextColor(accent);
    QColor link_color = ensureContrast(accent, base_bg, 4.5);
    link_color = ensureContrast(link_color, window_bg, 4.5);

    QPalette sparse;
    setAccentRole(sparse, QPalette::Highlight, accent, 0.5, window_bg);
#if QT_VERSION >= QT_VERSION_CHECK(6, 6, 0)
    setAccentRole(sparse, QPalette::Accent, accent, 0.5, window_bg);
#endif
    setAccentRole(sparse, QPalette::HighlightedText, highlight_text, 0.5,
                  window_bg);
    setAccentRole(sparse, QPalette::Link, link_color, 0.5, window_bg);
    widget->setPalette(sparse);
}

void clearSparseAccentPalette(QWidget* widget)
{
    if (widget)
    {
        widget->setPalette(QPalette());
    }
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
