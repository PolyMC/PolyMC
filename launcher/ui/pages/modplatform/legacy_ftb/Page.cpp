// SPDX-License-Identifier: GPL-3.0-only
/*
 *  PolyMC - Minecraft Launcher
 *  Copyright (c) 2022 Jamie Mansfield <jmansfield@cadixdev.org>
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

#include "Page.h"
#include "ui_Page.h"

#include <QInputDialog>
#include <QItemSelectionModel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPersistentModelIndex>
#include <QSignalBlocker>
#include <QSize>

#include "Application.h"

#include "ui/dialogs/CustomMessageBox.h"
#include "ui/dialogs/NewInstanceDialog.h"

#include "modplatform/legacy_ftb/PackFetchTask.h"
#include "modplatform/legacy_ftb/PackInstallTask.h"
#include "modplatform/legacy_ftb/PrivatePackManager.h"
#include "ListModel.h"

using namespace Qt::StringLiterals;

namespace LegacyFTB
{

QIcon Page::icon() const
{
    return APPLICATION->getThemedIcon(u"ftb_logo"_s);
}

Page::Page(NewInstanceDialog* dialog, QWidget* parent)
    : QWidget(parent), dialog(dialog), ui(new Ui::Page)
{
    ftbFetchTask.reset(new PackFetchTask(APPLICATION->network()));
    ftbPrivatePacks.reset(new PrivatePackManager());

    ui->setupUi(this);

    publicFilterModel = new FilterModel(this);
    publicListModel = new ListModel(this);
    publicFilterModel->setSourceModel(publicListModel);

    ui->publicPackList->setModel(publicFilterModel);
    ui->publicPackList->setSortingEnabled(true);
    ui->publicPackList->header()->hide();
    ui->publicPackList->setIndentation(0);
    ui->publicPackList->setIconSize(QSize(42, 42));

    ui->sortByBox->addItems(publicFilterModel->getAvailableSortings().keys());

    ui->sortByBox->setCurrentText(publicFilterModel->translateCurrentSorting());

    thirdPartyFilterModel = new FilterModel(this);
    thirdPartyModel = new ListModel(this);
    thirdPartyFilterModel->setSourceModel(thirdPartyModel);

    ui->thirdPartyPackList->setModel(thirdPartyFilterModel);
    ui->thirdPartyPackList->setSortingEnabled(true);
    ui->thirdPartyPackList->header()->hide();
    ui->thirdPartyPackList->setIndentation(0);
    ui->thirdPartyPackList->setIconSize(QSize(42, 42));

    thirdPartyFilterModel->setSorting(publicFilterModel->getCurrentSorting());

    privateFilterModel = new FilterModel(this);
    privateListModel = new ListModel(this);
    privateFilterModel->setSourceModel(privateListModel);

    ui->privatePackList->setModel(privateFilterModel);
    ui->privatePackList->setSortingEnabled(true);
    ui->privatePackList->header()->hide();
    ui->privatePackList->setIndentation(0);
    ui->privatePackList->setIconSize(QSize(42, 42));

    privateFilterModel->setSorting(publicFilterModel->getCurrentSorting());

    ui->versionSelectionBox->view()->setVerticalScrollBarPolicy(
        Qt::ScrollBarAsNeeded);
    ui->versionSelectionBox->view()->parentWidget()->setMaximumHeight(300);

    connect(ui->sortByBox, &QComboBox::currentTextChanged, this,
            &Page::onSortingSelectionChanged);
    connect(ui->versionSelectionBox, &QComboBox::currentTextChanged, this,
            &Page::onVersionSelectionItemChanged);

    connect(ui->publicPackList->selectionModel(),
            &QItemSelectionModel::currentChanged, this,
            &Page::onPublicPackSelectionChanged);
    connect(ui->thirdPartyPackList->selectionModel(),
            &QItemSelectionModel::currentChanged, this,
            &Page::onThirdPartyPackSelectionChanged);
    connect(ui->privatePackList->selectionModel(),
            &QItemSelectionModel::currentChanged, this,
            &Page::onPrivatePackSelectionChanged);

    connect(ui->addPackBtn, &QPushButton::clicked, this,
            &Page::onAddPackClicked);
    connect(ui->removePackBtn, &QPushButton::clicked, this,
            &Page::onRemovePackClicked);

    connect(ui->tabWidget, &QTabWidget::currentChanged, this,
            &Page::onTabChanged);

    // ui->modpackInfo->setOpenExternalLinks(true);

    ui->publicPackList->selectionModel()->reset();
    ui->thirdPartyPackList->selectionModel()->reset();
    ui->privatePackList->selectionModel()->reset();

    onTabChanged(ui->tabWidget->currentIndex());
}

Page::~Page()
{
    delete ui;
}

bool Page::shouldDisplay() const
{
    return true;
}

void Page::openedImpl()
{
    if (!initialized)
    {
        connect(ftbFetchTask.get(), &PackFetchTask::finished, this,
                &Page::ftbPackDataDownloadSuccessfully);
        connect(ftbFetchTask.get(), &PackFetchTask::failed, this,
                &Page::ftbPackDataDownloadFailed);
        connect(ftbFetchTask.get(), &PackFetchTask::aborted, this,
                &Page::ftbPackDataDownloadAborted);

        connect(ftbFetchTask.get(), &PackFetchTask::privateFileDownloadFinished,
                this, &Page::ftbPrivatePackDataDownloadSuccessfully);
        connect(ftbFetchTask.get(), &PackFetchTask::privateFileDownloadFailed,
                this, &Page::ftbPrivatePackDataDownloadFailed);

        ftbFetchTask->fetch();
        ftbPrivatePacks->load();
        ftbFetchTask->fetchPrivate(
            ftbPrivatePacks->getCurrentPackCodes().values());
        initialized = true;
    }
    if (currentList && currentList->currentIndex().isValid() &&
        !selected.name.isEmpty())
    {
        updateDescription(selected);
    }
    suggestCurrent();
}

void Page::closedImpl()
{
    ui->publicPackDescription->clear();
    ui->thirdPartyPackDescription->clear();
    ui->privatePackDescription->clear();
}

void Page::updateDescription(const Modpack& pack)
{
    if (!currentModpackInfo)
    {
        return;
    }
    QString mods_list = pack.mods;
    currentModpackInfo->setHtml(
        u"Pack by <b>"_s + pack.author + u"</b><br>Minecraft "_s +
        pack.mcVersion + u"<br><br>"_s + pack.description + u"<ul><li>"_s +
        mods_list.replace(u";"_s, u"</li><li>"_s) + u"</li></ul>"_s);
}

void Page::retranslate()
{
    ui->retranslateUi(this);
}

void Page::suggestCurrent()
{
    if (!isOpened)
    {
        return;
    }

    if (selected.broken || selectedVersion.isEmpty())
    {
        dialog->setSuggestedPack();
        return;
    }

    dialog->setSuggestedPack(
        selected.name, selectedVersion,
        new PackInstallTask(APPLICATION->network(), selected, selectedVersion));
    QStringView logo_view(selected.logo);
    if (const qsizetype dot = logo_view.lastIndexOf(".png"_L1); dot >= 0)
    {
        logo_view = logo_view.first(dot);
    }
    const QString edited_logo_name =
        logo_view.startsWith("ftb"_L1, Qt::CaseInsensitive)
            ? logo_view.toString()
            : QString("ftb_"_L1 + logo_view);

    ListModel* model = nullptr;
    if (selected.type == PackType::Public)
    {
        model = publicListModel;
    }
    else if (selected.type == PackType::ThirdParty)
    {
        model = thirdPartyModel;
    }
    else if (selected.type == PackType::Private)
    {
        model = privateListModel;
    }
    if (model)
    {
        const QString path = model->logoPath(selected.logo);
        if (!path.isEmpty())
        {
            dialog->setSuggestedIconFromFile(path, edited_logo_name);
        }
    }
}

void Page::ftbPackDataDownloadSuccessfully(ModpackList official,
                                           ModpackList thirdparty)
{
    publicListModel->fill(official);
    thirdPartyModel->fill(thirdparty);
}

void Page::ftbPackDataDownloadFailed(QString reason)
{
    CustomMessageBox::selectable(this, tr("Error"), reason,
                                 QMessageBox::Critical)
        ->show();
}

void Page::ftbPackDataDownloadAborted()
{
    CustomMessageBox::selectable(this, tr("Task aborted"),
                                 tr("The task has been aborted by the user."),
                                 QMessageBox::Information)
        ->show();
}

void Page::ftbPrivatePackDataDownloadSuccessfully(const Modpack& pack)
{
    privateListModel->addPack(pack);
}

void Page::ftbPrivatePackDataDownloadFailed(QString /*reason*/, QString code)
{
    const auto reply =
        QMessageBox::question(this, tr("FTB private packs"),
                              tr("Failed to download pack information for code "
                                 "%1.\nShould it be removed now?")
                                  .arg(code));
    if (reply == QMessageBox::Yes)
    {
        ftbPrivatePacks->remove(code);
    }
}

