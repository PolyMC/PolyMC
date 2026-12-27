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

#include "InstanceView.h"

#include <QPainter>
#include <QApplication>
#include <QtMath>
#include <QMouseEvent>
#include <QPaintEvent>
#include <QListView>
#include <QPersistentModelIndex>
#include <QDrag>
#include <QMimeData>
#include <QCache>
#include <QScrollBar>
#include <QAccessible>
#include <QDropEvent>
#include <QDragEnterEvent>
#include <QDragMoveEvent>
#include <QMap>
#include <QGuiApplication>
#include <QStyle>
#include <QStyleHints>
#include <QStyleOption>

#include "VisualGroup.h"

#include <Application.h>
#include <InstanceList.h>

using namespace Qt::StringLiterals;

template <typename T>
bool listsIntersect(const QList<T>& first, const QList<T>& second)
{
    for (const auto& item : first)
    {
        if (second.contains(item))
        {
            return true;
        }
    }
    return false;
}

InstanceView::InstanceView(QWidget* parent) : QAbstractItemView(parent)
{
    setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    setVerticalScrollBarPolicy(Qt::ScrollBarAsNeeded);
    setAcceptDrops(true);
    setAutoScroll(true);
    setMouseTracking(true);
    viewport()->setMouseTracking(true);
#ifndef QT_NO_ACCESSIBILITY
    setAccessibleName(tr("Instances"));
#endif
}

InstanceView::~InstanceView()
{
    m_pressedCategory = nullptr;
    m_groups.clear();
}

void InstanceView::setModel(QAbstractItemModel* model)
{
    if (auto* old_model = this->model())
    {
        disconnect(old_model, &QAbstractItemModel::modelReset, this,
                   &InstanceView::modelReset);
        disconnect(old_model, &QAbstractItemModel::rowsRemoved, this,
                   &InstanceView::rowsRemoved);
        disconnect(old_model, &QAbstractItemModel::layoutChanged, this,
                   &InstanceView::modelReset);
    }
    QAbstractItemView::setModel(model);
    if (model)
    {
        connect(model, &QAbstractItemModel::modelReset, this,
                &InstanceView::modelReset);
        connect(model, &QAbstractItemModel::rowsRemoved, this,
                &InstanceView::rowsRemoved);
        connect(model, &QAbstractItemModel::layoutChanged, this,
                &InstanceView::modelReset);
    }
#ifndef QT_NO_ACCESSIBILITY
    if (QAccessible::isActive())
    {
        QAccessibleTableModelChangeEvent event(
            this, QAccessibleTableModelChangeEvent::ModelReset);
        QAccessible::updateAccessibility(&event);
    }
#endif
}

void InstanceView::dataChanged(const QModelIndex& /*topleft*/,
                               const QModelIndex& /*bottomright*/,
                               const QVector<int>& /*roles*/)
{
    scheduleDelayedItemsLayout();
}
void InstanceView::rowsInserted(const QModelIndex& /*parent*/, int start,
                                int end)
{
    scheduleDelayedItemsLayout();
#ifndef QT_NO_ACCESSIBILITY
    if (QAccessible::isActive())
    {
        QAccessibleTableModelChangeEvent event(
            this, QAccessibleTableModelChangeEvent::RowsInserted);
        event.setFirstRow(start);
        event.setLastRow(end);
        QAccessible::updateAccessibility(&event);
    }
#else
    Q_UNUSED(start);
    Q_UNUSED(end);
#endif
}

void InstanceView::rowsAboutToBeRemoved(const QModelIndex& /*parent*/,
                                        int /*start*/, int /*end*/)
{
    scheduleDelayedItemsLayout();
}

void InstanceView::modelReset()
{
    scheduleDelayedItemsLayout();
#ifndef QT_NO_ACCESSIBILITY
    if (QAccessible::isActive())
    {
        QAccessibleTableModelChangeEvent event(
            this, QAccessibleTableModelChangeEvent::ModelReset);
        QAccessible::updateAccessibility(&event);
    }
#endif
}

void InstanceView::rowsRemoved()
{
    scheduleDelayedItemsLayout();
#ifndef QT_NO_ACCESSIBILITY
    if (QAccessible::isActive())
    {
        QAccessibleTableModelChangeEvent event(
            this, QAccessibleTableModelChangeEvent::RowsRemoved);
        QAccessible::updateAccessibility(&event);
    }
#endif
}

