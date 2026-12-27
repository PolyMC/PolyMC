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
#include <QIconEngine>
#include <QImage>
#include <QString>

class ThemedIconEngine : public QIconEngine
{
public:
    explicit ThemedIconEngine(QString name);
    ThemedIconEngine(const ThemedIconEngine& other);
    ~ThemedIconEngine() override = default;

    void paint(QPainter* painter, const QRect& rect, QIcon::Mode mode,
               QIcon::State state) override;
    QSize actualSize(const QSize& size, QIcon::Mode mode,
                     QIcon::State state) override;
    QPixmap pixmap(const QSize& size, QIcon::Mode mode,
                   QIcon::State state) override;
    QPixmap scaledPixmap(const QSize& size, QIcon::Mode mode,
                         QIcon::State state, qreal scale) override;
    QIconEngine* clone() const override;
    QString iconName() override;
    bool isNull() override;

    static void setActiveTheme(const QString& theme);
    [[nodiscard]] static QString activeTheme();
    [[nodiscard]] static quint64 themeRevision();
    [[nodiscard]] static QIcon createIcon(const QString& name);

    /// Tints a monochrome dark-on-transparent icon image with color while
    /// preserving subtle tonal hierarchy (collapsed to solid alpha in high
    /// contrast mode).
    [[nodiscard]] static QImage tintMonochromeImage(const QImage& source,
                                                    const QColor& color,
                                                    bool highcontrast = false);

private:
    [[nodiscard]] QIcon resolveFallbackIcon() const;
    [[nodiscard]] QString adaptiveSvgPath() const;

    QString m_name;
};
