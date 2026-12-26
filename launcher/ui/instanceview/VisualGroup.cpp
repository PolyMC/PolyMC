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

#include "VisualGroup.h"
#include "Logging.h"

#include <QModelIndex>
#include <QPainter>
#include <QtMath>
#include <QApplication>
#include <QDebug>
#include <QColor>
#include <QFont>
#include <QFontMetrics>
#include <QLinearGradient>
#include <QPointF>
#include <QRectF>
#include <QSize>
#include <QSizeF>
#include <utility>

#include "InstanceView.h"

VisualGroup::VisualGroup(const QString& text, InstanceView* view)
    : view(view), text(text), collapsed(false)
{
}

VisualGroup::VisualGroup(const VisualGroup* other)
    : view(other->view), text(other->text), collapsed(other->collapsed)
{
}

void VisualGroup::update()
{
    update(items());
}

void VisualGroup::update(const QList<QModelIndex>& indices)
{
    const int items_per_row = qMax(1, view->itemsPerRow());

    const int row_count =
        qMax(1, qCeil((qreal)indices.size() / (qreal)items_per_row));
    rows = QVector<VisualRow>(row_count);

    QStyleOptionViewItem view_item_option;
    view->initViewItemOption(&view_item_option);

    int max_row_height = 0;
    int position_in_row = 0;
    int current_row = 0;
    int offset_from_top = 0;
    for (const auto& item : indices)
    {
        if (position_in_row == items_per_row)
        {
            rows[current_row].height = max_row_height;
            rows[current_row].top = offset_from_top;
            current_row++;
            offset_from_top += max_row_height + 5;
            position_in_row = 0;
            max_row_height = 0;
        }

        const int item_height =
            view->itemDelegate()->sizeHint(view_item_option, item).height();
        if (item_height > max_row_height)
        {
            max_row_height = item_height;
        }
        rows[current_row].items.append(item);
        position_in_row++;
    }
    rows[current_row].height = max_row_height;
    rows[current_row].top = offset_from_top;
}

QPair<int, int> VisualGroup::positionOf(const QModelIndex& index) const
{
    int y = 0;
    for (const auto& row : rows)
    {
        for (int x = 0; x < row.items.size(); x++)
        {
            if (row.items[x] == index)
            {
                return qMakePair(x, y);
            }
        }
        y++;
    }
    qCWarning(lcLauncher) << "Item" << index.row()
               << index.data(Qt::DisplayRole).toString()
               << "not found in visual group" << text;
    return qMakePair(0, 0);
}

int VisualGroup::rowTopOf(const QModelIndex& index) const
{
    const auto position = positionOf(index);
    if (position.second < 0 || position.second >= rows.size())
    {
        return 0;
    }
    return rows[position.second].top;
}

int VisualGroup::rowHeightOf(const QModelIndex& index) const
{
    const auto position = positionOf(index);
    if (position.second < 0 || position.second >= rows.size())
    {
        return 0;
    }
    return rows[position.second].height;
}

VisualGroup::HitResults VisualGroup::hitScan(const QPoint& pos) const
{
    VisualGroup::HitResults results = VisualGroup::NoHit;
    const int y_start = verticalPosition();
    const int body_start = y_start + headerHeight();
    const int body_end =
        body_start + contentHeight() + 5;  // FIXME: wtf is this 5?
    const int y = pos.y();
    // int x = pos.x();
    if (y < y_start)
    {
        results = VisualGroup::NoHit;
    }
    else if (y < body_start)
    {
        results = VisualGroup::HeaderHit;
        const int collapse_size = headerHeight() - 4;

        // the icon
        const QRect icon_rect(view->m_leftMargin + 2, 2 + y_start,
                              collapse_size, collapse_size);
        if (icon_rect.contains(pos))
        {
            results |= VisualGroup::CheckboxHit;
        }
    }
    else if (y < body_end)
    {
        results |= VisualGroup::BodyHit;
    }
    return results;
}