void InstanceView::currentChanged(const QModelIndex& current,
                                  const QModelIndex& previous)
{
    QAbstractItemView::currentChanged(current, previous);
#ifndef QT_NO_ACCESSIBILITY
    if (QAccessible::isActive() && current.isValid())
    {
        QAccessibleEvent event(this, QAccessible::Focus);
        event.setChild(current.row());
        QAccessible::updateAccessibility(&event);
    }
#endif /* !QT_NO_ACCESSIBILITY */
}

class LocaleString : public QString
{
public:
    LocaleString(const QString& text) : QString(text)
    {
    }
};

inline bool operator<(const LocaleString& lhs, const LocaleString& rhs)
{
    const int result = QString::localeAwareCompare(lhs, rhs);
    return result != 0 ? result < 0 : lhs.compare(rhs) < 0;
}

void InstanceView::updateScrollbar()
{
    const int previous_scroll = verticalScrollBar()->value();
    if (m_groups.empty())
    {
        verticalScrollBar()->setRange(0, 0);
    }
    else
    {
        int total_height = 0;
        // top margin
        total_height += m_categoryMargin;
        int item_scroll = 0;
        for (const auto& category : std::as_const(m_groups))
        {
            category->m_verticalPosition = total_height;
            total_height += category->totalHeight() + m_categoryMargin;
            if (!item_scroll && category->totalHeight() != 0 &&
                category->numRows() > 0)
            {
                item_scroll = category->contentHeight() / category->numRows();
            }
        }
        // do not divide by zero
        if (item_scroll == 0)
        {
            item_scroll = 64;
        }

        total_height += m_bottomMargin;
        verticalScrollBar()->setSingleStep(item_scroll);
        const int rows_per_page = qMax(viewport()->height() / item_scroll, 1);
        verticalScrollBar()->setPageStep(rows_per_page * item_scroll);

        verticalScrollBar()->setRange(0, total_height - height());
    }

    verticalScrollBar()->setValue(
        qMin(previous_scroll, verticalScrollBar()->maximum()));
}

void InstanceView::updateGeometries()
{
    if (m_currentItemsPerRow < 1)
    {
        m_currentItemsPerRow = calculateItemsPerRow();
    }
    geometryCache.clear();

    QMap<LocaleString, QList<QModelIndex>> grouped_items;

    if (model())
    {
        const int row_count = model()->rowCount();
        for (int i = 0; i < row_count; ++i)
        {
            const QModelIndex index = model()->index(i, 0);
            const QString group_name =
                index.data(InstanceViewRoles::GroupRole).toString();
            grouped_items[group_name].append(index);
        }
    }

    std::vector<std::unique_ptr<VisualGroup>> new_groups;
    new_groups.reserve(static_cast<size_t>(grouped_items.size()));
    for (auto it = grouped_items.cbegin(); it != grouped_items.cend(); ++it)
    {
        const QString& group_name = it.key();
        const VisualGroup* existing_group = this->category(group_name);
        std::unique_ptr<VisualGroup> group;
        if (existing_group)
        {
            group = std::make_unique<VisualGroup>(existing_group);
        }
        else
        {
            group = std::make_unique<VisualGroup>(group_name, this);
            if (fVisibility)
            {
                group->collapsed = fVisibility(group_name);
            }
        }
        group->update(it.value());
        new_groups.push_back(std::move(group));
    }

    const bool hide_single_ungrouped =
        new_groups.size() == 1 && new_groups[0]->text.isEmpty();
    for (auto& group : new_groups)
    {
        group->m_show_header = !hide_single_ungrouped;
        if (!group->m_show_header)
        {
            group->collapsed = false;
        }
    }

    m_pressedCategory = nullptr;
    m_groups = std::move(new_groups);
    if (m_has_hovered_group && !category(m_hovered_group))
    {
        m_has_hovered_group = false;
        m_hovered_group.clear();
    }
    if (m_hovered_index.isValid() && isIndexHidden(m_hovered_index))
    {
        m_hovered_index = QModelIndex();
    }
    updateScrollbar();
    viewport()->update();
}

bool InstanceView::isIndexHidden(const QModelIndex& index) const
{
    const VisualGroup* group = category(index);
    if (group)
    {
        return group->collapsed;
    }
    else
    {
        return false;
    }
}

VisualGroup* InstanceView::category(const QModelIndex& index) const
{
    return category(index.data(InstanceViewRoles::GroupRole).toString());
}

VisualGroup* InstanceView::category(const QString& name) const
{
    for (const auto& group : m_groups)
    {
        if (group->text == name)
        {
            return group.get();
        }
    }
    return nullptr;
}

VisualGroup* InstanceView::categoryAt(const QPoint& pos,
                                      VisualGroup::HitResults& result) const
{
    for (const auto& group : m_groups)
    {
        result = group->hitScan(pos);
        if (result != VisualGroup::NoHit)
        {
            return group.get();
        }
    }
    result = VisualGroup::NoHit;
    return nullptr;
}

