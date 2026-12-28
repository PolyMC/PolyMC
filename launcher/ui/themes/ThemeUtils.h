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

#include <QColor>
#include <QIcon>
#include <QImage>
#include <QPalette>
#include <QPixmap>
#include <QSize>

class QWidget;
class QWindow;

namespace ThemeUtils
{

/// Perceptual OKLab coordinates for hue-preserving color adjustments.
struct OklabColor
{
    double m_l = 0.0;
    double m_a = 0.0;
    double m_b = 0.0;
};

/// Linear RGBA interpolation between first and second (bias in [0.0, 1.0]).
[[nodiscard]] QColor mixColors(const QColor& first, const QColor& second,
                               qreal bias);

/// Converts sRGB channels in [0.0, 1.0] to OKLab.
[[nodiscard]] OklabColor rgbToOklab(double red, double green, double blue);

/// Converts OKLCH to gamut-clamped sRGB.
[[nodiscard]] QColor oklchToSrgb(double lightness, double chroma, double hue);

/// Returns true when the platform reports a high-contrast accessibility
/// preference (Qt 6.10+). Always returns false on older Qt versions.
[[nodiscard]] bool isHighContrast();

/// Returns true when the palette's WindowText is lighter than its Window role.
[[nodiscard]] bool isDarkPalette(const QPalette& palette);

/// Returns QPalette::Accent on Qt 6.6+ (falling back to QPalette::Highlight).
[[nodiscard]] QColor paletteAccentColor(
    const QPalette& palette, QPalette::ColorGroup group = QPalette::Active);

/// WCAG 2.1 relative luminance in [0.0, 1.0].
[[nodiscard]] qreal wcagLuminance(const QColor& color);

/// WCAG 2.1 contrast ratio in [1.0, 21.0].
[[nodiscard]] qreal wcagContrastRatio(const QColor& first,
                                      const QColor& second);

/// Returns either white or near-black for maximum legibility over background.
[[nodiscard]] QColor contrastingTextColor(const QColor& background);

/// Adjusts foreground lightness while preserving hue until effective contrast
/// against background reaches at least ratio.
[[nodiscard]] QColor ensureContrast(const QColor& foreground,
                                    const QColor& background,
                                    qreal ratio = 4.5);

/// Aligns Highlight, Accent (Qt 6.6+), HighlightedText, and Link roles in
/// palette to accent with readable contrast and disabled fade.
void applyAccentToPalette(QPalette& palette, const QColor& accent,
                          qreal fadeamount = 0.5,
                          const QColor& fadecolor = QColor());

/// Applies a sparse local QPalette to widget overriding only Highlight,
/// Accent (Qt 6.6+), HighlightedText, and Link so all other roles continue
/// inheriting cleanly from the application palette.
void applySparseAccentPalette(QWidget* widget, const QColor& accent,
                              const QPalette& base);

/// Clears any sparse local palette override on widget.
void clearSparseAccentPalette(QWidget* widget);

/// Applies Windows 11 DWM titlebar caption, border, and caption text colors
/// to a titled top-level window (no-op on non-Windows platforms or Windows <11).
/// Invalid colors reset their corresponding DWM attribute to the OS default.
void applyWin11WindowChrome(QWindow* window, const QColor& caption,
                            const QColor& border, const QColor& text);

/// Applies only the Windows 11 DWM window border tint for widget (and marks
/// whether a custom per-window border color is active).
void applyWin11BorderTint(QWidget* widget, const QColor& border,
                          const QColor& fallback = QColor());

/// Scales a raster icon image to fit targetsize, using nearest-neighbor
/// (Qt::FastTransformation) when upscaling small pixel-art icons (<= 32px) so
/// they stay sharp instead of blurry.
[[nodiscard]] QImage scaleCrispIconImage(const QImage& image,
                                         const QSize& targetsize);

/// Renders an icon into a HiDPI pixmap, using nearest-neighbor upscaling
/// (Qt::FastTransformation) when upscaling small pixel-art raster icons so
/// they stay sharp instead of blurry.
[[nodiscard]] QPixmap renderCrispIconPixmap(
    const QIcon& icon, const QSize& size, qreal dpr,
    QIcon::Mode mode = QIcon::Normal, QIcon::State state = QIcon::Off);

}  // namespace ThemeUtils