void VisualGroup::drawHeader(QPainter* painter,
                             const QStyleOptionViewItem& option) const
{
    painter->setRenderHint(QPainter::Antialiasing);

    const QRect option_rect = option.rect;
    QFont font(QApplication::font());
    font.setBold(true);
    const QFontMetrics font_metrics(font);

    QColor outline_color = option.palette.text().color();
    outline_color.setAlphaF(0.35f);

    // BEGIN: top left corner
    {
        painter->save();
        painter->setPen(outline_color);
        const QPointF top_left(option_rect.topLeft());
        QRectF arc(top_left, QSizeF(4, 4));
        arc.translate(0.5, 0.5);
        painter->drawArc(arc, 1440, 1440);
        painter->restore();
    }
    // END: top left corner

    // BEGIN: left vertical line
    {
        QPoint start(option_rect.topLeft());
        start.ry() += 3;
        QPoint vertical_grad_bottom(option_rect.topLeft());
        vertical_grad_bottom.ry() += font_metrics.height() + 5;
        QLinearGradient gradient(start, vertical_grad_bottom);
        gradient.setColorAt(0, outline_color);
        gradient.setColorAt(1, Qt::transparent);
        painter->fillRect(QRect(start, QSize(1, font_metrics.height() + 5)),
                          gradient);
    }
    // END: left vertical line

    // BEGIN: horizontal line
    {
        QPoint start(option_rect.topLeft());
        start.rx() += 3;
        painter->fillRect(QRect(start, QSize(option_rect.width() - 6, 1)),
                          outline_color);
    }
    // END: horizontal line

    // BEGIN: top right corner
    {
        painter->save();
        painter->setPen(outline_color);
        QPointF top_right(option_rect.topRight());
        top_right.rx() -= 4;
        QRectF arc(top_right, QSizeF(4, 4));
        arc.translate(0.5, 0.5);
        painter->drawArc(arc, 0, 1440);
        painter->restore();
    }
    // END: top right corner

    // BEGIN: right vertical line
    {
        QPoint start(option_rect.topRight());
        start.ry() += 3;
        QPoint vertical_grad_bottom(option_rect.topRight());
        vertical_grad_bottom.ry() += font_metrics.height() + 5;
        QLinearGradient gradient(start, vertical_grad_bottom);
        gradient.setColorAt(0, outline_color);
        gradient.setColorAt(1, Qt::transparent);
        painter->fillRect(QRect(start, QSize(1, font_metrics.height() + 5)),
                          gradient);
    }
    // END: right vertical line

    // BEGIN: checkboxy thing
    {
        painter->save();
        painter->setRenderHint(QPainter::Antialiasing, false);
        painter->setFont(font);
        QColor pen_color(option.palette.text().color());
        pen_color.setAlphaF(0.6f);
        painter->setPen(pen_color);
        QRect icon_sub_rect(option.rect);
        icon_sub_rect.setTop(icon_sub_rect.top() + 7);
        icon_sub_rect.setLeft(icon_sub_rect.left() + 7);

        const int sizing = font_metrics.height();
        const int even = ((sizing - 1) % 2);

        icon_sub_rect.setHeight(sizing - even);
        icon_sub_rect.setWidth(sizing - even);
        painter->drawRect(icon_sub_rect);

        /*
        if(collapsed)
            painter->drawText(icon_sub_rect, Qt::AlignHCenter | Qt::AlignVCenter,
        "+"); else painter->drawText(icon_sub_rect, Qt::AlignHCenter |
        Qt::AlignVCenter, "-");
        */
        painter->setBrush(option.palette.text());
        painter->fillRect(icon_sub_rect.x(),
                          icon_sub_rect.y() + icon_sub_rect.height() / 2,
                          icon_sub_rect.width(), 2, pen_color);
        if (collapsed)
        {
            painter->fillRect(icon_sub_rect.x() + icon_sub_rect.width() / 2,
                              icon_sub_rect.y(), 2, icon_sub_rect.height(),
                              pen_color);
        }

        painter->restore();
    }
    // END: checkboxy thing

    // BEGIN: text
    {
        QRect text_rect(option.rect);
        text_rect.setTop(text_rect.top() + 7);
        text_rect.setLeft(text_rect.left() + 7 + font_metrics.height() + 7);
        text_rect.setHeight(font_metrics.height());
        text_rect.setRight(text_rect.right() - 7);

        painter->save();
        painter->setFont(font);
        QColor pen_color(option.palette.text().color());
        pen_color.setAlphaF(0.6f);
        painter->setPen(pen_color);
        painter->drawText(text_rect, Qt::AlignLeft | Qt::AlignVCenter, text);
        painter->restore();
    }
    // END: text
}

int VisualGroup::totalHeight() const
{
    return headerHeight() + 5 + contentHeight();  // FIXME: wtf is that '5'?
}

int VisualGroup::headerHeight() const
{
    QFont font(QApplication::font());
    font.setBold(true);
    const QFontMetrics font_metrics(font);

    const int height = font_metrics.height() + 1 /* 1 pixel-width gradient */
                       + 11 /* top and bottom separation */;
    return height;
    /*
    int raw = view->viewport()->fontMetrics().height() + 4;
    // add english. maybe. depends on font height.
    if (raw % 2 == 0)
        raw++;
    return std::min(raw, 25);
    */
}

int VisualGroup::contentHeight() const
{
    if (collapsed || rows.isEmpty())
    {
        return 0;
    }
    const auto& last = rows[numRows() - 1];
    return last.top + last.height;
}

int VisualGroup::numRows() const
{
    return rows.size();
}

int VisualGroup::verticalPosition() const
{
    return m_verticalPosition;
}

QList<QModelIndex> VisualGroup::items() const
{
    QList<QModelIndex> indices;
    for (int i = 0; i < view->model()->rowCount(); ++i)
    {
        const QModelIndex index = view->model()->index(i, 0);
        if (index.data(InstanceViewRoles::GroupRole).toString() == text)
        {
            indices.append(index);
        }
    }
    return indices;
}
