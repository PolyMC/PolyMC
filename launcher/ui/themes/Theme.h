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
#include <QPalette>
#include <QString>
#include <QStringList>

class QStyle;

class Theme
{
public:
    enum class OledVariant
    {
        Native,
        Fusion,
    };

    enum class StyleKind
    {
        Standard,
        OledWin11,
        OledFusion,
    };

    static Theme system();
    static Theme bright();
    static Theme dark();
    static Theme oled(OledVariant variant = OledVariant::Native);
    static Theme loadCustom(const Theme& base, const QString& folder);

    [[nodiscard]] static bool hasNativeWin11Style();
    [[nodiscard]] static QPalette fadeInactive(QPalette in, qreal bias,
                                               const QColor& color);

    void apply(bool initial) const;

    [[nodiscard]] QString id() const
    {
        return m_id;
    }
    [[nodiscard]] QString name() const;
    [[nodiscard]] QString qtTheme() const
    {
        return m_qt_theme;
    }
    [[nodiscard]] QStyle* createStyle() const;
    [[nodiscard]] bool hasStyleSheet() const
    {
        return !m_style_sheet.isEmpty();
    }
    [[nodiscard]] QString appStyleSheet() const
    {
        return m_style_sheet;
    }
    [[nodiscard]] bool hasColorScheme() const
    {
        return m_has_color_scheme;
    }
    [[nodiscard]] QPalette colorScheme() const
    {
        return m_palette;
    }
    [[nodiscard]] double fadeAmount() const noexcept
    {
        return m_fade_amount;
    }
    [[nodiscard]] QColor fadeColor() const
    {
        return m_fade_color;
    }
    [[nodiscard]] Qt::ColorScheme themeColorScheme() const noexcept
    {
        return m_color_scheme;
    }
    [[nodiscard]] QColor windowCaptionColor() const
    {
        return m_caption_color;
    }
    [[nodiscard]] QColor windowBorderColor() const
    {
        return m_border_color;
    }
    [[nodiscard]] QColor windowTitleTextColor() const
    {
        return m_title_text_color;
    }
    [[nodiscard]] QStringList searchPaths() const
    {
        return m_search_paths;
    }
    [[nodiscard]] bool usesNativeWin11Style() const noexcept
    {
        return m_style_kind == StyleKind::OledWin11;
    }

private:
    QString m_id;
    const char* m_name_key = nullptr;
    QString m_custom_name;
    QString m_qt_theme;
    StyleKind m_style_kind = StyleKind::Standard;
    bool m_skip_initial_apply = false;
    bool m_has_color_scheme = false;
    QPalette m_palette;
    double m_fade_amount = 0.5;
    QColor m_fade_color;
    Qt::ColorScheme m_color_scheme = Qt::ColorScheme::Unknown;
    QString m_style_sheet;
    QStringList m_search_paths;
    QColor m_caption_color;
    QColor m_border_color;
    QColor m_title_text_color;
};
