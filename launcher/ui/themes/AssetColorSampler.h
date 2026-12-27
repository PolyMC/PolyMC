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
#include <QString>

namespace AssetColorSampler
{

struct SampledAccent
{
    QColor m_accent;
    QColor m_highlighted_text;
    QColor m_link;
    QColor m_border;
    bool m_valid = false;
};

/// Extracts a dominant chromatic color from image by downscaling to <= 24x24
/// and running circularly smoothed OKLCH hue-bucket weighting. Rejects
/// transparent, crushed, and monochrome/neutral images (returning an invalid
/// QColor so callers fall back to the global theme accent).
[[nodiscard]] QColor extractDominantColor(const QImage& image);
[[nodiscard]] QColor extractDominantColor(const QPixmap& pixmap);
[[nodiscard]] QColor extractDominantColor(const QIcon& icon);

/// Clamps rawcolor to restrained OKLCH lightness/chroma ranges for base
/// palette and guarantees WCAG >= 4.5 contrast for highlighted text and links.
/// Falls back to base's global accent (with m_valid == false) when rawcolor is
/// invalid.
[[nodiscard]] SampledAccent tuneForPalette(const QColor& rawcolor,
                                           const QPalette& base);

/// Cached raw dominant color lookups keyed by asset identifier. Both positive
/// samples and neutral misses are cached.
[[nodiscard]] QColor cachedColorForImage(const QString& key,
                                         const QImage& image);
[[nodiscard]] QColor cachedColorForIcon(const QString& key, const QIcon& icon);
[[nodiscard]] QColor cachedColorForFile(const QString& key,
                                        const QString& path);

/// Invalidates a single cache entry or clears the entire sample cache.
void invalidate(const QString& key);
void clearCache();

}  // namespace AssetColorSampler
