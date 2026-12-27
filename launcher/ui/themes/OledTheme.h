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

#include "ITheme.h"

class OledTheme : public ITheme
{
public:
    enum class Variant
    {
        Native,
        Fusion,
    };

    explicit OledTheme(Variant variant = Variant::Native);
    ~OledTheme() override = default;

    [[nodiscard]] static bool hasNativeWin11Style();
    [[nodiscard]] bool usesNativeWin11Style() const noexcept;

    QString id() override;
    QString name() override;
    QString qtTheme() override;
    QStyle* createStyle() override;
    bool hasStyleSheet() override;
    QString appStyleSheet() override;
    bool hasColorScheme() override;
    QPalette colorScheme() override;
    double fadeAmount() override;
    QColor fadeColor() override;
    Qt::ColorScheme themeColorScheme() override;
    QColor windowCaptionColor() const override;
    QColor windowBorderColor() const override;
    QColor windowTitleTextColor() const override;

private:
    Variant m_variant = Variant::Native;
    bool m_use_win11 = false;
};
