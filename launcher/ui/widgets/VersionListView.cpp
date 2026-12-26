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

#include <QApplication>
#include <QPainter>
#include <QPaintEvent>
#include <QFont>
#include <QRect>
#include <QColor>
#include <QPalette>
#include <QBrush>
#include "VersionListView.h"

using namespace Qt::StringLiterals;

VersionListView::VersionListView(QWidget* parent) : QTreeView(parent)
{
    m_emptyString = tr("No versions are currently available.");
}

int VersionListView::itemCount() const
{
    return model() ? model()->rowCount(rootIndex()) : 0;
}

void VersionListView::rowsInserted(const QModelIndex& parent, int start,
                                   int end)
{
    QTreeView::rowsInserted(parent, start, end);
    updateEmptyViewPort();
}

void VersionListView::setModel(QAbstractItemModel* model)
{
    if (auto* old_model = this->model())
    {
        disconnect(old_model, &QAbstractItemModel::rowsRemoved, this,
                   &VersionListView::updateEmptyViewPort);
        disconnect(old_model, &QAbstractItemModel::layoutChanged, this,
                   &VersionListView::updateEmptyViewPort);
    }
    QTreeView::setModel(model);
    if (model)
    {
        connect(model, &QAbstractItemModel::rowsRemoved, this,
                &VersionListView::updateEmptyViewPort);
        connect(model, &QAbstractItemModel::layoutChanged, this,
                &VersionListView::updateEmptyViewPort);
    }
    updateEmptyViewPort();
}

void VersionListView::reset()
{
    QTreeView::reset();
    updateEmptyViewPort();
}

void VersionListView::setEmptyString(const QString& text)
{
    m_emptyString = text;
    updateEmptyViewPort();
}

void VersionListView::setEmptyErrorString(const QString& text)
{
    m_emptyErrorString = text;
    updateEmptyViewPort();
}

void VersionListView::setEmptyMode(VersionListView::EmptyMode mode)
{
    m_emptyMode = mode;
    updateEmptyViewPort();
}

void VersionListView::updateEmptyViewPort()
{
#ifndef QT_NO_ACCESSIBILITY
    setAccessibleDescription(currentEmptyString());
#endif /* !QT_NO_ACCESSIBILITY */

    if (itemCount() == 0)
    {
        viewport()->update();
    }
}

void VersionListView::paintEvent(QPaintEvent* event)
{
    if (itemCount() > 0)
    {
        QTreeView::paintEvent(event);
    }
    else
    {
        paintInfoLabel(event);
    }
}

QString VersionListView::currentEmptyString() const
{
    if (itemCount() > 0)
    {
        return QString();
    }
    switch (m_emptyMode)
    {
        default:
        case VersionListView::Empty:
            return QString();
        case VersionListView::String:
            return m_emptyString;
        case VersionListView::ErrorString:
            return m_emptyErrorString;
    }
}

void VersionListView::paintInfoLabel(QPaintEvent* event) const
{
    const QString empty_string = currentEmptyString();
    if (empty_string.isEmpty())
    {
        return;
    }

    // calculate the rect for the overlay
    QPainter painter(viewport());
    painter.setRenderHint(QPainter::Antialiasing, true);
    QFont font(u"sans"_s, 20);
    font.setBold(true);

    QRect bounds = viewport()->geometry();
    bounds.moveTop(0);
    QRect inner_bounds = bounds;
    inner_bounds.adjust(10, 10, -10, -10);

    const QColor background =
        QApplication::palette().color(QPalette::WindowText);
    QColor foreground = QApplication::palette().color(QPalette::Base);
    foreground.setAlpha(190);
    painter.setFont(font);
    const auto font_metrics = painter.fontMetrics();
    auto text_rect = font_metrics.boundingRect(
        inner_bounds, Qt::AlignHCenter | Qt::TextWordWrap, empty_string);
    text_rect.moveCenter(bounds.center());

    auto wrap_rect = text_rect;
    wrap_rect.adjust(-10, -10, 10, 10);

    // check if we are allowed to draw in our area
    if (!event->rect().intersects(wrap_rect))
    {
        return;
    }

    painter.setBrush(QBrush(background));
    painter.setPen(foreground);
    painter.drawRoundedRect(wrap_rect, 5.0, 5.0);

    painter.setPen(foreground);
    painter.setFont(font);
    painter.drawText(text_rect, Qt::AlignHCenter | Qt::TextWordWrap,
                     empty_string);
}

#include "moc_VersionListView.cpp"
