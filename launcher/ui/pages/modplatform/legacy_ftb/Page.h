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

#include <QIcon>
#include <QModelIndex>
#include <QString>
#include <QWidget>

#include <array>
#include <memory>

#include "ui/pages/BasePage.h"
#include "modplatform/legacy_ftb/PackHelpers.h"
#include "modplatform/legacy_ftb/PackFetchTask.h"
#include "QObjectPtr.h"

class NewInstanceDialog;
class PackFilterProxyModel;
class QComboBox;
class QLabel;
class QPushButton;
class QTabWidget;
class QTreeView;
class RemoteTextBrowser;

namespace LegacyFTB
{

class ListModel;
class PrivatePackManager;

class Page : public QWidget, public BasePage
{
    Q_OBJECT

public:
    explicit Page(NewInstanceDialog* dialog, QWidget* parent = nullptr);
    virtual ~Page();
    QWidget* asWidget() override
    {
        return this;
    }
    QString displayName() const override
    {
        return QStringLiteral("FTB Legacy");
    }
    QIcon icon() const override;
    QString id() const override
    {
        return QStringLiteral("legacy_ftb");
    }
    QString helpPage() const override
    {
        return QStringLiteral("FTB-platform");
    }
    bool shouldDisplay() const override;
    void openedImpl() override;
    void closedImpl() override;
    void retranslate() override;

private:
    void suggestCurrent();
    void updateDescription(const Modpack& pack);
    void onPackSelectionChanged(Modpack* pack = nullptr);

private Q_SLOTS:
    void ftbPackDataDownloadSuccessfully(ModpackList official,
                                         ModpackList thirdparty);
    void ftbPackDataDownloadFailed(QString reason);
    void ftbPackDataDownloadAborted();

    void ftbPrivatePackDataDownloadSuccessfully(const Modpack& pack);
    void ftbPrivatePackDataDownloadFailed(QString reason, QString code);

    void onSortingSelectionChanged(int index);
    void onVersionSelectionItemChanged(QString version);
    void onCurrentPackChanged(QModelIndex current, QModelIndex previous);

    void onTabChanged(int tab);

    void onAddPackClicked();
    void onRemovePackClicked();

private:
    struct Tab
    {
        ListModel* m_list = nullptr;
        PackFilterProxyModel* m_filter = nullptr;
        QTreeView* m_view = nullptr;
        RemoteTextBrowser* m_description = nullptr;
    };

    enum TabIndex
    {
        PublicTab = 0,
        ThirdPartyTab = 1,
        PrivateTab = 2,
        TabCount = 3,
    };

    Tab& activeTab()
    {
        return m_tabs[m_active_tab];
    }

    int m_active_tab = PublicTab;
    bool initialized = false;
    Modpack selected;
    QString selectedVersion;

    std::array<Tab, TabCount> m_tabs{};
    QTabWidget* m_tab_widget = nullptr;
    QPushButton* m_add_pack_btn = nullptr;
    QPushButton* m_remove_pack_btn = nullptr;
    QComboBox* m_sort_by_box = nullptr;
    QLabel* m_version_label = nullptr;
    QComboBox* m_version_selection_box = nullptr;

    unique_qobject_ptr<PackFetchTask> ftbFetchTask;
    std::unique_ptr<PrivatePackManager> ftbPrivatePacks;

    NewInstanceDialog* dialog = nullptr;
};

}  // namespace LegacyFTB
