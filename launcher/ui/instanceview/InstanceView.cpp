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
#include <QStyle>
#include <QStyleOption>

#include "VisualGroup.h"

#include <Application.h>
#include <InstanceList.h>

template <typename T>
bool listsIntersect(const QList<T>& l1, const QList<T> t2)
{
    for (auto& item : l1)
    {
        if (t2.contains(item))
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
}

InstanceView::~InstanceView()
{
    m_pressedCategory = nullptr;
    m_groups.clear();
}

void InstanceView::setModel(QAbstractItemModel* model)
{
    if (auto* oldModel = this->model())
    {
        disconnect(oldModel, &QAbstractItemModel::modelReset, this,
                   &InstanceView::modelReset);
        disconnect(oldModel, &QAbstractItemModel::rowsRemoved, this,
                   &InstanceView::rowsRemoved);
    }
    QAbstractItemView::setModel(model);
    if (model)
    {
        connect(model, &QAbstractItemModel::modelReset, this,
                &InstanceView::modelReset);
        connect(model, &QAbstractItemModel::rowsRemoved, this,
                &InstanceView::rowsRemoved);
    }
}

void InstanceView::dataChanged(const QModelIndex& /*topLeft*/,
                               const QModelIndex& /*bottomRight*/,
                               const QVector<int>& /*roles*/)
{
    scheduleDelayedItemsLayout();
}
void InstanceView::rowsInserted(const QModelIndex& /*parent*/, int /*start*/,
                                int /*end*/)
{
    scheduleDelayedItemsLayout();
}

void InstanceView::rowsAboutToBeRemoved(const QModelIndex& /*parent*/,
                                        int /*start*/, int /*end*/)
{
    scheduleDelayedItemsLayout();
}

void InstanceView::modelReset()
{
    scheduleDelayedItemsLayout();
}

void InstanceView::rowsRemoved()
{
    scheduleDelayedItemsLayout();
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
    LocaleString(const char* s) : QString(s)
    {
    }
    LocaleString(const QString& s) : QString(s)
    {
    }
};

inline bool operator<(const LocaleString& lhs, const LocaleString& rhs)
{
    const int res = QString::localeAwareCompare(lhs, rhs);
    return res != 0 ? res < 0 : lhs.compare(rhs) < 0;
}

void InstanceView::updateScrollbar()
{
    int previousScroll = verticalScrollBar()->value();
    if (m_groups.empty())
    {
        verticalScrollBar()->setRange(0, 0);
    }
    else
    {
        int totalHeight = 0;
        // top margin
        totalHeight += m_categoryMargin;
        int itemScroll = 0;
        for (const auto& category : std::as_const(m_groups))
        {
            category->m_verticalPosition = totalHeight;
            totalHeight += category->totalHeight() + m_categoryMargin;
            if (!itemScroll && category->totalHeight() != 0 &&
                category->numRows() > 0)
            {
                itemScroll = category->contentHeight() / category->numRows();
            }
        }
        // do not divide by zero
        if (itemScroll == 0)
        {
            itemScroll = 64;
        }

        totalHeight += m_bottomMargin;
        verticalScrollBar()->setSingleStep(itemScroll);
        const int rowsPerPage = qMax(viewport()->height() / itemScroll, 1);
        verticalScrollBar()->setPageStep(rowsPerPage * itemScroll);

        verticalScrollBar()->setRange(0, totalHeight - height());
    }

    verticalScrollBar()->setValue(
        qMin(previousScroll, verticalScrollBar()->maximum()));
}

void InstanceView::updateGeometries()
{
    if (m_currentItemsPerRow < 1)
    {
        m_currentItemsPerRow = calculateItemsPerRow();
    }
    geometryCache.clear();

    QMap<LocaleString, QList<QModelIndex>> groupedItems;

    if (model())
    {
        const int rowCount = model()->rowCount();
        for (int i = 0; i < rowCount; ++i)
        {
            const QModelIndex idx = model()->index(i, 0);
            const QString groupName =
                idx.data(InstanceViewRoles::GroupRole).toString();
            groupedItems[groupName].append(idx);
        }
    }

    std::vector<std::unique_ptr<VisualGroup>> newGroups;
    newGroups.reserve(static_cast<size_t>(groupedItems.size()));
    for (auto it = groupedItems.cbegin(); it != groupedItems.cend(); ++it)
    {
        const QString& groupName = it.key();
        VisualGroup* old = this->category(groupName);
        std::unique_ptr<VisualGroup> cat;
        if (old)
        {
            cat = std::make_unique<VisualGroup>(old);
        }
        else
        {
            cat = std::make_unique<VisualGroup>(groupName, this);
            if (fVisibility)
            {
                cat->collapsed = fVisibility(groupName);
            }
        }
        cat->update(it.value());
        newGroups.push_back(std::move(cat));
    }

    m_pressedCategory = nullptr;
    m_groups = std::move(newGroups);
    updateScrollbar();
    viewport()->update();
}

bool InstanceView::isIndexHidden(const QModelIndex& index) const
{
    VisualGroup* cat = category(index);
    if (cat)
    {
        return cat->collapsed;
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

VisualGroup* InstanceView::category(const QString& cat) const
{
    for (const auto& group : m_groups)
    {
        if (group->text == cat)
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

    VisualGroup::HitResults hitresult;
    auto group = categoryAt(point + offset(), hitresult);
    if (group && (hitresult & (VisualGroup::HeaderHit | VisualGroup::BodyHit)))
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

    QPoint visualPos = event->pos();
    QPoint geometryPos = event->pos() + offset();

    QPersistentModelIndex index = indexAt(visualPos);

    m_pressedIndex = index;
    m_pressedAlreadySelected =
        selectionModel() && selectionModel()->isSelected(m_pressedIndex);
    m_pressedPosition = geometryPos;

    VisualGroup::HitResults hitresult;
    m_pressedCategory = categoryAt(geometryPos, hitresult);
    if (m_pressedCategory && hitresult & VisualGroup::CheckboxHit)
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
        bool autoScroll = hasAutoScroll();
        setAutoScroll(false);
        if (selectionModel())
        {
            selectionModel()->setCurrentIndex(index,
                                              QItemSelectionModel::NoUpdate);
        }

        setAutoScroll(autoScroll);
        QRect rect(visualPos, visualPos);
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

    QPoint topLeft;
    QPoint visualPos = event->pos();
    QPoint geometryPos = event->pos() + offset();

    if (state() == ExpandingState || state() == CollapsingState)
    {
        return;
    }

    if (state() == DraggingState)
    {
        topLeft = m_pressedPosition - offset();
        if ((topLeft - event->pos()).manhattanLength() >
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

    if (selectionMode() != SingleSelection)
    {
        topLeft = m_pressedPosition - offset();
    }
    else
    {
        topLeft = geometryPos;
    }

    if (m_pressedIndex.isValid() && (state() != DragSelectingState) &&
        (event->buttons() != Qt::NoButton) && !selectedIndexes().isEmpty())
    {
        setState(DraggingState);
        return;
    }

    if ((event->buttons() & Qt::LeftButton) && selectionModel())
    {
        setState(DragSelectingState);

        setSelection(QRect(visualPos, visualPos),
                     QItemSelectionModel::ClearAndSelect);
        QModelIndex index = indexAt(visualPos);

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

    QPoint visualPos = event->pos();
    QPoint geometryPos = event->pos() + offset();
    QPersistentModelIndex index = indexAt(visualPos);

    VisualGroup* pressedCategory = m_pressedCategory;
    m_pressedCategory = nullptr;

    VisualGroup::HitResults hitresult;

    bool categoryClick = pressedCategory &&
                         pressedCategory == categoryAt(geometryPos, hitresult);

    if (categoryClick)
    {
        if (state() == ExpandingState)
        {
            pressedCategory->collapsed = false;
            Q_EMIT groupStateChanged(pressedCategory->text, false);

            updateGeometries();
            viewport()->update();
            event->accept();
            setState(NoState);
            return;
        }
        else if (state() == CollapsingState)
        {
            pressedCategory->collapsed = true;
            Q_EMIT groupStateChanged(pressedCategory->text, true);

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

    QModelIndex index = indexAt(event->pos());
    if (!index.isValid() || !(index.flags() & Qt::ItemIsEnabled) ||
        (m_pressedIndex != index))
    {
        QMouseEvent me(QEvent::MouseButtonPress, event->position(),
                       event->scenePosition(), event->globalPosition(),
                       event->button(), event->buttons(), event->modifiers());
        mousePressEvent(&me);
        return;
    }
    // signal handlers may change the model
    QPersistentModelIndex persistent = index;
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

void InstanceView::paintEvent(QPaintEvent* event)
{
    executeDelayedItemsLayout();

    const QRect paintRect = event->rect();

    QPainter painter(this->viewport());

    QStyleOptionViewItem option;
    initViewItemOption(&option);

    option.widget = this;

    int wpWidth = viewport()->width();
    option.rect.setWidth(wpWidth);
    for (const auto& category : m_groups)
    {
        int y = category->verticalPosition();
        y -= verticalOffset();
        QRect backup = option.rect;
        int height = category->totalHeight();
        option.rect.setTop(y);
        option.rect.setHeight(height);
        option.rect.setLeft(m_leftMargin);
        option.rect.setRight(wpWidth - m_rightMargin);
        if (paintRect.intersects(option.rect))
        {
            category->drawHeader(&painter, option);
        }
        option.rect = backup;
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
        QRect itemRect = visualRect(index);
        if (!paintRect.intersects(itemRect))
        {
            continue;
        }
        Qt::ItemFlags flags = index.flags();
        QStyleOptionViewItem itemOption = option;
        itemOption.rect = itemRect;
        itemOption.features |= QStyleOptionViewItem::WrapText;
        if ((flags & Qt::ItemIsSelectable) && selectionModel() &&
            selectionModel()->isSelected(index))
        {
            itemOption.state |= QStyle::State_Selected;
        }
        else
        {
            itemOption.state &= ~QStyle::State_Selected;
        }
        if (index == currentIndex())
        {
            itemOption.state |= QStyle::State_HasFocus;
        }
        else
        {
            itemOption.state &= ~QStyle::State_HasFocus;
        }
        if (!(flags & Qt::ItemIsEnabled))
        {
            itemOption.state &= ~QStyle::State_Enabled;
        }
        itemDelegate()->paint(&painter, itemOption, index);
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
    int newItemsPerRow = calculateItemsPerRow();
    if (newItemsPerRow != m_currentItemsPerRow)
    {
        m_currentCursorColumn = -1;
        m_currentItemsPerRow = newItemsPerRow;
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

    auto mimedata = event->mimeData();

    if (event->source() == this)
    {
        if (event->possibleActions() & Qt::MoveAction)
        {
            std::pair<VisualGroup*, VisualGroup::HitResults> dropPos =
                rowDropPos(event->position().toPoint());
            const VisualGroup* group = dropPos.first;
            auto hitresult = dropPos.second;

            if (hitresult == VisualGroup::HitResult::NoHit)
            {
                viewport()->update();
                return;
            }
            auto instanceId =
                QString::fromUtf8(mimedata->data("application/x-instanceid"));
            auto* instanceList = APPLICATION->instances();
            instanceList->setInstanceGroup(instanceId, group->text);
            event->setDropAction(Qt::MoveAction);
            event->accept();

            updateGeometries();
            viewport()->update();
        }
        return;
    }

    // check if the action is supported
    if (!mimedata)
    {
        return;
    }

    // files dropped from outside?
    if (mimedata->hasUrls())
    {
        auto urls = mimedata->urls();
        event->accept();
        Q_EMIT droppedURLs(urls);
    }
}

void InstanceView::startDrag(Qt::DropActions supportedActions)
{
    executeDelayedItemsLayout();

    if (!model() || !selectionModel())
    {
        return;
    }

    QModelIndexList indexes = selectionModel()->selectedIndexes();
    if (indexes.count() == 0)
    {
        return;
    }

    QMimeData* mimeData = model()->mimeData(indexes);
    if (!mimeData)
    {
        return;
    }
    QRect rect;
    QPixmap pixmap = renderToPixmap(indexes, &rect);
    QDrag* drag = new QDrag(this);
    drag->setPixmap(pixmap);
    drag->setMimeData(mimeData);
    drag->setHotSpot(m_pressedPosition - rect.topLeft());
    Qt::DropAction defaultDropAction = Qt::IgnoreAction;
    if (this->defaultDropAction() != Qt::IgnoreAction &&
        (supportedActions & this->defaultDropAction()))
    {
        defaultDropAction = this->defaultDropAction();
    }
    /*auto action = */
    drag->exec(supportedActions, defaultDropAction);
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

    int row = index.row();
    if (geometryCache.contains(row))
    {
        return *geometryCache[row];
    }

    const VisualGroup* cat = category(index);
    if (!cat)
    {
        return QRect();
    }
    QPair<int, int> pos = cat->positionOf(index);
    int x = pos.first;
    int rowTop = (pos.second >= 0 && pos.second < cat->rows.size())
                     ? cat->rows[pos.second].top
                     : 0;

    QStyleOptionViewItem option;
    initViewItemOption(&option);

    QRect out;
    out.setTop(cat->verticalPosition() + cat->headerHeight() + 5 + rowTop);
    out.setLeft(m_spacing + x * (itemWidth() + m_spacing));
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
        QModelIndex index = model()->index(i, 0);
        QRect itemRect = visualRect(index);
        if (itemRect.intersects(rect))
        {
            selectionModel()->select(index, commands);
            viewport()->update(itemRect);
        }
    }
}

QPixmap InstanceView::renderToPixmap(const QModelIndexList& indices,
                                     QRect* r) const
{
    Q_ASSERT(r);
    auto paintPairs = draggablePaintPairs(indices, r);
    if (paintPairs.isEmpty())
    {
        return QPixmap();
    }
    QPixmap pixmap(r->size());
    pixmap.fill(Qt::transparent);
    QPainter painter(&pixmap);

    QStyleOptionViewItem option;
    initViewItemOption(&option);

    option.state |= QStyle::State_Selected;
    for (int j = 0; j < paintPairs.count(); ++j)
    {
        option.rect = paintPairs.at(j).first.translated(-r->topLeft());
        const QModelIndex& current = paintPairs.at(j).second;
        itemDelegate()->paint(&painter, option, current);
    }
    return pixmap;
}

QList<std::pair<QRect, QModelIndex>> InstanceView::draggablePaintPairs(
    const QModelIndexList& indices, QRect* r) const
{
    Q_ASSERT(r);
    QRect& rect = *r;
    QList<std::pair<QRect, QModelIndex>> ret;
    for (int i = 0; i < indices.count(); ++i)
    {
        const QModelIndex& index = indices.at(i);
        const QRect current = geometryRect(index);
        ret += std::make_pair(current, index);
        rect |= current;
    }
    return ret;
}

bool InstanceView::isDragEventAccepted(QDropEvent* /*event*/)
{
    return true;
}

std::pair<VisualGroup*, VisualGroup::HitResults> InstanceView::rowDropPos(
    const QPoint& pos)
{
    VisualGroup::HitResults hitresult;
    auto group = categoryAt(pos + offset(), hitresult);
    return std::make_pair(group, hitresult);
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
    for (auto& range : selection)
    {
        int start_row = range.top();
        int end_row = range.bottom();
        for (int row = start_row; row <= end_row; ++row)
        {
            int start_column = range.left();
            int end_column = range.right();
            for (int column = start_column; column <= end_column; ++column)
            {
                QModelIndex index = model()->index(row, column, rootIndex());
                region += visualRect(index);  // OK
            }
        }
    }
    return region;
}

QModelIndex InstanceView::moveCursor(
    QAbstractItemView::CursorAction cursorAction,
    Qt::KeyboardModifiers /*modifiers*/)
{
    executeDelayedItemsLayout();

    auto current = currentIndex();
    if (!current.isValid())
    {
        return current;
    }
    auto cat = category(current);
    if (!cat || cat->rows.isEmpty())
    {
        return current;
    }
    int group_index = -1;
    for (size_t i = 0; i < m_groups.size(); ++i)
    {
        if (m_groups[i].get() == cat)
        {
            group_index = static_cast<int>(i);
            break;
        }
    }
    if (group_index < 0)
    {
        return current;
    }

    QPair<int, int> pos = cat->positionOf(current);
    int column = pos.first;
    int row = pos.second;
    if (row < 0 || row >= cat->rows.size() || cat->rows[row].size() == 0)
    {
        return current;
    }
    if (m_currentCursorColumn < 0)
    {
        m_currentCursorColumn = column;
    }
    switch (cursorAction)
    {
        case MoveUp:
        {
            if (row == 0)
            {
                int prevgroupindex = group_index - 1;
                while (prevgroupindex >= 0)
                {
                    VisualGroup* prevgroup =
                        m_groups[static_cast<size_t>(prevgroupindex)].get();
                    if (prevgroup->collapsed || prevgroup->rows.isEmpty())
                    {
                        prevgroupindex--;
                        continue;
                    }
                    int newRow = prevgroup->numRows() - 1;
                    int newRowSize = prevgroup->rows[newRow].size();
                    if (newRowSize <= 0)
                    {
                        prevgroupindex--;
                        continue;
                    }
                    int newColumn = m_currentCursorColumn;
                    if (m_currentCursorColumn >= newRowSize)
                    {
                        newColumn = newRowSize - 1;
                    }
                    return prevgroup->rows[newRow][newColumn];
                }
            }
            else
            {
                int newRow = row - 1;
                int newRowSize = cat->rows[newRow].size();
                if (newRowSize <= 0)
                {
                    return current;
                }
                int newColumn = m_currentCursorColumn;
                if (m_currentCursorColumn >= newRowSize)
                {
                    newColumn = newRowSize - 1;
                }
                return cat->rows[newRow][newColumn];
            }
            return current;
        }
        case MoveDown:
        {
            if (row == cat->rows.size() - 1)
            {
                int nextgroupindex = group_index + 1;
                while (nextgroupindex < static_cast<int>(m_groups.size()))
                {
                    VisualGroup* nextgroup =
                        m_groups[static_cast<size_t>(nextgroupindex)].get();
                    if (nextgroup->collapsed || nextgroup->rows.isEmpty())
                    {
                        nextgroupindex++;
                        continue;
                    }
                    int newRowSize = nextgroup->rows[0].size();
                    if (newRowSize <= 0)
                    {
                        nextgroupindex++;
                        continue;
                    }
                    int newColumn = m_currentCursorColumn;
                    if (m_currentCursorColumn >= newRowSize)
                    {
                        newColumn = newRowSize - 1;
                    }
                    return nextgroup->rows[0][newColumn];
                }
            }
            else
            {
                int newRow = row + 1;
                int newRowSize = cat->rows[newRow].size();
                if (newRowSize <= 0)
                {
                    return current;
                }
                int newColumn = m_currentCursorColumn;
                if (m_currentCursorColumn >= newRowSize)
                {
                    newColumn = newRowSize - 1;
                }
                return cat->rows[newRow][newColumn];
            }
            return current;
        }
        case MoveLeft:
        {
            if (column > 0)
            {
                m_currentCursorColumn = column - 1;
                return cat->rows[row][column - 1];
            }
            // TODO: moving to previous line
            return current;
        }
        case MoveRight:
        {
            if (column < cat->rows[row].size() - 1)
            {
                m_currentCursorColumn = column + 1;
                return cat->rows[row][column + 1];
            }
            // TODO: moving to next line
            return current;
        }
        case MoveHome:
        {
            m_currentCursorColumn = 0;
            return cat->rows[row][0];
        }
        case MoveEnd:
        {
            auto last = cat->rows[row].size() - 1;
            m_currentCursorColumn = last;
            return cat->rows[row][last];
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

    int verticalValue = verticalScrollBar()->value();
    QRect adjusted =
        rect.adjusted(-spacing(), -spacing(), spacing(), spacing());
    if (hint == QListView::PositionAtTop || above)
    {
        verticalValue += adjusted.top();
    }
    else if (hint == QListView::PositionAtBottom || below)
    {
        verticalValue +=
            qMin(adjusted.top(), adjusted.bottom() - area.height() + 1);
    }
    else if (hint == QListView::PositionAtCenter)
    {
        verticalValue +=
            adjusted.top() - ((area.height() - adjusted.height()) / 2);
    }
    return verticalValue;
}

#include "moc_InstanceView.cpp"
