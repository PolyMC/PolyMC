// SPDX-License-Identifier: GPL-3.0-only
/*
 *  PolyMC - Minecraft Launcher
 *  Copyright (C) 2022 Sefa Eyeoglu <contact@scrumplex.net>
 *  Copyright (c) 2022 Jamie Mansfield <jmansfield@cadixdev.org>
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

#include "PageContainer.h"
#include "BuildConfig.h"
#include "PageContainer_p.h"

#include <QStackedLayout>
#include <QSortFilterProxyModel>
#include <QUrl>
#include <QListView>
#include <QLabel>
#include <QKeySequence>
#include <QShortcut>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QSpacerItem>
#include <QStyle>
#include <QFont>
#include <QIcon>
#include <QLinearGradient>
#include <QPaintEvent>
#include <QPainter>
#include <QPen>
#include <QPointF>
#include <QScrollArea>
#include <QSize>
#include <QItemSelectionModel>
#include <QEvent>

#include <utility>

#include "ui/themes/ThemeUtils.h"
#include "ui/widgets/IconLabel.h"

#include "DesktopServices.h"
#include "Application.h"

using namespace Qt::StringLiterals;

namespace
{
class PageScrollArea : public QScrollArea
{
public:
    explicit PageScrollArea(QWidget* page, QWidget* parent = nullptr)
        : QScrollArea(parent)
    {
        setFrameShape(QFrame::NoFrame);
        setWidgetResizable(true);
        setFocusPolicy(Qt::NoFocus);
        setHorizontalScrollBarPolicy(Qt::ScrollBarAsNeeded);
        setVerticalScrollBarPolicy(Qt::ScrollBarAsNeeded);
        setWidget(page);
    }

    QSize minimumSizeHint() const override
    {
        const QWidget* content = widget();
        if (!content)
        {
            return QScrollArea::minimumSizeHint();
        }
        const QSize content_min = content->minimumSizeHint();
        const int min_w =
            content_min.width() > 0 ? qMin(content_min.width(), 120) : 120;
        const int min_h =
            content_min.height() > 0 ? qMin(content_min.height(), 120) : 120;
        return QSize(min_w, min_h);
    }

    QSize sizeHint() const override
    {
        if (const QWidget* content = widget())
        {
            const QSize hint = content->sizeHint();
            if (hint.isValid())
            {
                const int line_h = qMax(14, fontMetrics().height());
                return hint.boundedTo(QSize(44 * line_h, 34 * line_h));
            }
        }
        return QScrollArea::sizeHint();
    }
};
}  // namespace

class PageEntryFilterModel : public QSortFilterProxyModel
{
public:
    explicit PageEntryFilterModel(QObject* parent = nullptr)
        : QSortFilterProxyModel(parent)
    {
    }

protected:
    bool filterAcceptsRow(int row, const QModelIndex& parent) const
    {
        const auto* model = static_cast<const PageModel*>(sourceModel());
        const auto* page = model->pages().at(row);
        if (!page->shouldDisplay())
        {
            return false;
        }
        // Regular contents check, then check page-filter.
        return QSortFilterProxyModel::filterAcceptsRow(row, parent);
    }
};

PageContainer::PageContainer(BasePageProvider* provider, const QString& initial,
                             QWidget* parent)
    : QWidget(parent)
{
    createUI();
    m_model = new PageModel(this);
    m_proxyModel = new PageEntryFilterModel(this);
    int counter = 0;
    const auto pages = provider->getPages();
    for (auto* page : pages)
    {
        auto* page_widget = dynamic_cast<QWidget*>(page);
        if (page_widget && page_widget->objectName().isEmpty() &&
            !page->id().isEmpty())
        {
            page_widget->setObjectName(page->id() + u"Page"_s);
        }
        QWidget* stack_widget = nullptr;
        if (page_widget)
        {
            stack_widget = new PageScrollArea(page_widget, this);
        }
        page->stackIndex = m_pageStack->addWidget(stack_widget);
        page->listIndex = counter;
        page->setParentContainer(this);
        counter++;
    }
    m_model->setPages(pages);

    m_proxyModel->setSourceModel(m_model);
    m_proxyModel->setFilterCaseSensitivity(Qt::CaseInsensitive);

    m_pageList->setIconSize(QSize(g_page_icon_size, g_page_icon_size));
    m_pageList->setSelectionMode(QAbstractItemView::SingleSelection);
    m_pageList->setVerticalScrollMode(QAbstractItemView::ScrollPerPixel);
    m_pageList->setSizeAdjustPolicy(QAbstractScrollArea::AdjustToContents);
    m_pageList->setModel(m_proxyModel);
    connect(m_pageList->selectionModel(),
            &QItemSelectionModel::currentRowChanged, this,
            &PageContainer::currentChanged);
    m_pageStack->setStackingMode(QStackedLayout::StackOne);
    m_pageList->setFocus();
    selectPage(initial);

    auto* find_shortcut = new QShortcut(QKeySequence::Find, this);
    connect(find_shortcut, &QShortcut::activated, this,
            &PageContainer::focusCurrentPageSearch);
    connect(APPLICATION, &Application::iconThemeChanged, this,
            &PageContainer::refreshIcons);
    connect(APPLICATION, &Application::applicationThemeChanged, this,
            &PageContainer::refreshIcons);
}

bool PageContainer::selectPage(QString id)
{
    // now find what we want to have selected...
    const auto* page = m_model->findPageEntryById(id);
    QModelIndex index;
    if (page)
    {
        index = m_proxyModel->mapFromSource(m_model->index(page->listIndex));
    }
    if (!index.isValid())
    {
        index = m_proxyModel->index(0, 0);
    }
    if (index.isValid())
    {
        m_pageList->setCurrentIndex(index);
        return true;
    }
    return false;
}

void PageContainer::refreshContainer()
{
    m_proxyModel->invalidate();
    // There may not be a current page yet, pick the first one then too
    if (!m_currentPage || !m_currentPage->shouldDisplay())
    {
        const auto index = m_proxyModel->index(0, 0);
        if (index.isValid())
        {
            m_pageList->setCurrentIndex(index);
        }
        else
        {
            // FIXME: unhandled corner case: what to do when there's no page to
            // select?
        }
    }
}

void PageContainer::createUI()
{
    if (objectName().isEmpty())
    {
        setObjectName(QStringLiteral("pageContainer"));
    }
    m_pageStack = new QStackedLayout;
    m_pageList = new PageView;
    m_pageList->setObjectName(QStringLiteral("pageList"));
#ifndef QT_NO_ACCESSIBILITY
    m_pageList->setAccessibleName(tr("Pages"));
#endif
    m_header = new QLabel();
    m_header->setObjectName(QStringLiteral("pageHeaderLabel"));
    m_iconHeader = new IconLabel(this, QIcon(), QSize(24, 24));
    m_iconHeader->setObjectName(QStringLiteral("pageHeaderIcon"));

    QFont header_label_font = m_header->font();
    header_label_font.setBold(true);
    const int point_size = header_label_font.pointSize();
    if (point_size > 0)
    {
        header_label_font.setPointSize(point_size + 2);
    }
    m_header->setFont(header_label_font);

    m_header_layout = new QHBoxLayout;
    const int left_margin =
        APPLICATION->style()->pixelMetric(QStyle::PM_LayoutLeftMargin);
    m_header_layout->addSpacerItem(new QSpacerItem(
        left_margin, 0, QSizePolicy::Fixed, QSizePolicy::Ignored));
    m_header_layout->addWidget(m_header);
    m_header_layout->addSpacerItem(
        new QSpacerItem(0, 0, QSizePolicy::Expanding, QSizePolicy::Ignored));
    m_header_layout->addWidget(m_iconHeader);
    const int right_margin =
        APPLICATION->style()->pixelMetric(QStyle::PM_LayoutRightMargin);
    m_header_layout->addSpacerItem(new QSpacerItem(
        right_margin, 0, QSizePolicy::Fixed, QSizePolicy::Ignored));
    m_header_layout->setContentsMargins(0, 6, 0, 4);

    m_pageStack->setContentsMargins(0, 0, 0, 0);
    auto* empty_page = new QWidget(this);
    empty_page->setObjectName(QStringLiteral("emptyPage"));
    m_pageStack->addWidget(empty_page);

    m_layout = new QGridLayout;
    m_layout->addLayout(m_header_layout, 0, 1, 1, 1);
    m_layout->addWidget(m_pageList, 0, 0, 2, 1);
    m_layout->addLayout(m_pageStack, 1, 1, 1, 1);
    m_layout->setColumnStretch(1, 4);
    m_layout->setContentsMargins(0, 0, 0, 6);
    setLayout(m_layout);
}

void PageContainer::retranslate()
{
#ifndef QT_NO_ACCESSIBILITY
    if (m_pageList)
    {
        m_pageList->setAccessibleName(tr("Pages"));
    }
#endif
    if (m_currentPage)
    {
        m_header->setText(m_currentPage->displayName());
    }

    for (auto* page : m_model->pages())
    {
        page->retranslate();
    }
    m_model->notifyDisplayNamesChanged();
}

void PageContainer::addButtons(QWidget* buttons)
{
    m_layout->addWidget(buttons, 2, 0, 1, 2);
}

void PageContainer::addButtons(QLayout* buttons)
{
    m_layout->addLayout(buttons, 2, 0, 1, 2);
}

void PageContainer::focusCurrentPageSearch()
{
    if (m_currentPage)
    {
        m_currentPage->focusSearch();
    }
}

void PageContainer::refreshIcons()
{
    m_model->notifyIconsChanged();
    if (m_currentPage)
    {
        m_iconHeader->setIcon(m_currentPage->icon());
    }
    else
    {
        m_iconHeader->setIcon(APPLICATION->getThemedIcon(u"bug"_s));
    }
}

void PageContainer::showPage(int row)
{
    if (m_currentPage)
    {
        m_currentPage->closed();
    }
    if (row != -1)
    {
        m_currentPage = m_model->pages().at(row);
    }
    else
    {
        m_currentPage = nullptr;
    }
    if (m_currentPage)
    {
        m_pageStack->setCurrentIndex(m_currentPage->stackIndex);
        m_header->setText(m_currentPage->displayName());
        m_iconHeader->setIcon(m_currentPage->icon());
        m_currentPage->opened();
    }
    else
    {
        m_pageStack->setCurrentIndex(0);
        m_header->setText(QString());
        m_iconHeader->setIcon(APPLICATION->getThemedIcon(u"bug"_s));
    }
}

void PageContainer::help()
{
    if (m_currentPage)
    {
        const QString page_id = m_currentPage->helpPage();
        if (page_id.isEmpty())
        {
            return;
        }
        DesktopServices::openUrl(QUrl(BuildConfig.HELP_URL.arg(page_id)));
    }
}

void PageContainer::currentChanged(const QModelIndex& current)
{
    const int selected_index =
        current.isValid() ? m_proxyModel->mapToSource(current).row() : -1;

    // Nothing is selected when the proxy model got invalidated without a
    // current row
    auto* selected =
        selected_index >= 0 ? m_model->pages().at(selected_index) : nullptr;
    auto* previous = m_currentPage;

    if (selected)
    {
        Q_EMIT selectedPageChanged(previous, selected);
    }

    showPage(selected_index);
}

bool PageContainer::prepareToClose()
{
    if (!saveAll())
    {
        return false;
    }
    if (m_currentPage)
    {
        m_currentPage->closed();
    }
    return true;
}

bool PageContainer::saveAll()
{
    for (auto* page : m_model->pages())
    {
        if (!page->apply())
        {
            return false;
        }
    }
    return true;
}

void PageContainer::setHeaderAccent(const QColor& accent)
{
    if (m_header_accent == accent)
    {
        return;
    }
    m_header_accent = accent;
    update();
}

void PageContainer::paintEvent(QPaintEvent* event)
{
    QWidget::paintEvent(event);

    if (!m_header_accent.isValid() || !m_header_layout ||
        ThemeUtils::isHighContrast())
    {
        return;
    }

    QRect strip = m_header_layout->geometry();
    if (strip.isEmpty())
    {
        return;
    }
    strip.setTop(0);
    strip.setBottom(strip.bottom() + 2);
    if (!strip.intersects(event->rect()))
    {
        return;
    }

    const bool dark = ThemeUtils::isDarkPalette(palette());
    const bool rtl = layoutDirection() == Qt::RightToLeft;
    const QPointF start(rtl ? strip.right() : strip.left(), strip.top());
    const QPointF end(rtl ? strip.left() : strip.right(), strip.top());

    QColor strong = m_header_accent;
    strong.setAlpha(dark ? 18 : 12);
    QColor soft = m_header_accent;
    soft.setAlpha(dark ? 5 : 4);
    QColor clear = m_header_accent;
    clear.setAlpha(0);

    QLinearGradient wash(start, end);
    wash.setColorAt(0.0, strong);
    wash.setColorAt(0.55, soft);
    wash.setColorAt(1.0, clear);

    QPainter painter(this);
    painter.fillRect(strip, wash);

    QColor line_start = m_header_accent;
    line_start.setAlpha(dark ? 45 : 35);
    QColor line_end = m_header_accent;
    line_end.setAlpha(0);
    QLinearGradient rule(start, end);
    rule.setColorAt(0.0, line_start);
    rule.setColorAt(1.0, line_end);
    painter.setPen(QPen(QBrush(rule), 1.0));
    painter.drawLine(QPointF(strip.left(), strip.bottom()),
                     QPointF(strip.right(), strip.bottom()));
}

void PageContainer::changeEvent(QEvent* event)
{
    if (event->type() == QEvent::LanguageChange)
    {
        retranslate();
    }
    QWidget::changeEvent(event);
}

#include "moc_PageContainer.cpp"
