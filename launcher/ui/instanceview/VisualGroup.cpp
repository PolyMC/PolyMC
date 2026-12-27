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

#include <QApplication>
#include <QColor>
#include <QCoreApplication>
#include <QDebug>
#include <QFont>
#include <QFontMetrics>
#include <QModelIndex>
#include <QPainter>
#include <QPointF>
#include <QSize>
#include <QSizeF>
#include <QStyle>
#include <QtMath>
#include <utility>

#include "InstanceView.h"
#include "ui/themes/ThemeUtils.h"

using namespace Qt::StringLiterals;

namespace
{
constexpr int k_group_chevron_box = 14;
constexpr int k_group_h_pad = 4;
constexpr int k_group_chevron_text_gap = 5;
constexpr int k_group_text_count_gap = 6;
constexpr int k_group_rule_gap = 10;

QString displayGroupTitle(const QString& title)
{
    if (title.isEmpty())
    {
        return QCoreApplication::translate("VisualGroup", "Ungrouped");
    }
    return title;
}

QFont groupTitleFont(const QFont& base)
{
    QFont font(base);
    font.setWeight(QFont::DemiBold);
    return font;
}

QString formatGroupCount(int count)
{
    if (count <= 0)
    {
        return {};
    }
    return u"(%1)"_s.arg(count);
}

int groupHeaderClusterWidth(const QString& title, int count, const QFont& base)
{
    const QFont title_font = groupTitleFont(base);
    const QFontMetrics title_metrics(title_font);
    const QFontMetrics count_metrics(base);

    const QString shown_title = displayGroupTitle(title);
    const QString count_text = formatGroupCount(count);
    const int title_width = title_metrics.horizontalAdvance(shown_title);
    const int count_width =
        count_text.isEmpty()
            ? 0
            : (k_group_text_count_gap +
               count_metrics.horizontalAdvance(count_text));
    return k_group_h_pad + k_group_chevron_box + k_group_chevron_text_gap +
           title_width + count_width + k_group_h_pad;
}
}  // namespace

VisualGroup::VisualGroup(const QString& text, InstanceView* view)
    : view(view), text(text), collapsed(false), m_show_header(true)
{
}

VisualGroup::VisualGroup(const VisualGroup* other)
    : view(other->view),
      text(other->text),
      collapsed(other->collapsed),
      m_show_header(other->m_show_header),
      m_item_count(other->m_item_count)
{
}

void VisualGroup::update()
{
    update(items());
}