QString InstanceView::groupNameAt(const QPoint& point)
{
    executeDelayedItemsLayout();

    VisualGroup::HitResults hit_result;
    const auto* group = categoryAt(point + offset(), hit_result);
    if (group && (hit_result & (VisualGroup::HeaderHit | VisualGroup::BodyHit)))
    {
        return group->text;
    }
    return QString();
}

int InstanceView::calculateItemsPerRow() const
{
    // Always at least one, a view narrower than a single item would otherwise
    // get zero items per row
    return qMax(
        1, qFloor((qreal)(contentWidth()) / (qreal)(itemWidth() + m_spacing)));
}

int InstanceView::contentWidth() const
{
    return width() - m_leftMargin - m_rightMargin;
}

int InstanceView::itemWidth() const
{
    return m_itemWidth;
}

void InstanceView::mousePressEvent(QMouseEvent* event)
{
    executeDelayedItemsLayout();

    const QPoint visual_pos = event->pos();
    const QPoint geometry_pos = event->pos() + offset();

    const QPersistentModelIndex index = indexAt(visual_pos);

    m_pressedIndex = index;
    m_pressedAlreadySelected =
        selectionModel() && selectionModel()->isSelected(m_pressedIndex);
    m_pressedPosition = geometry_pos;

    VisualGroup::HitResults hit_result;
    m_pressedCategory = categoryAt(geometry_pos, hit_result);
    if (event->button() == Qt::LeftButton && m_pressedCategory &&
        (hit_result & VisualGroup::CheckboxHit))
    {
        setState(m_pressedCategory->collapsed ? ExpandingState
                                              : CollapsingState);
        event->accept();
        return;
    }

    if (index.isValid() && (index.flags() & Qt::ItemIsEnabled))
    {
        if (index != currentIndex())
        {
            // FIXME: better!
            m_currentCursorColumn = -1;
        }
        // we disable scrollTo for mouse press so the item doesn't change
        // position when the user is interacting with it (ie. clicking on it)
        const bool auto_scroll = hasAutoScroll();
        setAutoScroll(false);
        if (selectionModel())
        {
            selectionModel()->setCurrentIndex(index,
                                              QItemSelectionModel::NoUpdate);
        }

        setAutoScroll(auto_scroll);
        const QRect rect(visual_pos, visual_pos);
        setSelection(rect, QItemSelectionModel::ClearAndSelect);

        // signal handlers may change the model
        Q_EMIT pressed(index);
    }
    else if (selectionModel())
    {
        // Forces a finalize() even if mouse is pressed, but not on a item
        selectionModel()->select(QModelIndex(), QItemSelectionModel::Select);
    }
}

void InstanceView::mouseMoveEvent(QMouseEvent* event)
{
    executeDelayedItemsLayout();

    if (state() == ExpandingState || state() == CollapsingState)
    {
        return;
    }

    const QPoint visual_pos = event->pos();

    if (state() == DraggingState)
    {
        const QPoint top_left = m_pressedPosition - offset();
        if ((top_left - visual_pos).manhattanLength() >
            QApplication::startDragDistance())
        {
            m_pressedIndex = QModelIndex();
            if (model())
            {
                startDrag(model()->supportedDragActions());
            }
            setState(NoState);
            stopAutoScroll();
        }
        return;
    }

    if (m_pressedIndex.isValid() && (state() != DragSelectingState) &&
        (event->buttons() != Qt::NoButton) && !selectedIndexes().isEmpty())
    {
        setState(DraggingState);
        return;
    }

    if (event->buttons() == Qt::NoButton && state() == NoState)
    {
        updateHoverState(visual_pos);
        return;
    }

    if ((event->buttons() & Qt::LeftButton) && selectionModel())
    {
        setState(DragSelectingState);

        setSelection(QRect(visual_pos, visual_pos),
                     QItemSelectionModel::ClearAndSelect);
        const QModelIndex index = indexAt(visual_pos);

        // set at the end because it might scroll the view
        if (index.isValid() && (index != selectionModel()->currentIndex()) &&
            (index.flags() & Qt::ItemIsEnabled))
        {
            selectionModel()->setCurrentIndex(index,
                                              QItemSelectionModel::NoUpdate);
        }
    }
}

