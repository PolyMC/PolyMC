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

#include <QWidget>
#include <QTreeView>
#include <QTextBrowser>
#include <QIcon>
#include <QModelIndex>
#include <QString>

#include <memory>

#include "ui/pages/BasePage.h"
#include <Application.h>
#include "modplatform/legacy_ftb/PackHelpers.h"
#include "modplatform/legacy_ftb/PackFetchTask.h"
#include "QObjectPtr.h"

class NewInstanceDialog;

namespace LegacyFTB
{

namespace Ui
{
class Page;
}

class ListModel;
class FilterModel;
class PrivatePackListModel;
class PrivatePackFilterModel;
class PrivatePackManager;

class Page : public QWidget, public BasePage
{
    Q_OBJECT

public:
    explicit Page(NewInstanceDialog* dialog, QWidget* parent = nullptr);
    virtual ~Page();
    QString displayName() const override
    {
        return QStringLiteral("FTB Legacy");
    }
    QIcon icon() const override
    {
        return APPLICATION->getThemedIcon(QStringLiteral("ftb_logo"));
    }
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
    void retranslate() override;

private:
    void suggestCurrent();
    void onPackSelectionChanged(Modpack* pack = nullptr);

private Q_SLOTS:
    void ftbPackDataDownloadSuccessfully(ModpackList official,
                                         ModpackList thirdparty);
    void ftbPackDataDownloadFailed(QString reason);
    void ftbPackDataDownloadAborted();

    void ftbPrivatePackDataDownloadSuccessfully(const Modpack& pack);
    void ftbPrivatePackDataDownloadFailed(QString reason, QString code);

    void onSortingSelectionChanged(QString text);
    void onVersionSelectionItemChanged(QString version);

    void onPublicPackSelectionChanged(QModelIndex current,
                                      QModelIndex previous);
    void onThirdPartyPackSelectionChanged(QModelIndex current,
                                          QModelIndex previous);
    void onPrivatePackSelectionChanged(QModelIndex current,
                                       QModelIndex previous);

    void onTabChanged(int tab);

    void onAddPackClicked();
    void onRemovePackClicked();

private:
    FilterModel* currentModel = nullptr;
    QTreeView* currentList = nullptr;
    QTextBrowser* currentModpackInfo = nullptr;

    bool initialized = false;
    Modpack selected;
    QString selectedVersion;

    ListModel* publicListModel = nullptr;
    FilterModel* publicFilterModel = nullptr;

    ListModel* thirdPartyModel = nullptr;
    FilterModel* thirdPartyFilterModel = nullptr;

    ListModel* privateListModel = nullptr;
    FilterModel* privateFilterModel = nullptr;

    unique_qobject_ptr<PackFetchTask> ftbFetchTask;
    std::unique_ptr<PrivatePackManager> ftbPrivatePacks;

    NewInstanceDialog* dialog = nullptr;

    Ui::Page* ui = nullptr;
};

}  // namespace LegacyFTB
