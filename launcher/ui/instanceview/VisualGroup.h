/* Copyright 2013-2021 MultiMC Contributors
 *
 * Licensed under the Apache License, Version 2.0 (the "License");
 * you may not use this file except in compliance with the License.
 * You may obtain a copy of the License at
 *
 *     http://www.apache.org/licenses/LICENSE-2.0
 *
 * Unless required by applicable law or agreed to in writing, software
 * distributed under the License is distributed on an "AS IS" BASIS,
 * WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
 * See the License for the specific language governing permissions and
 * limitations under the License.
 */

#pragma once

#include <QList>
#include <QModelIndex>
#include <QPair>
#include <QPoint>
#include <QRect>
#include <QSize>
#include <QString>
#include <QStyleOption>
#include <QVector>

class InstanceView;
class QPainter;

struct VisualItem
{
    QModelIndex index;
    QSize size;
};

struct VisualRow
{
    QList<VisualItem> items;
    int height = 0;
    int top = 0;

    int size() const
    {
        return static_cast<int>(items.size());
    }

    const QModelIndex& operator[](int idx) const
    {
        return items[idx].index;
    }
};

struct VisualGroup
{
    VisualGroup(const QString& text, InstanceView* view);

    static constexpr int headerContentGap() noexcept
    {
        return 4;
    }
    static constexpr int rowGap() noexcept
    {
        return 6;
    }

    int effectiveHeaderGap() const noexcept
    {
        return m_show_header ? headerContentGap() : 0;
    }

    InstanceView* view = nullptr;
    QString text;
    bool collapsed = false;
    bool m_show_header = true;
    QVector<VisualRow> rows;
    int m_verticalPosition = 0;
    int m_item_count = 0;

    void update(const QList<QModelIndex>& indices);

    void drawHeader(QPainter* painter,
                    const QStyleOptionViewItem& option) const;

    int totalHeight() const;
    int headerHeight() const;
    QRect headerRect() const;
    int contentHeight() const;
    int numRows() const;
    int verticalPosition() const;
    QPair<int, int> positionOf(const QModelIndex& index) const;

    enum HitResult
    {
        NoHit = 0x0,
        CheckboxHit = 0x2,
        HeaderHit = 0x4,
        BodyHit = 0x8
    };
    Q_DECLARE_FLAGS(HitResults, HitResult)

    HitResults hitScan(const QPoint& pos) const;
};

Q_DECLARE_OPERATORS_FOR_FLAGS(VisualGroup::HitResults)