void InstanceView::mouseReleaseEvent(QMouseEvent* event)
{
    executeDelayedItemsLayout();

    const QPoint visual_pos = event->pos();
    const QPoint geometry_pos = event->pos() + offset();
    const QPersistentModelIndex index = indexAt(visual_pos);

    VisualGroup* pressed_category = m_pressedCategory;
    m_pressedCategory = nullptr;

    VisualGroup::HitResults hit_result;

    if (pressed_category &&
        pressed_category == categoryAt(geometry_pos, hit_result))
    {
        if (state() == ExpandingState)
        {
            pressed_category->collapsed = false;
            Q_EMIT groupStateChanged(pressed_category->text, false);

            updateGeometries();
            viewport()->update();
            event->accept();
            setState(NoState);
            return;
        }
        else if (state() == CollapsingState)
        {
            pressed_category->collapsed = true;
            Q_EMIT groupStateChanged(pressed_category->text, true);

            updateGeometries();
            viewport()->update();
            event->accept();
            setState(NoState);
            return;
        }
    }

    m_ctrlDragSelectionFlag = QItemSelectionModel::NoUpdate;

    setState(NoState);

    if (index == m_pressedIndex && index.isValid())
    {
        if (event->button() == Qt::LeftButton)
        {
            Q_EMIT clicked(index);
        }

        QStyleOptionViewItem option;
        initViewItemOption(&option);

        if (m_pressedAlreadySelected)
        {
            option.state |= QStyle::State_Selected;
        }
        if (model() && (model()->flags(index) & Qt::ItemIsEnabled) &&
            style()->styleHint(QStyle::SH_ItemView_ActivateItemOnSingleClick,
                               &option, this))
        {
            Q_EMIT activated(index);
        }
    }
}

void InstanceView::mouseDoubleClickEvent(QMouseEvent* event)
{
    executeDelayedItemsLayout();

    const QModelIndex index = indexAt(event->pos());
    if (!index.isValid() || !(index.flags() & Qt::ItemIsEnabled) ||
        (m_pressedIndex != index))
    {
        QMouseEvent press_event(
            QEvent::MouseButtonPress, event->position(),
            event->scenePosition(), event->globalPosition(), event->button(),
            event->buttons(), event->modifiers());
        mousePressEvent(&press_event);
        return;
    }
    // signal handlers may change the model
    const QPersistentModelIndex persistent = index;
    Q_EMIT doubleClicked(persistent);

    QStyleOptionViewItem option;
    initViewItemOption(&option);
    if (model() && persistent.isValid() &&
        (model()->flags(persistent) & Qt::ItemIsEnabled) &&
        !style()->styleHint(QStyle::SH_ItemView_ActivateItemOnSingleClick,
                            &option, this))
    {
        Q_EMIT activated(persistent);
    }
}

void InstanceView::leaveEvent(QEvent* event)
{
    clearHoverState();
    QAbstractItemView::leaveEvent(event);
}

bool InstanceView::viewportEvent(QEvent* event)
{
    if (event->type() == QEvent::Leave || event->type() == QEvent::HoverLeave)
    {
        clearHoverState();
    }
    return QAbstractItemView::viewportEvent(event);
}

void InstanceView::updateHoverState(const QPoint& pos)
{
    const QModelIndex new_index = indexAt(pos);
    bool new_has_group = false;
    QString new_group;
    if (!new_index.isValid())
    {
        VisualGroup::HitResults hit_result = VisualGroup::NoHit;
        const VisualGroup* group = categoryAt(pos + offset(), hit_result);
        if (group && group->m_show_header &&
            (hit_result & VisualGroup::CheckboxHit))
        {
            new_has_group = true;
            new_group = group->text;
        }
    }

    if (new_index != m_hovered_index)
    {
        const QModelIndex old_index = m_hovered_index;
        m_hovered_index = new_index;
        if (old_index.isValid())
        {
            viewport()->update(visualRect(old_index));
        }
        if (m_hovered_index.isValid())
        {
            viewport()->update(visualRect(m_hovered_index));
        }
    }

    if (new_has_group != m_has_hovered_group ||
        (new_has_group && new_group != m_hovered_group))
    {
        const bool had_group = m_has_hovered_group;
        const QString old_group_name = m_hovered_group;
        m_has_hovered_group = new_has_group;
        m_hovered_group = new_group;
        if (had_group)
        {
            if (const VisualGroup* old_group = category(old_group_name))
            {
                viewport()->update(old_group->headerRect().translated(-offset()));
            }
        }
        if (m_has_hovered_group)
        {
            if (const VisualGroup* current_group = category(m_hovered_group))
            {
                viewport()->update(
                    current_group->headerRect().translated(-offset()));
            }
        }
    }
}