void Page::onPublicPackSelectionChanged(QModelIndex current,
                                        QModelIndex /*previous*/)
{
    if (!current.isValid())
    {
        onPackSelectionChanged();
        return;
    }
    Modpack selected_pack =
        publicFilterModel->data(current, Qt::UserRole).value<Modpack>();
    onPackSelectionChanged(&selected_pack);
}

void Page::onThirdPartyPackSelectionChanged(QModelIndex current,
                                            QModelIndex /*previous*/)
{
    if (!current.isValid())
    {
        onPackSelectionChanged();
        return;
    }
    Modpack selected_pack =
        thirdPartyFilterModel->data(current, Qt::UserRole).value<Modpack>();
    onPackSelectionChanged(&selected_pack);
}

void Page::onPrivatePackSelectionChanged(QModelIndex current,
                                         QModelIndex /*previous*/)
{
    if (!current.isValid())
    {
        onPackSelectionChanged();
        return;
    }
    Modpack selected_pack =
        privateFilterModel->data(current, Qt::UserRole).value<Modpack>();
    onPackSelectionChanged(&selected_pack);
}

void Page::onPackSelectionChanged(Modpack* pack)
{
    {
        const QSignalBlocker blocker(ui->versionSelectionBox);
        ui->versionSelectionBox->clear();
        if (pack)
        {
            selected = *pack;
            updateDescription(selected);
            bool current_added = false;

            for (int i = 0; i < pack->oldVersions.size(); i++)
            {
                if (pack->currentVersion == pack->oldVersions.at(i))
                {
                    current_added = true;
                }
                ui->versionSelectionBox->addItem(pack->oldVersions.at(i));
            }

            if (!current_added)
            {
                ui->versionSelectionBox->addItem(pack->currentVersion);
            }
            selectedVersion = ui->versionSelectionBox->currentText();
        }
        else
        {
            selected = {};
            selectedVersion.clear();
            currentModpackInfo->clear();
            if (isOpened)
            {
                dialog->setSuggestedPack();
            }
            return;
        }
    }
    suggestCurrent();
}