void VisualGroup::update(const QList<QModelIndex>& indices)
{
    m_item_count = static_cast<int>(indices.size());
    const int items_per_row = qMax(1, view->itemsPerRow());

    const int row_count =
        qMax(1, qCeil(static_cast<qreal>(indices.size()) /
                      static_cast<qreal>(items_per_row)));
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
            offset_from_top += max_row_height + rowGap();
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

QRect VisualGroup::headerRect() const
{
    const int width = qMax(0, view->viewport()->width() - view->m_leftMargin -
                                  view->m_rightMargin);
    return QRect(view->m_leftMargin, verticalPosition(), width, headerHeight());
}

int VisualGroup::itemCount() const
{
    return m_item_count;
}

VisualGroup::HitResults VisualGroup::hitScan(const QPoint& pos) const
{
    VisualGroup::HitResults results = VisualGroup::NoHit;
    const int y_start = verticalPosition();
    const int body_start = y_start + headerHeight();
    const int body_end =
        body_start + contentHeight() + effectiveHeaderGap();
    const int y = pos.y();
    if (y < y_start)
    {
        results = VisualGroup::NoHit;
    }
    else if (m_show_header && y < body_start)
    {
        results = VisualGroup::HeaderHit;
        const QFont base_font(view ? view->font() : QApplication::font());
        const QRect hdr = headerRect();
        const int cluster_w = qMin(
            hdr.width(), groupHeaderClusterWidth(text, m_item_count, base_font));
        const QRect toggle_rect =
            (view && view->layoutDirection() == Qt::RightToLeft)
                ? QRect(hdr.right() - cluster_w + 1, hdr.top(), cluster_w,
                        hdr.height())
                : QRect(hdr.left(), hdr.top(), cluster_w, hdr.height());
        if (toggle_rect.contains(pos))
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
    if (!m_show_header)
    {
        return;
    }

    painter->save();
    painter->setRenderHint(QPainter::Antialiasing, false);

    const QRect header_rect(option.rect.left(), option.rect.top(),
                            option.rect.width(), headerHeight());
    const bool rtl = option.direction == Qt::RightToLeft;
    const bool hovered = option.state.testFlag(QStyle::State_MouseOver);
    const bool high_contrast = ThemeUtils::isHighContrast();
    const QStyle* style =
        option.widget ? option.widget->style() : QApplication::style();

    const QFont title_font = groupTitleFont(option.font);
    const QFontMetrics title_metrics(title_font);
    const QFontMetrics count_metrics(option.font);

    const QString shown_title = displayGroupTitle(text);
    const QString count_text = formatGroupCount(m_item_count);
    const int count_w = count_text.isEmpty()
                            ? 0
                            : count_metrics.horizontalAdvance(count_text);
    const int max_title_w = qMax(
        0, header_rect.width() - k_group_h_pad * 2 - k_group_chevron_box -
               k_group_chevron_text_gap -
               (count_w > 0 ? (k_group_text_count_gap + count_w) : 0));
    const QString elided_title =
        title_metrics.elidedText(shown_title, Qt::ElideRight, max_title_w);
    const int title_w = title_metrics.horizontalAdvance(elided_title);

    const int cluster_w = qMin(
        header_rect.width(),
        k_group_h_pad + k_group_chevron_box + k_group_chevron_text_gap +
            title_w + (count_w > 0 ? (k_group_text_count_gap + count_w) : 0) +
            k_group_h_pad);

    const QRect cluster_rect =
        rtl ? QRect(header_rect.right() - cluster_w + 1, header_rect.top() + 1,
                    cluster_w, header_rect.height() - 2)
            : QRect(header_rect.left(), header_rect.top() + 1, cluster_w,
                    header_rect.height() - 2);

    const QColor text_color = option.palette.color(QPalette::Text);

    // Subtle hover backdrop on the clickable header label
    if (hovered)
    {
        if (high_contrast)
        {
            const QColor border = option.palette.color(QPalette::Highlight);
            painter->fillRect(cluster_rect,
                              option.palette.brush(QPalette::Window));
            if (cluster_rect.width() > 2 && cluster_rect.height() > 2)
            {
                painter->fillRect(cluster_rect.left(), cluster_rect.top(),
                                  cluster_rect.width(), 1, border);
                painter->fillRect(cluster_rect.left(), cluster_rect.bottom(),
                                  cluster_rect.width(), 1, border);
                painter->fillRect(cluster_rect.left(), cluster_rect.top() + 1,
                                  1, cluster_rect.height() - 2, border);
                painter->fillRect(cluster_rect.right(), cluster_rect.top() + 1,
                                  1, cluster_rect.height() - 2, border);
            }
        }
        else
        {
            QColor hover_fill = text_color;
            hover_fill.setAlpha(ThemeUtils::isDarkPalette(option.palette) ? 16
                                                                          : 12);
            painter->fillRect(cluster_rect, hover_fill);
        }
    }

    // Native style disclosure chevron
    const int chevron_x =
        rtl ? (cluster_rect.right() - k_group_h_pad - k_group_chevron_box + 1)
            : (cluster_rect.left() + k_group_h_pad);
    const int chevron_y =
        cluster_rect.top() + (cluster_rect.height() - k_group_chevron_box) / 2;
    const QRect chevron_rect(chevron_x, chevron_y, k_group_chevron_box,
                             k_group_chevron_box);

    QStyleOption arrow_opt;
    arrow_opt.rect = chevron_rect.adjusted(2, 2, -2, -2);
    arrow_opt.palette = option.palette;
    arrow_opt.state = option.state | QStyle::State_Enabled;
    if (!high_contrast && !hovered)
    {
        QColor muted_arrow = text_color;
        muted_arrow.setAlpha(165);
        arrow_opt.palette.setColor(QPalette::ButtonText, muted_arrow);
        arrow_opt.palette.setColor(QPalette::WindowText, muted_arrow);
        arrow_opt.palette.setColor(QPalette::Text, muted_arrow);
    }
    const QStyle::PrimitiveElement arrow_element =
        collapsed ? (rtl ? QStyle::PE_IndicatorArrowLeft
                         : QStyle::PE_IndicatorArrowRight)
                  : QStyle::PE_IndicatorArrowDown;
    style->drawPrimitive(arrow_element, &arrow_opt, painter, option.widget);

    // Group title
    const int title_x =
        rtl ? (chevron_rect.left() - k_group_chevron_text_gap - title_w)
            : (chevron_rect.right() + 1 + k_group_chevron_text_gap);
    const QRect title_rect(title_x, cluster_rect.top(), title_w,
                           cluster_rect.height());
    QColor title_pen = text_color;
    if (!high_contrast && !hovered)
    {
        title_pen.setAlpha(220);
    }
    painter->setFont(title_font);
    painter->setPen(title_pen);
    painter->drawText(title_rect, Qt::AlignVCenter | Qt::AlignLeft,
                      elided_title);

    // Quiet plain-text item count (no bubble/pill)
    if (!count_text.isEmpty() && count_w > 0)
    {
        const int count_x =
            rtl ? (title_rect.left() - k_group_text_count_gap - count_w)
                : (title_rect.right() + 1 + k_group_text_count_gap);
        const QRect count_rect(count_x, cluster_rect.top(), count_w,
                               cluster_rect.height());
        QColor count_pen = text_color;
        if (!high_contrast)
        {
            count_pen.setAlpha(128);
        }
        painter->setFont(option.font);
        painter->setPen(count_pen);
        painter->drawText(count_rect, Qt::AlignVCenter | Qt::AlignLeft,
                          count_text);
    }

    // Subtle 1px horizontal hairline rule
    const int rule_start = rtl ? header_rect.left()
                               : (cluster_rect.right() + 1 + k_group_rule_gap);
    const int rule_end = rtl ? (cluster_rect.left() - k_group_rule_gap)
                             : header_rect.right();
    if (rule_end > rule_start + 8)
    {
        const qreal mid_y = header_rect.top() + header_rect.height() * 0.5;
        QColor rule_color = high_contrast ? option.palette.color(QPalette::Mid)
                                          : text_color;
        if (!high_contrast)
        {
            rule_color.setAlpha(ThemeUtils::isDarkPalette(option.palette) ? 26
                                                                          : 20);
        }
        painter->setPen(QPen(rule_color, 1.0));
        painter->drawLine(QPointF(rule_start, mid_y), QPointF(rule_end, mid_y));
    }

    painter->restore();
}

int VisualGroup::totalHeight() const
{
    if (!m_show_header)
    {
        return contentHeight();
    }
    if (collapsed)
    {
        return headerHeight();
    }
    return headerHeight() + headerContentGap() + contentHeight();
}

int VisualGroup::headerHeight() const
{
    if (!m_show_header)
    {
        return 0;
    }
    const QFont font =
        groupTitleFont(view ? view->font() : QApplication::font());
    const QFontMetrics font_metrics(font);
    return qMax(24, font_metrics.height() + 8);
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
