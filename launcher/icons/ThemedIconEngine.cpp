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

#include "ThemedIconEngine.h"

#include "ui/themes/ThemeUtils.h"

#include <QFile>
#include <QGuiApplication>
#include <QPainter>
#include <QPalette>
#include <QPixmapCache>
#include <QStyle>

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <utility>

using namespace Qt::StringLiterals;

namespace
{
QString& activeIconThemeStorage()
{
    static QString theme = u"pe_colored"_s;
    return theme;
}

std::atomic<quint64>& iconThemeRevisionStorage()
{
    static std::atomic<quint64> revision{1};
    return revision;
}

#if QT_VERSION >= QT_VERSION_CHECK(6, 7, 0)
struct SystemIconMapping
{
    QLatin1StringView m_name;
    QIcon::ThemeIcon m_icon;
};

constexpr std::array<SystemIconMapping, 17> k_system_icon_mappings = {{
    {"new"_L1, QIcon::ThemeIcon::ListAdd},
    {"viewfolder"_L1, QIcon::ThemeIcon::FolderOpen},
    {"centralmods"_L1, QIcon::ThemeIcon::FolderOpen},
    {"settings"_L1, QIcon::ThemeIcon::DocumentProperties},
    {"copy"_L1, QIcon::ThemeIcon::EditCopy},
    {"help"_L1, QIcon::ThemeIcon::HelpFaq},
    {"about"_L1, QIcon::ThemeIcon::HelpAbout},
    {"checkupdate"_L1, QIcon::ThemeIcon::SoftwareUpdateAvailable},
    {"refresh"_L1, QIcon::ThemeIcon::ViewRefresh},
    {"accounts"_L1, QIcon::ThemeIcon::UserAvailable},
    {"screenshots"_L1, QIcon::ThemeIcon::CameraPhoto},
    {"storage"_L1, QIcon::ThemeIcon::DriveHarddisk},
    {"notes"_L1, QIcon::ThemeIcon::DocumentNew},
    {"log"_L1, QIcon::ThemeIcon::DocumentPrintPreview},
    {"proxy"_L1, QIcon::ThemeIcon::NetworkWired},
    {"status-bad"_L1, QIcon::ThemeIcon::DialogError},
    {"status-yellow"_L1, QIcon::ThemeIcon::DialogWarning},
}};

bool lookupSystemThemeIcon(const QString& name, QIcon& out)
{
    for (const auto& entry : k_system_icon_mappings)
    {
        if (name == entry.m_name)
        {
            if (QIcon::hasThemeIcon(entry.m_icon))
            {
                out = QIcon::fromTheme(entry.m_icon);
                return !out.isNull();
            }
            return false;
        }
    }
    return false;
}
#endif

QColor tintColorForMode(const QPalette& palette, QIcon::Mode mode,
                        bool highcontrast)
{
    switch (mode)
    {
        case QIcon::Disabled:
        {
            const QColor disabled =
                palette.color(QPalette::Disabled, QPalette::WindowText);
            const QColor active =
                palette.color(QPalette::Active, QPalette::WindowText);
            if (!highcontrast && disabled == active)
            {
                QColor muted = active;
                muted.setAlpha(115);
                return muted;
            }
            return disabled;
        }
        case QIcon::Selected:
            return palette.color(QPalette::Active, QPalette::HighlightedText);
        case QIcon::Active:
        case QIcon::Normal:
        default:
            return palette.color(QPalette::Active, QPalette::WindowText);
    }
}
}  // namespace

ThemedIconEngine::ThemedIconEngine(QString name) : m_name(std::move(name))
{
}

ThemedIconEngine::ThemedIconEngine(const ThemedIconEngine& other)
    : QIconEngine(other), m_name(other.m_name)
{
}

void ThemedIconEngine::setActiveTheme(const QString& theme)
{
    activeIconThemeStorage() = theme;
    iconThemeRevisionStorage().fetch_add(1, std::memory_order_relaxed);
}

QString ThemedIconEngine::activeTheme()
{
    return activeIconThemeStorage();
}

quint64 ThemedIconEngine::themeRevision()
{
    return iconThemeRevisionStorage().load(std::memory_order_relaxed);
}

QIcon ThemedIconEngine::createIcon(const QString& name)
{
    return QIcon(new ThemedIconEngine(name));
}

QImage ThemedIconEngine::tintMonochromeImage(const QImage& source,
                                             const QColor& color,
                                             bool highcontrast)
{
    if (source.isNull() || !color.isValid())
    {
        return source;
    }

    QImage rgba = source.format() == QImage::Format_RGBA8888
                      ? source.copy()
                      : source.convertToFormat(QImage::Format_RGBA8888);

    const QColor rgb = color.toRgb();
    const uchar target_r = static_cast<uchar>(rgb.red());
    const uchar target_g = static_cast<uchar>(rgb.green());
    const uchar target_b = static_cast<uchar>(rgb.blue());
    const double target_alpha = rgb.alpha() / 255.0;

    for (int y = 0; y < rgba.height(); ++y)
    {
        uchar* row = rgba.scanLine(y);
        for (int x = 0; x < rgba.width(); ++x)
        {
            const int idx = x * 4;
            const uchar src_a = row[idx + 3];
            if (src_a == 0)
            {
                continue;
            }

            double out_alpha = (src_a / 255.0) * target_alpha;
            if (!highcontrast)
            {
                // Preserve subtle tonal hierarchy of dark monochrome SVGs
                // (#000000 primary strokes stay full weight, #666666 secondary
                // accents step back slightly).
                const double src_luma =
                    (0.2126 * row[idx] + 0.7152 * row[idx + 1] +
                     0.0722 * row[idx + 2]) /
                    255.0;
                out_alpha *= (1.0 - 0.52 * std::clamp(src_luma, 0.0, 1.0));
            }

            row[idx] = target_r;
            row[idx + 1] = target_g;
            row[idx + 2] = target_b;
            row[idx + 3] = static_cast<uchar>(
                std::clamp(std::lround(out_alpha * 255.0), 0L, 255L));
        }
    }

    return rgba;
}

