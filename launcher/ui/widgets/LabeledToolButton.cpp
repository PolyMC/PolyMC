// SPDX-License-Identifier: GPL-3.0-only
/*
 *  PolyMC - Minecraft Launcher
 *  Copyright (C) 2022 Sefa Eyeoglu <contact@scrumplex.net>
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
 *
 * This file incorporates work covered by the following copyright and
 * permission notice:
 *
 *      Copyright 2013-2021 MultiMC Contributors
 *
 *      Licensed under the Apache License, Version 2.0 (the "License");
 *      you may not use this file except in compliance with the License.
 *      You may obtain a copy of the License at
 *
 *          http://www.apache.org/licenses/LICENSE-2.0
 *
 *      Unless required by applicable law or agreed to in writing, software
 *      distributed under the License is distributed on an "AS IS" BASIS,
 *      WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
 *      See the License for the specific language governing permissions and
 *      limitations under the License.
 */

#include <QLabel>
#include <QPaintEvent>
#include <QPainter>
#include <QRectF>
#include <QResizeEvent>
#include <QStyleOption>
#include <QStyle>
#include <QRect>
#include <QSizePolicy>
#include "LabeledToolButton.h"
#include "ui/themes/ThemeUtils.h"

/*
 *
 *  Tool Button with a label on it, instead of the normal text rendering
 *
 */

LabeledToolButton::LabeledToolButton(QWidget* parent)
    : QToolButton(parent), m_label(new QLabel(this))
{
    // QToolButton::setText(" ");
    m_label->setWordWrap(true);
    m_label->setMouseTracking(false);
    m_label->setAlignment(Qt::AlignCenter);
    m_label->setTextInteractionFlags(Qt::NoTextInteraction);
    // somehow, this makes word wrap work in the QLabel. yay.
    // m_label->setMinimumWidth(100);
}

QString LabeledToolButton::text() const
{
    return m_label->text();
}

void LabeledToolButton::setText(const QString& text)
{
    m_label->setText(text);
}

void LabeledToolButton::setIcon(QIcon icon)
{
    m_icon = icon;
    resetIcon();
}

void LabeledToolButton::setAccentColor(const QColor& color)
{
    if (m_accent_color == color)
    {
        return;
    }
    m_accent_color = color;
    update();
}

void LabeledToolButton::paintEvent(QPaintEvent* event)
{
    QToolButton::paintEvent(event);

    if (!m_accent_color.isValid() || !isEnabled() ||
        ThemeUtils::isHighContrast())
    {
        return;
    }

    const QRectF area = QRectF(rect()).adjusted(2.0, 2.0, -2.0, -2.0);
    if (area.width() <= 6.0 || area.height() <= 6.0)
    {
        return;
    }

    const bool dark = ThemeUtils::isDarkPalette(palette());
    const bool rtl = layoutDirection() == Qt::RightToLeft;

    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing, true);

    QColor wash = m_accent_color;
    wash.setAlpha(dark ? 30 : 22);
    painter.setPen(Qt::NoPen);
    painter.setBrush(wash);
    painter.drawRoundedRect(area, 6.0, 6.0);

    QColor bar = m_accent_color;
    bar.setAlpha(dark ? 210 : 190);
    constexpr qreal bar_w = 3.0;
    const qreal bar_x = rtl ? (area.right() - bar_w - 1.0) : (area.left() + 1.0);
    const QRectF bar_rect(bar_x, area.top() + 4.0, bar_w,
                          qMax(qreal(4.0), area.height() - 8.0));
    painter.setBrush(bar);
    painter.drawRoundedRect(bar_rect, 1.5, 1.5);
}

/*!
    \reimp
*/
QSize LabeledToolButton::sizeHint() const
{
    /*
    Q_D(const QToolButton);
    if (d->sizeHint.isValid())
        return d->sizeHint;
    */
    ensurePolished();

    QStyleOptionToolButton option;
    initStyleOption(&option);
    const QSize label_size = m_label->sizeHint();
    int button_width = label_size.width();
    const int button_height = label_size.height();

    option.rect.setSize(QSize(
        button_width,
        button_height));  // PM_MenuButtonIndicator depends on the height
    if (popupMode() == MenuButtonPopup)
    {
        button_width += style()->pixelMetric(QStyle::PM_MenuButtonIndicator,
                                             &option, this);
    }

    return style()->sizeFromContents(QStyle::CT_ToolButton, &option,
                                     QSize(button_width, button_height), this);
}

void LabeledToolButton::resizeEvent(QResizeEvent* event)
{
    m_label->setGeometry(QRect(4, 4, width() - 8, height() - 8));
    if (!m_icon.isNull())
    {
        resetIcon();
    }
    QWidget::resizeEvent(event);
}

void LabeledToolButton::resetIcon()
{
    const auto icon_size = m_icon.actualSize(QSize(160, 80));
    if (icon_size.isEmpty())
    {
        m_label->setPixmap(QPixmap());
        return;
    }
    const float icon_width = static_cast<float>(icon_size.width());
    const float icon_height = static_cast<float>(icon_size.height());
    const float aspect_ratio = icon_width / icon_height;
    // FIXME: hardcoded max size of 160x80
    int scaled_width = static_cast<int>(80.0f * aspect_ratio);
    if (scaled_width > 160)
    {
        scaled_width = 160;
    }
    const QSize scaled_size(scaled_width, 80);
    const auto pixmap = ThemeUtils::renderCrispIconPixmap(
        m_icon, scaled_size, devicePixelRatioF());
    m_label->setPixmap(pixmap);
    m_label->setMinimumHeight(80);
    m_label->setSizePolicy(QSizePolicy::MinimumExpanding,
                           QSizePolicy::Preferred);
}

#include "moc_LabeledToolButton.cpp"
