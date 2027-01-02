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

#include <QAbstractItemView>
#include <QComboBox>
#include <QItemSelectionModel>
#include <QLineEdit>

#include <utility>

#include "Application.h"
#include "MMCStrings.h"
#include "Markdown.h"
#include "modplatform/ftb/FTBPackInstallTask.h"
#include "ui/InstancePrompts.h"
#include "ui/dialogs/NewInstanceDialog.h"
#include "ui/pages/modplatform/ModpackBrowserUi.h"
#include "ui/widgets/RemoteTextBrowser.h"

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
    : QWidget(parent), dialog(dialog)
{
    ModpackBrowserUi::Config config;
    config.m_view_kind = ModpackBrowserUi::ViewKind::Tree;
    config.m_clear_button_enabled = true;
    m_ui = new ModpackBrowserUi(this, config);

    filterModel = new PackFilterProxyModel(
        {
            {tr("Sort by Plays"), &ftbSortByPlays},
            {tr("Sort by Installs"), &ftbSortByInstalls},
            {tr("Sort by Name"), &ftbSortByName},
        },
        &ftbPackMatches, this);
    listModel = new Ftb::ListModel(this);
    filterModel->setSourceModel(listModel);
    m_ui->m_pack_view->setModel(filterModel);

    m_ui->m_sort_by_box->addItems(filterModel->sortLabels());
    m_ui->m_sort_by_box->setCurrentIndex(filterModel->currentSorting());

    connect(m_ui->m_search_edit, &QLineEdit::textChanged, this,
            &FtbPage::triggerSearch);
    connect(m_ui, &ModpackBrowserUi::searchSubmitted, this,
            &FtbPage::triggerSearch);
    connect(m_ui->m_sort_by_box, &QComboBox::currentIndexChanged, this,
            &FtbPage::onSortingSelectionChanged);
    connect(m_ui->m_pack_view->selectionModel(),
            &QItemSelectionModel::currentChanged, this,
            &FtbPage::onSelectionChanged);
    connect(m_ui->m_version_selection_box, &QComboBox::currentTextChanged, this,
            &FtbPage::onVersionSelectionChanged);

    retranslate();
}

bool FtbPage::shouldDisplay() const
{
    return true;
}

void FtbPage::retranslate()
{
    m_ui->setTexts(tr("Search FTB modpacks"), tr("FTB modpacks"));
}

void FtbPage::focusSearch()
{
    m_ui->focusSearch();
}

void FtbPage::openedImpl()
{
    if (!initialised)
    {
        listModel->request();
        initialised = true;
    }

    if (m_ui->m_pack_view->currentIndex().isValid() && !selected.name.isEmpty())
    {
        m_ui->m_pack_description->setHtml(
            Markdown::toHtml(selected.description.toUtf8()));
    }
    suggestCurrent();
}

void FtbPage::closedImpl()
{
    m_ui->m_pack_description->clear();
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
        new FTB::PackInstallTask(selected, selectedVersion,
                                 makeGuiPromptHandler(task_parent)));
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
    filterModel->setSearchTerm(m_ui->m_search_edit->text());
}

void FtbPage::onSortingSelectionChanged(int index)
{
    filterModel->setSorting(index);
}

void FtbPage::onSelectionChanged(QModelIndex first, QModelIndex /*second*/)
{
    m_ui->m_version_selection_box->clear();

    if (!first.isValid())
    {
        selected = {};
        m_ui->m_pack_description->clear();
        if (isOpened)
        {
            dialog->setSuggestedPack();
        }
        return;
    }

    selected = filterModel->data(first, Qt::UserRole).value<FTB::Modpack>();

    m_ui->m_pack_description->setHtml(
        Markdown::toHtml(selected.description.toUtf8()));

    // reverse foreach, so that the newest versions are first
    for (auto i = selected.versions.size(); i--;)
    {
        m_ui->m_version_selection_box->addItem(selected.versions.at(i).name);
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
