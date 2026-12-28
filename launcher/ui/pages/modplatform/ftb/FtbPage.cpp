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
 *      Copyright 2020-2021 Jamie Mansfield <jmansfield@cadixdev.org>
 *      Copyright 2021 Philip T <me@phit.link>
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

#include "FtbPage.h"
#include "ui_FtbPage.h"

#include <QItemSelectionModel>
#include <QKeyEvent>

#include <utility>

#include "Application.h"
#include "MMCStrings.h"
#include "Markdown.h"
#include "modplatform/ftb/FTBPackInstallTask.h"
#include "ui/dialogs/NewInstanceDialog.h"

using namespace Qt::StringLiterals;

namespace
{
bool ftbPackMatches(const QModelIndex& index, const QString& term)
{
    const auto pack = index.data(Qt::UserRole).value<FTB::Modpack>();
    return pack.name.contains(term, Qt::CaseInsensitive);
}

bool ftbSortByPlays(const QModelIndex& left, const QModelIndex& right)
{
    return left.data(Qt::UserRole).value<FTB::Modpack>().plays <
           right.data(Qt::UserRole).value<FTB::Modpack>().plays;
}

bool ftbSortByInstalls(const QModelIndex& left, const QModelIndex& right)
{
    return left.data(Qt::UserRole).value<FTB::Modpack>().installs <
           right.data(Qt::UserRole).value<FTB::Modpack>().installs;
}

bool ftbSortByName(const QModelIndex& left, const QModelIndex& right)
{
    return Strings::naturalCompare(
               left.data(Qt::UserRole).value<FTB::Modpack>().name,
               right.data(Qt::UserRole).value<FTB::Modpack>().name,
               Qt::CaseSensitive) > 0;
}
}  // namespace

QIcon FtbPage::icon() const
{
    return APPLICATION->getThemedIcon(u"ftb_logo"_s);
}

FtbPage::FtbPage(NewInstanceDialog* dialog, QWidget* parent)
    : QWidget(parent), ui(new Ui::FtbPage), dialog(dialog)
{
    ui->setupUi(this);

    filterModel = new PackFilterProxyModel(
        {
            {tr("Sort by Plays"), &ftbSortByPlays},
            {tr("Sort by Installs"), &ftbSortByInstalls},
            {tr("Sort by Name"), &ftbSortByName},
        },
        &ftbPackMatches, this);
    listModel = new Ftb::ListModel(this);
    filterModel->setSourceModel(listModel);
    ui->packView->setModel(filterModel);
    ui->packView->setSortingEnabled(true);
    ui->packView->header()->hide();
    ui->packView->setIndentation(0);

    ui->searchEdit->installEventFilter(this);

    ui->versionSelectionBox->view()->setVerticalScrollBarPolicy(
        Qt::ScrollBarAsNeeded);
    ui->versionSelectionBox->view()->parentWidget()->setMaximumHeight(300);

    ui->sortByBox->addItems(filterModel->sortLabels());
    ui->sortByBox->setCurrentIndex(filterModel->currentSorting());

    connect(ui->searchEdit, &QLineEdit::textChanged, this,
            &FtbPage::triggerSearch);
    connect(ui->sortByBox, &QComboBox::currentIndexChanged, this,
            &FtbPage::onSortingSelectionChanged);
    connect(ui->packView->selectionModel(),
            &QItemSelectionModel::currentChanged, this,
            &FtbPage::onSelectionChanged);
    connect(ui->versionSelectionBox, &QComboBox::currentTextChanged, this,
            &FtbPage::onVersionSelectionChanged);
}

FtbPage::~FtbPage()
{
    delete ui;
}

bool FtbPage::eventFilter(QObject* watched, QEvent* event)
{
    if (watched == ui->searchEdit && event->type() == QEvent::KeyPress)
    {
        auto* key_event = static_cast<QKeyEvent*>(event);
        if (key_event->key() == Qt::Key_Return ||
            key_event->key() == Qt::Key_Enter)
        {
            triggerSearch();
            key_event->accept();
            return true;
        }
    }
    return QWidget::eventFilter(watched, event);
}

bool FtbPage::shouldDisplay() const
{
    return true;
}

void FtbPage::retranslate()
{
    ui->retranslateUi(this);
}

void FtbPage::focusSearch()
{
    ui->searchEdit->setFocus();
    ui->searchEdit->selectAll();
}

void FtbPage::openedImpl()
{
    if (!initialised)
    {
        listModel->request();
        initialised = true;
    }

    if (ui->packView->currentIndex().isValid() && !selected.name.isEmpty())
    {
        ui->packDescription->setHtml(
            Markdown::toHtml(selected.description.toUtf8()));
    }
    suggestCurrent();
}

void FtbPage::closedImpl()
{
    ui->packDescription->clear();
}

void FtbPage::suggestCurrent()
{
    if (!isOpened)
    {
        return;
    }

    if (selectedVersion.isEmpty())
    {
        dialog->setSuggestedPack();
        return;
    }

    QWidget* task_parent =
        dialog->parentWidget() ? dialog->parentWidget() : dialog;
    dialog->setSuggestedPack(
        selected.name, selectedVersion,
        new FTB::PackInstallTask(selected, selectedVersion, task_parent));
    for (const auto& art : std::as_const(selected.art))
    {
        if (art.type == "square"_L1)
        {
            const QString logo_name = selected.name;

            const QString path = listModel->logoPath(selected.id, art.url);
            if (!path.isEmpty())
            {
                dialog->setSuggestedIconFromFile(path + u".small"_s, logo_name);
            }
            break;
        }
    }
}

void FtbPage::triggerSearch()
{
    filterModel->setSearchTerm(ui->searchEdit->text());
}

void FtbPage::onSortingSelectionChanged(int index)
{
    filterModel->setSorting(index);
}

void FtbPage::onSelectionChanged(QModelIndex first, QModelIndex /*second*/)
{
    ui->versionSelectionBox->clear();

    if (!first.isValid())
    {
        selected = {};
        ui->packDescription->clear();
        if (isOpened)
        {
            dialog->setSuggestedPack();
        }
        return;
    }

    selected = filterModel->data(first, Qt::UserRole).value<FTB::Modpack>();

    ui->packDescription->setHtml(
        Markdown::toHtml(selected.description.toUtf8()));

    // reverse foreach, so that the newest versions are first
    for (auto i = selected.versions.size(); i--;)
    {
        ui->versionSelectionBox->addItem(selected.versions.at(i).name);
    }

    suggestCurrent();
}

void FtbPage::onVersionSelectionChanged(QString version)
{
    if (version.isEmpty())
    {
        selectedVersion = u""_s;
        return;
    }

    selectedVersion = version;
    suggestCurrent();
}

#include "moc_FtbPage.cpp"