void InstanceView::clearHoverState()
{
    if (m_hovered_index.isValid())
    {
        const QModelIndex old_index = m_hovered_index;
        m_hovered_index = QModelIndex();
        viewport()->update(visualRect(old_index));
    }
    if (m_has_hovered_group)
    {
        const QString old_group_name = m_hovered_group;
        m_has_hovered_group = false;
        m_hovered_group.clear();
        if (const VisualGroup* old_group = category(old_group_name))
        {
            viewport()->update(old_group->headerRect().translated(-offset()));
        }
    }
}

void InstanceView::paintEvent(QPaintEvent* event)
{
    executeDelayedItemsLayout();

    const QRect paint_rect = event->rect();

    QPainter painter(this->viewport());

    QStyleOptionViewItem option;
    initViewItemOption(&option);

    option.widget = this;

    const bool hover_enabled =
        !QGuiApplication::styleHints() ||
        QGuiApplication::styleHints()->useHoverEffects();
    const bool view_has_focus = hasFocus();

    const int viewport_width = viewport()->width();
    option.rect.setWidth(viewport_width);
    for (const auto& category : m_groups)
    {
        if (!category->m_show_header)
        {
            continue;
        }
        const int y = category->verticalPosition() - verticalOffset();
        QStyleOptionViewItem header_option = option;
        header_option.rect = QRect(
            m_leftMargin, y,
            qMax(0, viewport_width - m_leftMargin - m_rightMargin),
            category->headerHeight());
        if (!category->collapsed)
        {
            header_option.state |= QStyle::State_Open;
        }
        else
        {
            header_option.state &= ~QStyle::State_Open;
        }
        if (hover_enabled && m_has_hovered_group &&
            category->text == m_hovered_group)
        {
            header_option.state |= QStyle::State_MouseOver;
        }
        else
        {
            header_option.state &= ~QStyle::State_MouseOver;
        }
        if (paint_rect.intersects(header_option.rect))
        {
            category->drawHeader(&painter, header_option);
        }
    }

    if (!model())
    {
        return;
    }

    for (int i = 0; i < model()->rowCount(); ++i)
    {
        const QModelIndex index = model()->index(i, 0);
        if (isIndexHidden(index))
        {
            continue;
        }
        const QRect item_rect = visualRect(index);
        if (!paint_rect.intersects(item_rect))
        {
            continue;
        }
        const Qt::ItemFlags flags = index.flags();
        QStyleOptionViewItem item_option = option;
        item_option.rect = item_rect;
        item_option.features |= QStyleOptionViewItem::WrapText;
        if ((flags & Qt::ItemIsSelectable) && selectionModel() &&
            selectionModel()->isSelected(index))
        {
            item_option.state |= QStyle::State_Selected;
        }
        else
        {
            item_option.state &= ~QStyle::State_Selected;
        }
        if (view_has_focus && index == currentIndex())
        {
            item_option.state |= QStyle::State_HasFocus;
        }
        else
        {
            item_option.state &= ~QStyle::State_HasFocus;
        }
        if (hover_enabled && index == m_hovered_index)
        {
            item_option.state |= QStyle::State_MouseOver;
        }
        else
        {
            item_option.state &= ~QStyle::State_MouseOver;
        }
        if (!(flags & Qt::ItemIsEnabled))
        {
            item_option.state &= ~QStyle::State_Enabled;
        }
        itemDelegate()->paint(&painter, item_option, index);
    }

    /*
     * Drop indicators for manual reordering...
     */
#if 0
    if (!m_lastDragPosition.isNull())
    {
        std::pair<VisualGroup *, VisualGroup::HitResults> pair = rowDropPos(m_lastDragPosition);
        VisualGroup *category = pair.first;
        VisualGroup::HitResults row = pair.second;
        if (category)
        {
            int internalRow = row - category->firstItemIndex;
            QLine line;
            if (internalRow >= category->numItems())
            {
                QRect toTheRightOfRect = visualRect(category->lastItem());
                line = QLine(toTheRightOfRect.topRight(), toTheRightOfRect.bottomRight());
            }
            else
            {
                QRect toTheLeftOfRect = visualRect(model()->index(row, 0));
                line = QLine(toTheLeftOfRect.topLeft(), toTheLeftOfRect.bottomLeft());
            }
            painter.save();
            painter.setPen(QPen(Qt::black, 3));
            painter.drawLine(line);
            painter.restore();
        }
    }
#endif
}

void InstanceView::resizeEvent(QResizeEvent* /*event*/)
{
    const int new_items_per_row = calculateItemsPerRow();
    if (new_items_per_row != m_currentItemsPerRow)
    {
        m_currentCursorColumn = -1;
        m_currentItemsPerRow = new_items_per_row;
        updateGeometries();
    }
    else
    {
        updateScrollbar();
    }
}

