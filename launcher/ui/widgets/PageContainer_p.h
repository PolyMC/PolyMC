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

#include <QListView>
#include <QStyledItemDelegate>
#include <QAbstractListModel>
#include <QEvent>
#include <QGuiApplication>
#include <QIcon>
#include <QScrollBar>
#include <QList>
#include <QPixmap>
#include <QSize>
#include <QString>
#include <QVariant>
#include <QVector>
#include <utility>

#include "ui/pages/BasePage.h"

class BasePage;
const int g_page_icon_size = 24;

class PageViewDelegate : public QStyledItemDelegate
{
public:
    PageViewDelegate(QObject* parent) : QStyledItemDelegate(parent)
    {
    }
    QSize sizeHint(const QStyleOptionViewItem& option,
                   const QModelIndex& index) const
    {
        QSize size = QStyledItemDelegate::sizeHint(option, index);
        size.setHeight(qMax(size.height(), 32));
        return size;
    }
};

class PageModel : public QAbstractListModel
{
public:
    PageModel(QObject* parent = nullptr) : QAbstractListModel(parent)
    {
        QPixmap empty(g_page_icon_size, g_page_icon_size);
        empty.fill(Qt::transparent);
        m_emptyIcon = QIcon(empty);
    }
    virtual ~PageModel()
    {
    }

    int rowCount(const QModelIndex& parent = QModelIndex()) const
    {
        return parent.isValid() ? 0 : m_pages.size();
    }
    QVariant data(const QModelIndex& index, int role = Qt::DisplayRole) const
    {
        switch (role)
        {
            case Qt::DisplayRole:
                return m_pages.at(index.row())->displayName();
            case Qt::DecorationRole:
            {
                const QString current_theme = QIcon::themeName();
                if (m_cachedIconTheme != current_theme)
                {
                    m_cachedIconTheme = current_theme;
                    m_iconCache.fill({0, QIcon()});
                }
                const QIcon icon = m_pages.at(index.row())->icon();
                if (icon.isNull())
                {
                    return m_emptyIcon;
                }
                const qint64 key = icon.cacheKey();
                auto& cached = m_iconCache[index.row()];
                if (cached.first != key)
                {
                    // NOTE: pre-render icon to avoid Qt Windows QListView
                    // non-square icon stretching; use app DPR for crispness.
                    const qreal dpr =
                        qGuiApp ? qGuiApp->devicePixelRatio() : 1.0;
                    cached.first = key;
                    cached.second = QIcon(icon.pixmap(QSize(48, 48), dpr));
                }
                return cached.second;
            }
        }
        return QVariant();
    }

    void setPages(const QList<BasePage*>& pages)
    {
        beginResetModel();
        m_pages = pages;
        m_cachedIconTheme = QIcon::themeName();
        m_iconCache.resize(m_pages.size());
        m_iconCache.fill({0, QIcon()});
        endResetModel();
    }
    const QList<BasePage*>& pages() const
    {
        return m_pages;
    }

    BasePage* findPageEntryById(const QString& id) const
    {
        for (auto* page : m_pages)
        {
            if (page->id() == id)
            {
                return page;
            }
        }
        return nullptr;
    }

    void notifyDisplayNamesChanged()
    {
        if (!m_pages.isEmpty())
        {
            Q_EMIT dataChanged(index(0), index(m_pages.size() - 1),
                             {Qt::DisplayRole});
        }
    }

    void notifyIconsChanged()
    {
        if (!m_pages.isEmpty())
        {
            m_cachedIconTheme.clear();
            m_iconCache.fill({0, QIcon()});
            Q_EMIT dataChanged(index(0), index(m_pages.size() - 1),
                             {Qt::DecorationRole});
        }
    }

    QList<BasePage*> m_pages;
    QIcon m_emptyIcon;
    mutable QString m_cachedIconTheme;
    mutable QVector<std::pair<qint64, QIcon>> m_iconCache;
};

class PageView : public QListView
{
public:
    PageView(QWidget* parent = nullptr) : QListView(parent)
    {
        setSizePolicy(QSizePolicy::MinimumExpanding, QSizePolicy::Expanding);
        setItemDelegate(new PageViewDelegate(this));
        setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        verticalScrollBar()->installEventFilter(this);
    }

    virtual QSize sizeHint() const
    {
        int hint_width = sizeHintForColumn(0) + frameWidth() * 2 + 5;
        if (verticalScrollBar()->isVisible())
        {
            hint_width += verticalScrollBar()->width();
        }
        return QSize(hint_width, 100);
    }

    virtual bool eventFilter(QObject* object, QEvent* event)
    {
        if (object == verticalScrollBar() &&
            (event->type() == QEvent::Show || event->type() == QEvent::Hide))
        {
            updateGeometry();
        }
        return QListView::eventFilter(object, event);
    }
};