void Page::onVersionSelectionItemChanged(QString version)
{
    if (version.isEmpty())
    {
        selectedVersion = u""_s;
        return;
    }

    selectedVersion = version;
    suggestCurrent();
}

void Page::onSortingSelectionChanged(QString text)
{
    const FilterModel::Sorting sorting =
        publicFilterModel->getAvailableSortings().value(text);
    publicFilterModel->setSorting(sorting);
    thirdPartyFilterModel->setSorting(sorting);
    privateFilterModel->setSorting(sorting);
}

void Page::onTabChanged(int tab)
{
    if (currentModpackInfo)
    {
        currentModpackInfo->clear();
    }

    if (tab == 1)
    {
        currentModel = thirdPartyFilterModel;
        currentList = ui->thirdPartyPackList;
        currentModpackInfo = ui->thirdPartyPackDescription;
    }
    else if (tab == 2)
    {
        currentModel = privateFilterModel;
        currentList = ui->privatePackList;
        currentModpackInfo = ui->privatePackDescription;
    }
    else
    {
        currentModel = publicFilterModel;
        currentList = ui->publicPackList;
        currentModpackInfo = ui->publicPackDescription;
    }

    const QModelIndex index = currentList->currentIndex();
    if (index.isValid())
    {
        auto pack = currentModel->data(index, Qt::UserRole).value<Modpack>();
        onPackSelectionChanged(&pack);
    }
    else
    {
        onPackSelectionChanged();
    }
}

void Page::onAddPackClicked()
{
    bool ok = false;
    const QString text =
        QInputDialog::getText(this, tr("Add FTB pack"), tr("Enter pack code:"),
                              QLineEdit::Normal, QString(), &ok);
    if (ok && !text.isEmpty())
    {
        ftbPrivatePacks->add(text);
        ftbFetchTask->fetchPrivate({text});
    }
}

void Page::onRemovePackClicked()
{
    const auto index = ui->privatePackList->currentIndex();
    if (!index.isValid())
    {
        return;
    }
    // The view shows the sorted filter model, its rows don't match the rows of
    // the pack list. The list can also change while the question is shown, so
    // keep track of the row.
    const QPersistentModelIndex source_index(
        privateFilterModel->mapToSource(index));
    const Modpack pack = privateListModel->at(source_index.row());
    const auto answer = QMessageBox::question(
        this, tr("Remove pack"),
        tr("Are you sure you want to remove pack %1?").arg(pack.name),
        QMessageBox::Yes | QMessageBox::No);
    if (answer != QMessageBox::Yes)
    {
        return;
    }

    ftbPrivatePacks->remove(pack.packCode);
    if (source_index.isValid())
    {
        privateListModel->remove(source_index.row());
    }
    else
    {
        // The list got reset meanwhile (a private pack finished loading), so
        // look the pack up again
        for (int row = 0; row < privateListModel->rowCount(QModelIndex());
             row++)
        {
            if (privateListModel->at(row).packCode == pack.packCode)
            {
                privateListModel->remove(row);
                break;
            }
        }
    }
    onPackSelectionChanged();
}

}  // namespace LegacyFTB

#include "moc_Page.cpp"