void InstanceView::dragEnterEvent(QDragEnterEvent* event)
{
    executeDelayedItemsLayout();

    if (!isDragEventAccepted(event))
    {
        return;
    }

    m_lastDragPosition = event->position().toPoint() + offset();

    viewport()->update();
    event->accept();
}

void InstanceView::dragMoveEvent(QDragMoveEvent* event)
{
    executeDelayedItemsLayout();

    if (!isDragEventAccepted(event))
    {
        return;
    }

    m_lastDragPosition = event->position().toPoint() + offset();
    viewport()->update();
    event->accept();
}

void InstanceView::dragLeaveEvent(QDragLeaveEvent* /*event*/)
{
    executeDelayedItemsLayout();

    m_lastDragPosition = QPoint();
    viewport()->update();
}

void InstanceView::dropEvent(QDropEvent* event)
{
    executeDelayedItemsLayout();

    m_lastDragPosition = QPoint();

    stopAutoScroll();
    setState(NoState);

    const auto* mime_data = event->mimeData();

    if (event->source() == this)
    {
        if (event->possibleActions() & Qt::MoveAction)
        {
            const std::pair<VisualGroup*, VisualGroup::HitResults> drop_pos =
                rowDropPos(event->position().toPoint());
            const VisualGroup* group = drop_pos.first;
            const auto hit_result = drop_pos.second;

            if (hit_result == VisualGroup::HitResult::NoHit)
            {
                viewport()->update();
                return;
            }
            const auto instance_id = QString::fromUtf8(
                mime_data->data(u"application/x-instanceid"_s));
            auto* instance_list = APPLICATION->instances();
            instance_list->setInstanceGroup(instance_id, group->text);
            event->setDropAction(Qt::MoveAction);
            event->accept();

            updateGeometries();
            viewport()->update();
        }
        return;
    }

    // check if the action is supported
    if (!mime_data)
    {
        return;
    }

    // files dropped from outside?
    if (mime_data->hasUrls())
    {
        const auto urls = mime_data->urls();
        event->accept();
        Q_EMIT droppedURLs(urls);
    }
}

void InstanceView::startDrag(Qt::DropActions actions)
{
    executeDelayedItemsLayout();

    if (!model() || !selectionModel())
    {
        return;
    }

    const QModelIndexList indexes = selectionModel()->selectedIndexes();
    if (indexes.count() == 0)
    {
        return;
    }

    QMimeData* mime_data = model()->mimeData(indexes);
    if (!mime_data)
    {
        return;
    }
    QRect rect;
    const QPixmap pixmap = renderToPixmap(indexes, &rect);
    auto* drag = new QDrag(this);
    drag->setPixmap(pixmap);
    drag->setMimeData(mime_data);
    drag->setHotSpot(m_pressedPosition - rect.topLeft());
    Qt::DropAction default_drop_action = Qt::IgnoreAction;
    if (this->defaultDropAction() != Qt::IgnoreAction &&
        (actions & this->defaultDropAction()))
    {
        default_drop_action = this->defaultDropAction();
    }
    /*auto action = */
    drag->exec(actions, default_drop_action);
}

QRect InstanceView::visualRect(const QModelIndex& index) const
{
    return geometryRect(index).translated(-offset());
}

QRect InstanceView::geometryRect(const QModelIndex& index) const
{
    const_cast<InstanceView*>(this)->executeDelayedItemsLayout();

    if (!index.isValid() || isIndexHidden(index) || index.column() > 0)
    {
        return QRect();
    }

    const int row = index.row();
    if (geometryCache.contains(row))
    {
        return *geometryCache[row];
    }

    const VisualGroup* group = category(index);
    if (!group)
    {
        return QRect();
    }
    const QPair<int, int> pos = group->positionOf(index);
    const int x = pos.first;
    const int row_top = (pos.second >= 0 && pos.second < group->rows.size())
                            ? group->rows[pos.second].top
                            : 0;

    QStyleOptionViewItem option;
    initViewItemOption(&option);

    QRect out;
    out.setTop(group->verticalPosition() + group->headerHeight() +
               group->effectiveHeaderGap() + row_top);
    out.setLeft(m_leftMargin + x * (itemWidth() + m_spacing));
    out.setSize(itemDelegate()->sizeHint(option, index));
    geometryCache.insert(row, new QRect(out));
    return out;
}

QModelIndex InstanceView::indexAt(const QPoint& point) const
{
    const_cast<InstanceView*>(this)->executeDelayedItemsLayout();

    if (!model())
    {
        return QModelIndex();
    }

    for (int i = 0; i < model()->rowCount(); ++i)
    {
        QModelIndex index = model()->index(i, 0);
        if (visualRect(index).contains(point))
        {
            return index;
        }
    }
    return QModelIndex();
}

