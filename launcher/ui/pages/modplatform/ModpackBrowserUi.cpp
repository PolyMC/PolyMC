// SPDX-License-Identifier: GPL-3.0-only
/*
 *  PolyMC - Minecraft Launcher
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
 */

#include "ModpackBrowserUi.h"

#include <QAbstractItemView>
#include <QColor>
#include <QComboBox>
#include <QEvent>
#include <QFont>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QIcon>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QListView>
#include <QPushButton>
#include <QSizePolicy>
#include <QSpacerItem>
#include <QTreeView>
#include <QVBoxLayout>
#include <QWidget>

#include "Application.h"
#include "ui/themes/AssetColorSampler.h"
#include "ui/widgets/RemoteTextBrowser.h"

ModpackBrowserUi::ModpackBrowserUi(QWidget* page, const Config& config)
    : QObject(page)
{
    auto* root = new QVBoxLayout(page);

    if (config.m_notice_placement == NoticePlacement::TopItalic)
    {
        m_notice_label = new QLabel(page);
        QFont font = m_notice_label->font();
        font.setItalic(true);
        m_notice_label->setFont(font);
        m_notice_label->setAlignment(Qt::AlignCenter);
        m_notice_label->setWordWrap(true);
        root->addWidget(m_notice_label);
    }

    auto* search_row = new QHBoxLayout();
    m_search_edit = new QLineEdit(page);
    m_search_edit->setClearButtonEnabled(config.m_clear_button_enabled);
    m_search_edit->installEventFilter(this);
    search_row->addWidget(m_search_edit);

    if (config.m_has_search_button)
    {
        m_search_button = new QPushButton(page);
        connect(m_search_button, &QPushButton::clicked, this,
                &ModpackBrowserUi::searchSubmitted);
        search_row->addWidget(m_search_button);
    }
    root->addLayout(search_row);

    if (config.m_notice_placement == NoticePlacement::BelowSearch)
    {
        m_notice_label = new QLabel(page);
        m_notice_label->setWordWrap(true);
        root->addWidget(m_notice_label);
    }

    auto* content_row = new QHBoxLayout();
    if (config.m_view_kind == ViewKind::Tree)
    {
        m_tree_view = new QTreeView(page);
        m_tree_view->setSortingEnabled(true);
        m_tree_view->header()->hide();
        m_tree_view->setIndentation(0);
        m_pack_view = m_tree_view;
    }
    else
    {
        m_list_view = new QListView(page);
        m_pack_view = m_list_view;
    }
    m_pack_view->setAlternatingRowColors(true);
    m_pack_view->setIconSize(config.m_icon_size);
    if (config.m_disable_horizontal_scrollbar)
    {
        m_pack_view->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    }

    m_pack_description = new RemoteTextBrowser(page);
    content_row->addWidget(m_pack_view, 1);
    content_row->addWidget(m_pack_description, 1);
    root->addLayout(content_row, 1);

    auto* bottom_row = new QHBoxLayout();
    if (config.m_has_sort_box)
    {
        m_sort_by_box = new QComboBox(page);
        bottom_row->addWidget(m_sort_by_box);
    }
    else
    {
        bottom_row->addItem(new QSpacerItem(1, 1, QSizePolicy::Preferred,
                                            QSizePolicy::Minimum));
    }

    m_version_label = new QLabel(page);
    m_version_label->setAlignment(Qt::AlignRight | Qt::AlignTrailing |
                                  Qt::AlignVCenter);
    bottom_row->addWidget(m_version_label);

    m_version_selection_box = new QComboBox(page);
    m_version_selection_box->view()->setVerticalScrollBarPolicy(
        Qt::ScrollBarAsNeeded);
    if (QWidget* popup = m_version_selection_box->view()->parentWidget())
    {
        popup->setMaximumHeight(300);
    }
    m_version_label->setBuddy(m_version_selection_box);
    bottom_row->addWidget(m_version_selection_box);

    root->addLayout(bottom_row);
}

void ModpackBrowserUi::setTexts(const QString& searchacc,
                                const QString& listacc,
                                const QString& notice)
{
    m_search_edit->setAccessibleName(searchacc);
    m_search_edit->setPlaceholderText(tr("Search and filter..."));
    if (m_search_button)
    {
        m_search_button->setText(tr("Search"));
    }
    if (m_notice_label)
    {
        m_notice_label->setText(notice);
    }
    m_pack_view->setAccessibleName(listacc);
    m_pack_description->setAccessibleName(tr("Modpack description"));
    if (m_sort_by_box)
    {
        m_sort_by_box->setAccessibleName(tr("Sort by"));
    }
    m_version_label->setText(tr("Version selected:"));
}

void ModpackBrowserUi::focusSearch()
{
    m_search_edit->setFocus();
    m_search_edit->selectAll();
}

void ModpackBrowserUi::setAmbientAccentFromIcon(const QString& cachekey,
                                                const QIcon& icon)
{
    if (icon.isNull() || !APPLICATION->isDynamicAccentEnabled())
    {
        m_pack_description->setAmbientAccent(QColor());
        return;
    }

    const QColor raw_color =
        AssetColorSampler::cachedColorForIcon(cachekey, icon);
    if (!raw_color.isValid())
    {
        m_pack_description->setAmbientAccent(QColor());
        return;
    }

    const QWidget* palette_source = m_pack_description->parentWidget()
                                        ? m_pack_description->parentWidget()
                                        : m_pack_description;
    const auto tuned =
        AssetColorSampler::tuneForPalette(raw_color, palette_source->palette());
    m_pack_description->setAmbientAccent(tuned.m_accent);
}

bool ModpackBrowserUi::eventFilter(QObject* watched, QEvent* event)
{
    if (watched == m_search_edit && event->type() == QEvent::KeyPress)
    {
        auto* key_event = static_cast<QKeyEvent*>(event);
        if (key_event->key() == Qt::Key_Return ||
            key_event->key() == Qt::Key_Enter)
        {
            Q_EMIT searchSubmitted();
            key_event->accept();
            return true;
        }
    }
    return QObject::eventFilter(watched, event);
}

#include "moc_ModpackBrowserUi.cpp"
