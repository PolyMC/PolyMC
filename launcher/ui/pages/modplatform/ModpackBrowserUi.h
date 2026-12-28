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

#pragma once

#include <QObject>
#include <QSize>
#include <QString>

class QAbstractItemView;
class QComboBox;
class QEvent;
class QIcon;
class QLabel;
class QLineEdit;
class QListView;
class QPushButton;
class QTreeView;
class QWidget;
class RemoteTextBrowser;

class ModpackBrowserUi : public QObject
{
    Q_OBJECT

public:
    enum class ViewKind
    {
        List,
        Tree,
    };

    enum class NoticePlacement
    {
        None,
        TopItalic,
        BelowSearch,
    };

    struct Config
    {
        ViewKind m_view_kind = ViewKind::List;
        NoticePlacement m_notice_placement = NoticePlacement::None;
        bool m_has_search_button = false;
        bool m_has_sort_box = true;
        bool m_clear_button_enabled = false;
        bool m_disable_horizontal_scrollbar = false;
        QSize m_icon_size = QSize(48, 48);
    };

    ModpackBrowserUi(QWidget* page, const Config& config);

    void setTexts(const QString& searchacc,
                  const QString& listacc,
                  const QString& notice = {});
    void focusSearch();
    void setAmbientAccentFromIcon(const QString& cachekey, const QIcon& icon);
    bool eventFilter(QObject* watched, QEvent* event) override;

    QLabel* m_notice_label = nullptr;
    QLineEdit* m_search_edit = nullptr;
    QPushButton* m_search_button = nullptr;
    QAbstractItemView* m_pack_view = nullptr;
    QListView* m_list_view = nullptr;
    QTreeView* m_tree_view = nullptr;
    RemoteTextBrowser* m_pack_description = nullptr;
    QComboBox* m_sort_by_box = nullptr;
    QLabel* m_version_label = nullptr;
    QComboBox* m_version_selection_box = nullptr;

Q_SIGNALS:
    void searchSubmitted();
};