void InstanceView::setSelection(
    const QRect& rect, const QItemSelectionModel::SelectionFlags commands)
{
    executeDelayedItemsLayout();

    if (!model() || !selectionModel())
    {
        return;
    }

    for (int i = 0; i < model()->rowCount(); ++i)
    {
        const QModelIndex index = model()->index(i, 0);
        const QRect item_rect = visualRect(index);
        if (item_rect.intersects(rect))
        {
            selectionModel()->select(index, commands);
            viewport()->update(item_rect);
        }
    }
}

QPixmap InstanceView::renderToPixmap(const QModelIndexList& indices,
                                     QRect* bounds) const
{
    Q_ASSERT(bounds);
    const auto paint_pairs = draggablePaintPairs(indices, bounds);
    if (paint_pairs.isEmpty())
    {
        return QPixmap();
    }
    QPixmap pixmap(bounds->size());
    pixmap.fill(Qt::transparent);
    QPainter painter(&pixmap);

    QStyleOptionViewItem option;
    initViewItemOption(&option);

    option.state |= QStyle::State_Selected;
    for (int j = 0; j < paint_pairs.count(); ++j)
    {
        option.rect = paint_pairs.at(j).first.translated(-bounds->topLeft());
        const QModelIndex& current = paint_pairs.at(j).second;
        itemDelegate()->paint(&painter, option, current);
    }
    return pixmap;
}

QList<std::pair<QRect, QModelIndex>> InstanceView::draggablePaintPairs(
    const QModelIndexList& indices, QRect* bounds) const
{
    Q_ASSERT(bounds);
    QRect& rect = *bounds;
    QList<std::pair<QRect, QModelIndex>> result;
    for (int i = 0; i < indices.count(); ++i)
    {
        const QModelIndex& index = indices.at(i);
        const QRect current = geometryRect(index);
        result += std::make_pair(current, index);
        rect |= current;
    }
    return result;
}

bool InstanceView::isDragEventAccepted(const QDropEvent* /*event*/) const
{
    return true;
}

std::pair<VisualGroup*, VisualGroup::HitResults> InstanceView::rowDropPos(
    const QPoint& pos) const
{
    VisualGroup::HitResults hit_result;
    auto* group = categoryAt(pos + offset(), hit_result);
    return std::make_pair(group, hit_result);
}

QPoint InstanceView::offset() const
{
    return QPoint(horizontalOffset(), verticalOffset());
}

QRegion InstanceView::visualRegionForSelection(
    const QItemSelection& selection) const
{
    QRegion region;
    if (!model())
    {
        return region;
    }
    for (const auto& range : selection)
    {
        const int start_row = range.top();
        const int end_row = range.bottom();
        for (int row = start_row; row <= end_row; ++row)
        {
            const int start_column = range.left();
            const int end_column = range.right();
            for (int column = start_column; column <= end_column; ++column)
            {
                const QModelIndex index =
                    model()->index(row, column, rootIndex());
                region += visualRect(index);  // OK
            }
        }
    }
    return region;
}

