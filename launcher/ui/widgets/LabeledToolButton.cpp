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
    m_label->setObjectName(QStringLiteral("label"));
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
#ifndef QT_NO_ACCESSIBILITY
    setAccessibleName(text);
#endif
    updateGeometry();
}

void LabeledToolButton::setIcon(QIcon icon)
{
    m_icon = icon;
    resetIcon();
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
    int button_height = label_size.height();
    if (m_icon.isNull())
    {
        // Cap unwrapped text width so long instance names wrap instead of
        // stretching the vertical sidebar and MainWindow minimum width.
        const int max_text_width =
            qMax(120, m_label->fontMetrics().averageCharWidth() * 20);
        if (button_width > max_text_width)
        {
            button_width = max_text_width;
            if (m_label->hasHeightForWidth())
            {
                button_height = qMax(
                    button_height,
                    m_label->heightForWidth(qMax(1, button_width - 8)) + 8);
            }
        }
    }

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

QSize LabeledToolButton::minimumSizeHint() const
{
    const QSize hint = sizeHint();
    if (m_icon.isNull())
    {
        return QSize(0, hint.height());
    }
    return hint;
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
