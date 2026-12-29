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

#include "AssetColorSampler.h"

#include "MinMax.h"
#include "ThemeUtils.h"

#include <QCache>
#include <QImageReader>
#include <QMutex>
#include <QMutexLocker>

#include <algorithm>
#include <array>
#include <cmath>
#include <numbers>

namespace
{
constexpr int k_sampler_max_dim = 24;
constexpr int k_sampler_bucket_count = 24;
constexpr int k_sampler_cache_capacity = 256;

struct HueBucket
{
    double m_weight = 0.0;
    double m_l_sum = 0.0;
    double m_a_sum = 0.0;
    double m_b_sum = 0.0;
};

QMutex& samplerCacheMutex()
{
    static QMutex mutex;
    return mutex;
}

QCache<QString, QColor>& samplerCache()
{
    static QCache<QString, QColor> cache(k_sampler_cache_capacity);
    return cache;
}
}  // namespace

namespace AssetColorSampler
{

QColor extractDominantColor(const QImage& image)
{
    if (image.isNull() || image.width() <= 0 || image.height() <= 0)
    {
        return {};
    }

    QImage sampled = image;
    if (sampled.width() > k_sampler_max_dim ||
        sampled.height() > k_sampler_max_dim)
    {
        sampled = sampled.scaled(k_sampler_max_dim, k_sampler_max_dim,
                                 Qt::KeepAspectRatio, Qt::SmoothTransformation);
    }
    if (sampled.format() != QImage::Format_RGBA8888)
    {
        sampled = sampled.convertToFormat(QImage::Format_RGBA8888);
    }

    std::array<HueBucket, k_sampler_bucket_count> buckets{};
    int opaque_pixels = 0;
    int chromatic_pixels = 0;

    constexpr double two_pi = 2.0 * std::numbers::pi;
    for (int y = 0; y < sampled.height(); ++y)
    {
        const uchar* row = sampled.constScanLine(y);
        for (int x = 0; x < sampled.width(); ++x)
        {
            const int offset = x * 4;
            const int red = row[offset];
            const int green = row[offset + 1];
            const int blue = row[offset + 2];
            const int alpha = row[offset + 3];
            if (alpha < 96)
            {
                continue;
            }
            ++opaque_pixels;

            const ThemeUtils::OklabColor lab =
                ThemeUtils::rgbToOklab(red / 255.0, green / 255.0,
                                       blue / 255.0);
            const double chroma = std::hypot(lab.m_a, lab.m_b);
            if (lab.m_l < 0.14 || lab.m_l > 0.94 || chroma < 0.08)
            {
                continue;
            }
            ++chromatic_pixels;

            double angle = std::atan2(lab.m_b, lab.m_a);
            if (angle < 0.0)
            {
                angle += two_pi;
            }
            int bucket_index = static_cast<int>(
                std::floor((angle / two_pi) * k_sampler_bucket_count));
            bucket_index =
                std::clamp(bucket_index, 0, k_sampler_bucket_count - 1);

            const double alpha_weight = alpha / 255.0;
            const double chroma_weight = 0.35 + 2.6 * PMC_MIN(chroma, 0.28);
            const double raw_lightness = 1.0 - std::abs(lab.m_l - 0.58) * 0.65;
            const double lightness_weight = PMC_MAX(0.25, raw_lightness);
            const double weight =
                alpha_weight * chroma_weight * lightness_weight;

            auto& bucket = buckets[static_cast<size_t>(bucket_index)];
            bucket.m_weight += weight;
            bucket.m_l_sum += lab.m_l * weight;
            bucket.m_a_sum += lab.m_a * weight;
            bucket.m_b_sum += lab.m_b * weight;
        }
    }

    if (opaque_pixels == 0 || chromatic_pixels == 0)
    {
        return {};
    }
    if (static_cast<double>(chromatic_pixels) /
            static_cast<double>(opaque_pixels) <
        0.04)
    {
        return {};
    }

    int best_index = -1;
    double best_score = 0.0;
    for (int i = 0; i < k_sampler_bucket_count; ++i)
    {
        const int prev =
            (i + k_sampler_bucket_count - 1) % k_sampler_bucket_count;
        const int next = (i + 1) % k_sampler_bucket_count;
        const double score =
            buckets[static_cast<size_t>(i)].m_weight +
            0.25 * buckets[static_cast<size_t>(prev)].m_weight +
            0.25 * buckets[static_cast<size_t>(next)].m_weight;
        if (score > best_score)
        {
            best_score = score;
            best_index = i;
        }
    }

    if (best_index < 0 || best_score <= 0.0)
    {
        return {};
    }

    const int prev_index =
        (best_index + k_sampler_bucket_count - 1) % k_sampler_bucket_count;
    const int next_index = (best_index + 1) % k_sampler_bucket_count;
    const auto& center = buckets[static_cast<size_t>(best_index)];
    const auto& prev_bucket = buckets[static_cast<size_t>(prev_index)];
    const auto& next_bucket = buckets[static_cast<size_t>(next_index)];

    const double total_w =
        center.m_weight + 0.25 * prev_bucket.m_weight +
        0.25 * next_bucket.m_weight;
    if (total_w <= 0.0)
    {
        return {};
    }

    const double avg_l = (center.m_l_sum + 0.25 * prev_bucket.m_l_sum +
                          0.25 * next_bucket.m_l_sum) /
                         total_w;
    const double avg_a = (center.m_a_sum + 0.25 * prev_bucket.m_a_sum +
                          0.25 * next_bucket.m_a_sum) /
                         total_w;
    const double avg_b = (center.m_b_sum + 0.25 * prev_bucket.m_b_sum +
                          0.25 * next_bucket.m_b_sum) /
                         total_w;

    const double avg_chroma = std::hypot(avg_a, avg_b);
    if (avg_chroma < 0.07)
    {
        return {};
    }
    const double avg_hue = std::atan2(avg_b, avg_a);
    return ThemeUtils::oklchToSrgb(avg_l, avg_chroma, avg_hue);
}

QColor extractDominantColor(const QPixmap& pixmap)
{
    if (pixmap.isNull())
    {
        return {};
    }
    return extractDominantColor(pixmap.toImage());
}

QColor extractDominantColor(const QIcon& icon)
{
    if (icon.isNull())
    {
        return {};
    }
    return extractDominantColor(
        icon.pixmap(QSize(k_sampler_max_dim, k_sampler_max_dim)));
}

SampledAccent tuneForPalette(const QColor& rawcolor, const QPalette& base)
{
    const QColor window_bg = base.color(QPalette::Active, QPalette::Window);
    const QColor base_bg = base.color(QPalette::Active, QPalette::Base);

    if (!rawcolor.isValid())
    {
        SampledAccent fallback;
        fallback.m_accent = ThemeUtils::paletteAccentColor(base);
        fallback.m_highlighted_text =
            ThemeUtils::contrastingTextColor(fallback.m_accent);
        fallback.m_link = ThemeUtils::ensureContrast(
            base.color(QPalette::Active, QPalette::Link), base_bg, 4.5);
        fallback.m_link =
            ThemeUtils::ensureContrast(fallback.m_link, window_bg, 4.5);
        fallback.m_border = fallback.m_accent;
        fallback.m_valid = false;
        return fallback;
    }

    const QColor rgb = rawcolor.toRgb();
    const ThemeUtils::OklabColor lab =
        ThemeUtils::rgbToOklab(rgb.redF(), rgb.greenF(), rgb.blueF());
    const double raw_chroma = std::hypot(lab.m_a, lab.m_b);
    const double hue = std::atan2(lab.m_b, lab.m_a);

    const bool dark = ThemeUtils::isDarkPalette(base);
    const double tuned_l =
        dark ? std::clamp(lab.m_l, 0.62, 0.74)
             : std::clamp(lab.m_l, 0.42, 0.54);
    const double tuned_c =
        dark ? std::clamp(raw_chroma, 0.06, 0.145)
             : std::clamp(raw_chroma, 0.07, 0.155);

    SampledAccent result;
    result.m_accent = ThemeUtils::oklchToSrgb(tuned_l, tuned_c, hue);
    result.m_highlighted_text =
        ThemeUtils::contrastingTextColor(result.m_accent);

    QColor link = ThemeUtils::ensureContrast(result.m_accent, base_bg, 4.5);
    link = ThemeUtils::ensureContrast(link, window_bg, 4.5);
    result.m_link = link;

    const double border_l = dark ? 0.54 : 0.46;
    const double border_c = tuned_c * 0.85;
    result.m_border = ThemeUtils::oklchToSrgb(border_l, border_c, hue);
    result.m_valid = true;
    return result;
}

QColor cachedColorForImage(const QString& key, const QImage& image)
{
    if (key.isEmpty())
    {
        return extractDominantColor(image);
    }

    {
        QMutexLocker locker(&samplerCacheMutex());
        if (const QColor* cached = samplerCache().object(key))
        {
            return *cached;
        }
    }

    const QColor sampled = extractDominantColor(image);
    {
        QMutexLocker locker(&samplerCacheMutex());
        samplerCache().insert(key, new QColor(sampled));
    }
    return sampled;
}

QColor cachedColorForIcon(const QString& key, const QIcon& icon)
{
    if (key.isEmpty())
    {
        return extractDominantColor(icon);
    }

    {
        QMutexLocker locker(&samplerCacheMutex());
        if (const QColor* cached = samplerCache().object(key))
        {
            return *cached;
        }
    }

    const QColor sampled = extractDominantColor(icon);
    {
        QMutexLocker locker(&samplerCacheMutex());
        samplerCache().insert(key, new QColor(sampled));
    }
    return sampled;
}

QColor cachedColorForFile(const QString& key, const QString& path)
{
    if (path.isEmpty())
    {
        return {};
    }

    if (!key.isEmpty())
    {
        QMutexLocker locker(&samplerCacheMutex());
        if (const QColor* cached = samplerCache().object(key))
        {
            return *cached;
        }
    }

    QImageReader reader(path);
    reader.setAutoTransform(true);
    const QSize native_size = reader.size();
    if (native_size.isValid() && (native_size.width() > k_sampler_max_dim ||
                                  native_size.height() > k_sampler_max_dim))
    {
        reader.setScaledSize(
            native_size
                .scaled(k_sampler_max_dim, k_sampler_max_dim,
                        Qt::KeepAspectRatio)
                .expandedTo(QSize(1, 1)));
    }
    const QImage image = reader.read();
    const QColor sampled = extractDominantColor(image);

    if (!key.isEmpty())
    {
        QMutexLocker locker(&samplerCacheMutex());
        samplerCache().insert(key, new QColor(sampled));
    }
    return sampled;
}

void invalidate(const QString& key)
{
    if (key.isEmpty())
    {
        return;
    }
    QMutexLocker locker(&samplerCacheMutex());
    samplerCache().remove(key);
}

void clearCache()
{
    QMutexLocker locker(&samplerCacheMutex());
    samplerCache().clear();
}

}  // namespace AssetColorSampler