QModelIndex InstanceView::moveCursor(
    QAbstractItemView::CursorAction action,
    Qt::KeyboardModifiers /*modifiers*/)
{
    executeDelayedItemsLayout();

    auto current = currentIndex();
    if (!current.isValid())
    {
        return current;
    }
    auto* group = category(current);
    if (!group || group->rows.isEmpty())
    {
        return current;
    }
    int group_index = -1;
    for (size_t i = 0; i < m_groups.size(); ++i)
    {
        if (m_groups[i].get() == group)
        {
            group_index = static_cast<int>(i);
            break;
        }
    }
    if (group_index < 0)
    {
        return current;
    }

    const QPair<int, int> pos = group->positionOf(current);
    const int column = pos.first;
    const int row = pos.second;
    if (row < 0 || row >= group->rows.size() || group->rows[row].size() == 0)
    {
        return current;
    }
    if (m_currentCursorColumn < 0)
    {
        m_currentCursorColumn = column;
    }
    switch (action)
    {
        case MoveUp:
        {
            if (row == 0)
            {
                int previous_group_index = group_index - 1;
                while (previous_group_index >= 0)
                {
                    VisualGroup* previous_group =
                        m_groups[static_cast<size_t>(previous_group_index)]
                            .get();
                    if (previous_group->collapsed ||
                        previous_group->rows.isEmpty())
                    {
                        previous_group_index--;
                        continue;
                    }
                    const int new_row = previous_group->numRows() - 1;
                    const int new_row_size =
                        previous_group->rows[new_row].size();
                    if (new_row_size <= 0)
                    {
                        previous_group_index--;
                        continue;
                    }
                    int new_column = m_currentCursorColumn;
                    if (m_currentCursorColumn >= new_row_size)
                    {
                        new_column = new_row_size - 1;
                    }
                    return previous_group->rows[new_row][new_column];
                }
            }
            else
            {
                const int new_row = row - 1;
                const int new_row_size = group->rows[new_row].size();
                if (new_row_size <= 0)
                {
                    return current;
                }
                int new_column = m_currentCursorColumn;
                if (m_currentCursorColumn >= new_row_size)
                {
                    new_column = new_row_size - 1;
                }
                return group->rows[new_row][new_column];
            }
            return current;
        }
        case MoveDown:
        {
            if (row == group->rows.size() - 1)
            {
                int next_group_index = group_index + 1;
                while (next_group_index < static_cast<int>(m_groups.size()))
                {
                    VisualGroup* next_group =
                        m_groups[static_cast<size_t>(next_group_index)].get();
                    if (next_group->collapsed || next_group->rows.isEmpty())
                    {
                        next_group_index++;
                        continue;
                    }
                    const int new_row_size = next_group->rows[0].size();
                    if (new_row_size <= 0)
                    {
                        next_group_index++;
                        continue;
                    }
                    int new_column = m_currentCursorColumn;
                    if (m_currentCursorColumn >= new_row_size)
                    {
                        new_column = new_row_size - 1;
                    }
                    return next_group->rows[0][new_column];
                }
            }
            else
            {
                const int new_row = row + 1;
                const int new_row_size = group->rows[new_row].size();
                if (new_row_size <= 0)
                {
                    return current;
                }
                int new_column = m_currentCursorColumn;
                if (m_currentCursorColumn >= new_row_size)
                {
                    new_column = new_row_size - 1;
                }
                return group->rows[new_row][new_column];
            }
            return current;
        }
        case MoveLeft:
        {
            if (column > 0)
            {
                m_currentCursorColumn = column - 1;
                return group->rows[row][column - 1];
            }
            // TODO: moving to previous line
            return current;
        }
        case MoveRight:
        {
            if (column < group->rows[row].size() - 1)
            {
                m_currentCursorColumn = column + 1;
                return group->rows[row][column + 1];
            }
            // TODO: moving to next line
            return current;
        }
        case MoveHome:
        {
            m_currentCursorColumn = 0;
            return group->rows[row][0];
        }
        case MoveEnd:
        {
            const auto last = group->rows[row].size() - 1;
            m_currentCursorColumn = last;
            return group->rows[row][last];
        }
        default:
            break;
    }
    return current;
}

int InstanceView::horizontalOffset() const
{
    return horizontalScrollBar()->value();
}

int InstanceView::verticalOffset() const
{
    return verticalScrollBar()->value();
}

void InstanceView::scrollContentsBy(int dx, int dy)
{
    scrollDirtyRegion(dx, dy);
    viewport()->scroll(dx, dy);
}

void InstanceView::scrollTo(const QModelIndex& index, ScrollHint hint)
{
    if (!index.isValid())
    {
        return;
    }

    const QRect rect = visualRect(index);
    if (hint == EnsureVisible && viewport()->rect().contains(rect))
    {
        viewport()->update(rect);
        return;
    }

    verticalScrollBar()->setValue(verticalScrollToValue(index, rect, hint));
}

int InstanceView::verticalScrollToValue(const QModelIndex& /*index*/,
                                        const QRect& rect,
                                        QListView::ScrollHint hint) const
{
    const QRect area = viewport()->rect();
    const bool above =
        (hint == QListView::EnsureVisible && rect.top() < area.top());
    const bool below =
        (hint == QListView::EnsureVisible && rect.bottom() > area.bottom());

    int vertical_value = verticalScrollBar()->value();
    const QRect adjusted =
        rect.adjusted(-spacing(), -spacing(), spacing(), spacing());
    if (hint == QListView::PositionAtTop || above)
    {
        vertical_value += adjusted.top();
    }
    else if (hint == QListView::PositionAtBottom || below)
    {
        vertical_value +=
            qMin(adjusted.top(), adjusted.bottom() - area.height() + 1);
    }
    else if (hint == QListView::PositionAtCenter)
    {
        vertical_value +=
            adjusted.top() - ((area.height() - adjusted.height()) / 2);
    }
    return vertical_value;
}

#include "moc_InstanceView.cpp"
