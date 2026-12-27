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

#pragma once

#include <QAbstractItemView>
#include <QListView>
#include <QCache>
#include <QItemSelectionModel>
#include <QList>
#include <QPersistentModelIndex>
#include <QPixmap>
#include <QPoint>
#include <QRect>
#include <QRegion>
#include <QString>
#include <QUrl>
#include <QVector>
#include "VisualGroup.h"
#include <memory>
#include <utility>
#include <vector>

struct InstanceViewRoles
{
    enum
    {
        GroupRole = Qt::UserRole,
        ProgressValueRole,
        ProgressMaximumRole
    };
};

class InstanceView : public QAbstractItemView
{
    Q_OBJECT

public:
    InstanceView(QWidget* parent = nullptr);
    ~InstanceView();

    void setModel(QAbstractItemModel* model) override;

    using visibilityFunction = bool (*)(const QString&);
    void setSourceOfGroupCollapseStatus(visibilityFunction func)
    {
        fVisibility = func;
    }

    /// return geometry rectangle occupied by the specified model item
    QRect geometryRect(const QModelIndex& index) const;
    /// return visual rectangle occupied by the specified model item
    virtual QRect visualRect(const QModelIndex& index) const override;
    /// get the model index at the specified visual point
    virtual QModelIndex indexAt(const QPoint& point) const override;
    QString groupNameAt(const QPoint& point);
    void setSelection(
        const QRect& rect,
        const QItemSelectionModel::SelectionFlags commands) override;

    virtual int horizontalOffset() const override;
    virtual int verticalOffset() const override;
    virtual void scrollContentsBy(int dx, int dy) override;
    virtual void scrollTo(const QModelIndex& index,
                          ScrollHint hint = EnsureVisible) override;

    virtual QModelIndex moveCursor(CursorAction action,
                                   Qt::KeyboardModifiers modifiers) override;

    virtual QRegion visualRegionForSelection(
        const QItemSelection& selection) const override;

    int spacing() const
    {
        return m_spacing;
    }

public Q_SLOTS:
    virtual void updateGeometries() override;

protected Q_SLOTS:
    virtual void dataChanged(const QModelIndex& topleft,
                             const QModelIndex& bottomright,
                             const QVector<int>& roles) override;
    virtual void rowsInserted(const QModelIndex& parent, int start,
                              int end) override;
    virtual void rowsAboutToBeRemoved(const QModelIndex& parent, int start,
                                      int end) override;
    void modelReset();
    void rowsRemoved();
    void currentChanged(const QModelIndex& current,
                        const QModelIndex& previous) override;

Q_SIGNALS:
    void droppedURLs(QList<QUrl> urls);
    void groupStateChanged(QString group, bool collapsed);

protected:
    bool isIndexHidden(const QModelIndex& index) const override;
    void mousePressEvent(QMouseEvent* event) override;
    void mouseMoveEvent(QMouseEvent* event) override;
    void mouseReleaseEvent(QMouseEvent* event) override;
    void mouseDoubleClickEvent(QMouseEvent* event) override;
    void leaveEvent(QEvent* event) override;
    bool viewportEvent(QEvent* event) override;
    void paintEvent(QPaintEvent* event) override;
    void resizeEvent(QResizeEvent* event) override;

    void dragEnterEvent(QDragEnterEvent* event) override;
    void dragMoveEvent(QDragMoveEvent* event) override;
    void dragLeaveEvent(QDragLeaveEvent* event) override;
    void dropEvent(QDropEvent* event) override;

    void startDrag(Qt::DropActions actions) override;

    void updateScrollbar();

private:
    friend struct VisualGroup;
    std::vector<std::unique_ptr<VisualGroup>> m_groups;

    visibilityFunction fVisibility = nullptr;

    // geometry
    int m_leftMargin = 8;
    int m_rightMargin = 8;
    int m_bottomMargin = 8;
    int m_categoryMargin = 8;
    int m_spacing = 6;
    int m_itemWidth = 104;
    int m_currentItemsPerRow = -1;
    int m_currentCursorColumn = -1;
    mutable QCache<int, QRect> geometryCache;

    // hover state
    QPersistentModelIndex m_hovered_index;
    bool m_has_hovered_group = false;
    QString m_hovered_group;

    // point where the currently active mouse action started in geometry
    // coordinates
    QPoint m_pressedPosition;
    QPersistentModelIndex m_pressedIndex;
    bool m_pressedAlreadySelected = false;
    VisualGroup* m_pressedCategory = nullptr;
    QItemSelectionModel::SelectionFlag m_ctrlDragSelectionFlag =
        QItemSelectionModel::NoUpdate;
    QPoint m_lastDragPosition;

    VisualGroup* category(const QModelIndex& index) const;
    VisualGroup* category(const QString& name) const;
    VisualGroup* categoryAt(const QPoint& pos,
                            VisualGroup::HitResults& result) const;

    int itemsPerRow() const
    {
        return m_currentItemsPerRow;
    }
    int contentWidth() const;

private: /* methods */
    int itemWidth() const;
    int calculateItemsPerRow() const;
    int verticalScrollToValue(const QModelIndex& index, const QRect& rect,
                              QListView::ScrollHint hint) const;
    QPixmap renderToPixmap(const QModelIndexList& indices, QRect* bounds) const;
    QList<std::pair<QRect, QModelIndex>> draggablePaintPairs(
        const QModelIndexList& indices, QRect* bounds) const;

    bool isDragEventAccepted(const QDropEvent* event) const;

    std::pair<VisualGroup*, VisualGroup::HitResults> rowDropPos(
        const QPoint& pos) const;

    void updateHoverState(const QPoint& pos);
    void clearHoverState();

    QPoint offset() const;
};