QString ThemedIconEngine::adaptiveSvgPath() const
{
    if (m_name.isEmpty())
    {
        return {};
    }
    const QString path = u":/icons/pe_dark/scalable/%1.svg"_s.arg(m_name);
    return QFile::exists(path) ? path : QString();
}

QIcon ThemedIconEngine::resolveFallbackIcon() const
{
    return QIcon::fromTheme(m_name);
}

QSize ThemedIconEngine::actualSize(const QSize& size, QIcon::Mode mode,
                                   QIcon::State state)
{
    const QString theme = activeTheme();
    if (theme == "pe_adaptive"_L1 && !adaptiveSvgPath().isEmpty())
    {
        return size;
    }
#if QT_VERSION >= QT_VERSION_CHECK(6, 7, 0)
    if (theme == "system"_L1)
    {
        QIcon sys_icon;
        if (lookupSystemThemeIcon(m_name, sys_icon))
        {
            return sys_icon.actualSize(size, mode, state);
        }
        if (!adaptiveSvgPath().isEmpty())
        {
            return size;
        }
    }
#endif
    return resolveFallbackIcon().actualSize(size, mode, state);
}

QPixmap ThemedIconEngine::pixmap(const QSize& size, QIcon::Mode mode,
                                 QIcon::State state)
{
    return scaledPixmap(size, mode, state, 1.0);
}

QPixmap ThemedIconEngine::scaledPixmap(const QSize& size, QIcon::Mode mode,
                                       QIcon::State state, qreal scale)
{
    if (size.isEmpty() || m_name.isEmpty())
    {
        return {};
    }

    const qreal dpr = scale > 0.0 ? scale : 1.0;
    const QString theme = activeTheme();

#if QT_VERSION >= QT_VERSION_CHECK(6, 7, 0)
    if (theme == "system"_L1)
    {
        QIcon sys_icon;
        if (lookupSystemThemeIcon(m_name, sys_icon))
        {
            return sys_icon.pixmap(size, dpr, mode, state);
        }
    }
#endif

    const bool use_adaptive =
        theme == "pe_adaptive"_L1 || theme == "system"_L1;
    if (use_adaptive)
    {
        const QString svg_path = adaptiveSvgPath();
        if (!svg_path.isEmpty())
        {
            const QPalette pal = QGuiApplication::palette();
            const bool high_contrast = ThemeUtils::isHighContrast();
            const QColor tint = tintColorForMode(pal, mode, high_contrast);
            const QString cache_key =
                u"polymc_adaptive:%1:%2:%3x%4@%5:%6:%7:%8"_s.arg(m_name)
                    .arg(themeRevision())
                    .arg(size.width())
                    .arg(size.height())
                    .arg(qRound(dpr * 100.0))
                    .arg(static_cast<int>(mode))
                    .arg(tint.rgba(), 0, 16)
                    .arg(high_contrast ? 1 : 0);

            QPixmap cached;
            if (QPixmapCache::find(cache_key, &cached))
            {
                return cached;
            }

            const QIcon source_icon(svg_path);
            const QPixmap raw =
                source_icon.pixmap(size, dpr, QIcon::Normal, state);
            if (!raw.isNull())
            {
                const QImage tinted_image =
                    tintMonochromeImage(raw.toImage(), tint, high_contrast);
                QPixmap result = QPixmap::fromImage(tinted_image);
                result.setDevicePixelRatio(raw.devicePixelRatio());
                QPixmapCache::insert(cache_key, result);
                return result;
            }
        }
    }

    return resolveFallbackIcon().pixmap(size, dpr, mode, state);
}

void ThemedIconEngine::paint(QPainter* painter, const QRect& rect,
                             QIcon::Mode mode, QIcon::State state)
{
    if (!painter || rect.isEmpty())
    {
        return;
    }

    const QString theme = activeTheme();
    if (theme != "pe_adaptive"_L1 && theme != "system"_L1)
    {
        resolveFallbackIcon().paint(painter, rect, Qt::AlignCenter, mode,
                                    state);
        return;
    }

    const qreal dpr =
        painter->device() ? painter->device()->devicePixelRatio() : 1.0;
    const QPixmap pm = scaledPixmap(rect.size(), mode, state, dpr);
    if (pm.isNull())
    {
        return;
    }

    const QSize logical_size = pm.deviceIndependentSize().toSize();
    const QRect target = QStyle::alignedRect(Qt::LeftToRight, Qt::AlignCenter,
                                             logical_size, rect);
    painter->drawPixmap(target.topLeft(), pm);
}

QIconEngine* ThemedIconEngine::clone() const
{
    return new ThemedIconEngine(*this);
}

QString ThemedIconEngine::iconName()
{
    return m_name;
}

bool ThemedIconEngine::isNull()
{
    if (m_name.isEmpty())
    {
        return true;
    }
    const QString theme = activeTheme();
    if (theme == "pe_adaptive"_L1 && !adaptiveSvgPath().isEmpty())
    {
        return false;
    }
#if QT_VERSION >= QT_VERSION_CHECK(6, 7, 0)
    if (theme == "system"_L1)
    {
        QIcon sys_icon;
        if (lookupSystemThemeIcon(m_name, sys_icon) ||
            !adaptiveSvgPath().isEmpty())
        {
            return false;
        }
    }
#endif
    return resolveFallbackIcon().isNull();
}
