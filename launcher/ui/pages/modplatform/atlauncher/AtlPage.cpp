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

#include "AtlPage.h"

#include "Application.h"
#include "BuildConfig.h"
#include "MMCStrings.h"
#include "Version.h"

#include "AtlUserInteractionSupportImpl.h"
#include "modplatform/atlauncher/ATLPackInstallTask.h"
#include "ui/InstancePrompts.h"
#include "ui/dialogs/NewInstanceDialog.h"
#include "ui/pages/modplatform/ModpackBrowserUi.h"
#include "ui/widgets/RemoteTextBrowser.h"

#include <QAbstractItemView>
#include <QComboBox>
#include <QItemSelectionModel>
#include <QLineEdit>
#include <utility>

using namespace Qt::StringLiterals;

namespace
{
bool atlPackMatches(const QModelIndex& index, const QString& term)
{
    const auto pack =
        index.data(Qt::UserRole).value<ATLauncher::IndexedPack>();
    return pack.name.contains(term, Qt::CaseInsensitive);
}

bool atlSortByPopularity(const QModelIndex& left, const QModelIndex& right)
{
    return left.data(Qt::UserRole).value<ATLauncher::IndexedPack>().position >
           right.data(Qt::UserRole).value<ATLauncher::IndexedPack>().position;
}

bool atlSortByGameVersion(const QModelIndex& left, const QModelIndex& right)
{
    const auto left_pack =
        left.data(Qt::UserRole).value<ATLauncher::IndexedPack>();
    const auto right_pack =
        right.data(Qt::UserRole).value<ATLauncher::IndexedPack>();
    return Version(left_pack.versions.at(0).minecraft) <
           Version(right_pack.versions.at(0).minecraft);
}

bool atlSortByName(const QModelIndex& left, const QModelIndex& right)
{
    return Strings::naturalCompare(
               left.data(Qt::UserRole).value<ATLauncher::IndexedPack>().name,
               right.data(Qt::UserRole).value<ATLauncher::IndexedPack>().name,
               Qt::CaseSensitive) > 0;
}
}  // namespace

QIcon AtlPage::icon() const
{
    return APPLICATION->getThemedIcon(u"atlauncher"_s);
}

AtlPage::AtlPage(NewInstanceDialog* dialog, QWidget* parent)
    : QWidget(parent), dialog(dialog)
{
    ModpackBrowserUi::Config config;
    config.m_view_kind = ModpackBrowserUi::ViewKind::Tree;
    config.m_notice_placement = ModpackBrowserUi::NoticePlacement::BelowSearch;
    config.m_clear_button_enabled = true;
    config.m_icon_size = QSize(96, 48);
    m_ui = new ModpackBrowserUi(this, config);

    filterModel = new PackFilterProxyModel(
        {
            {tr("Sort by Popularity"), &atlSortByPopularity},
            {tr("Sort by Game Version"), &atlSortByGameVersion},
            {tr("Sort by Name"), &atlSortByName},
        },
        &atlPackMatches, this);
    listModel = new Atl::ListModel(this);
    filterModel->setSourceModel(listModel);
    m_ui->m_pack_view->setModel(filterModel);

    m_ui->m_sort_by_box->addItems(filterModel->sortLabels());
    m_ui->m_sort_by_box->setCurrentIndex(filterModel->currentSorting());

    connect(m_ui->m_search_edit, &QLineEdit::textChanged, this,
            &AtlPage::triggerSearch);
    connect(m_ui, &ModpackBrowserUi::searchSubmitted, this,
            &AtlPage::triggerSearch);
    connect(m_ui->m_sort_by_box, &QComboBox::currentIndexChanged, this,
            &AtlPage::onSortingSelectionChanged);
    connect(m_ui->m_pack_view->selectionModel(),
            &QItemSelectionModel::currentChanged, this,
            &AtlPage::onSelectionChanged);
    connect(m_ui->m_version_selection_box, &QComboBox::currentTextChanged, this,
            &AtlPage::onVersionSelectionChanged);

    retranslate();
}

bool AtlPage::shouldDisplay() const
{
    return true;
}

void AtlPage::retranslate()
{
    m_ui->setTexts(
        tr("Search and filter modpacks"), tr("ATLauncher modpacks"),
        tr("Warning: This is still a work in progress. If you run into issues "
           "with the imported modpack, it may be a bug."));
}

void AtlPage::focusSearch()
{
    m_ui->focusSearch();
}

void AtlPage::openedImpl()
{
    if (!initialized)
    {
        listModel->request();
        initialized = true;
    }

    if (m_ui->m_pack_view->currentIndex().isValid() && !selected.name.isEmpty())
    {
        QString description = selected.description;
        m_ui->m_pack_description->setHtml(
            description.replace(u"\n"_s, u"<br>"_s));
    }
    suggestCurrent();
}

void AtlPage::closedImpl()
{
    m_ui->m_pack_description->clear();
}

void AtlPage::suggestCurrent()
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

    QWidget* dialog_parent =
        dialog->parentWidget() ? dialog->parentWidget() : dialog;
    auto* support = new AtlUserInteractionSupportImpl(dialog_parent);
    auto* task = new ATLauncher::PackInstallTask(support, selected.name,
                                                 selectedVersion);
    task->setPromptHandler(makeGuiPromptHandler(dialog_parent));
    support->setParent(task);
    dialog->setSuggestedPack(selected.name, selectedVersion, task);

    const QString logo_name = selected.safeName;
    const QString url =
        QString(QString::fromUtf8(BuildConfig.ATL_DOWNLOAD_SERVER_URL) + u"launcher/images/%1.png"_s)
            .arg(selected.safeName.toLower());
    const QString path = listModel->logoPath(selected.safeName, url);
    if (!path.isEmpty())
    {
        dialog->setSuggestedIconFromFile(path, logo_name);
    }
}

void AtlPage::triggerSearch()
{
    filterModel->setSearchTerm(m_ui->m_search_edit->text());
}

void AtlPage::onSortingSelectionChanged(int index)
{
    filterModel->setSorting(index);
}

void AtlPage::onSelectionChanged(QModelIndex first, QModelIndex /*second*/)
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

    selected =
        filterModel->data(first, Qt::UserRole).value<ATLauncher::IndexedPack>();

    QString description = selected.description;
    m_ui->m_pack_description->setHtml(description.replace(u"\n"_s, u"<br>"_s));

    for (const auto& version : std::as_const(selected.versions))
    {
        m_ui->m_version_selection_box->addItem(version.version);
    }

    suggestCurrent();
}

void AtlPage::onVersionSelectionChanged(QString version)
{
    if (version.isEmpty())
    {
        selectedVersion = u""_s;
        return;
    }

    selectedVersion = version;
    suggestCurrent();
}

#include "moc_AtlPage.cpp"
