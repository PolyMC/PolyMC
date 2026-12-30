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

#include <QComboBox>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QInputDialog>
#include <QItemSelectionModel>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPersistentModelIndex>
#include <QPushButton>
#include <QSignalBlocker>
#include <QSize>
#include <QTabWidget>
#include <QTreeView>
#include <QVBoxLayout>

#include "Application.h"
#include "MMCStrings.h"
#include "Version.h"

#include "ui/dialogs/CustomMessageBox.h"
#include "ui/dialogs/NewInstanceDialog.h"
#include "ui/pages/modplatform/PackFilterProxyModel.h"
#include "ui/widgets/RemoteTextBrowser.h"

#include "modplatform/legacy_ftb/PackFetchTask.h"
#include "modplatform/legacy_ftb/PackInstallTask.h"
#include "modplatform/legacy_ftb/PrivatePackManager.h"
#include "ListModel.h"

using namespace Qt::StringLiterals;

namespace LegacyFTB
{

namespace
{
bool legacyFtbSortByGameVersion(const QModelIndex& left,
                                const QModelIndex& right)
{
    const auto left_pack = left.data(Qt::UserRole).value<Modpack>();
    const auto right_pack = right.data(Qt::UserRole).value<Modpack>();
    return Version(left_pack.mcVersion) < Version(right_pack.mcVersion);
}

bool legacyFtbSortByName(const QModelIndex& left, const QModelIndex& right)
{
    return Strings::naturalCompare(
               left.data(Qt::UserRole).value<Modpack>().name,
               right.data(Qt::UserRole).value<Modpack>().name,
               Qt::CaseSensitive) > 0;
}

PackFilterProxyModel* createLegacyFtbFilterModel(QObject* parent)
{
    return new PackFilterProxyModel(
        {
            {Page::tr("Sort by Game Version"), &legacyFtbSortByGameVersion},
            {Page::tr("Sort by Name"), &legacyFtbSortByName},
        },
        nullptr, parent);
}
}  // namespace

QIcon Page::icon() const
{
    return APPLICATION->getThemedIcon(u"ftb_logo"_s);
}

Page::Page(NewInstanceDialog* dialog, QWidget* parent)
    : QWidget(parent), dialog(dialog)
{
    ftbFetchTask.reset(new PackFetchTask(APPLICATION->network()));
    ftbPrivatePacks.reset(new PrivatePackManager());

    auto* root = new QVBoxLayout(this);
    m_tab_widget = new QTabWidget(this);

    for (int i = 0; i < TabCount; ++i)
    {
        auto* container = new QWidget(m_tab_widget);
        auto* grid = new QGridLayout(container);

        Tab& tab = m_tabs[i];
        tab.m_filter = createLegacyFtbFilterModel(this);
        tab.m_list = new ListModel(this);
        tab.m_filter->setSourceModel(tab.m_list);

        tab.m_view = new QTreeView(container);
        tab.m_view->setAlternatingRowColors(true);
        tab.m_view->setModel(tab.m_filter);
        tab.m_view->setSortingEnabled(true);
        tab.m_view->header()->hide();
        tab.m_view->setIndentation(0);
        tab.m_view->setIconSize(QSize(42, 42));
        tab.m_view->selectionModel()->reset();

        tab.m_description = new RemoteTextBrowser(container);

        grid->addWidget(tab.m_view, 0, 0);
        if (i == PrivateTab)
        {
            m_add_pack_btn = new QPushButton(container);
            m_remove_pack_btn = new QPushButton(container);
            grid->addWidget(m_add_pack_btn, 1, 0);
            grid->addWidget(m_remove_pack_btn, 2, 0);
            grid->addWidget(tab.m_description, 0, 1, 3, 1);

            connect(m_add_pack_btn, &QPushButton::clicked, this,
                    &Page::onAddPackClicked);
            connect(m_remove_pack_btn, &QPushButton::clicked, this,
                    &Page::onRemovePackClicked);
        }
        else
        {
            grid->addWidget(tab.m_description, 0, 1);
        }

        connect(tab.m_view->selectionModel(),
                &QItemSelectionModel::currentChanged, this,
                &Page::onCurrentPackChanged);

        m_tab_widget->addTab(container, QString());
    }
    root->addWidget(m_tab_widget, 1);

    auto* bottom = new QHBoxLayout();
    m_sort_by_box = new QComboBox(this);
    m_sort_by_box->addItems(m_tabs[PublicTab].m_filter->sortLabels());
    m_sort_by_box->setCurrentIndex(
        m_tabs[PublicTab].m_filter->currentSorting());
    bottom->addWidget(m_sort_by_box);

    m_version_label = new QLabel(this);
    m_version_label->setAlignment(Qt::AlignRight | Qt::AlignTrailing |
                                  Qt::AlignVCenter);
    bottom->addWidget(m_version_label);

    m_version_selection_box = new QComboBox(this);
    m_version_selection_box->view()->setVerticalScrollBarPolicy(
        Qt::ScrollBarAsNeeded);
    if (QWidget* popup = m_version_selection_box->view()->parentWidget())
    {
        popup->setMaximumHeight(300);
    }
    m_version_label->setBuddy(m_version_selection_box);
    bottom->addWidget(m_version_selection_box);
    root->addLayout(bottom);

    connect(m_sort_by_box, &QComboBox::currentIndexChanged, this,
            &Page::onSortingSelectionChanged);
    connect(m_version_selection_box, &QComboBox::currentTextChanged, this,
            &Page::onVersionSelectionItemChanged);
    connect(m_tab_widget, &QTabWidget::currentChanged, this,
            &Page::onTabChanged);

    retranslate();
    onTabChanged(m_tab_widget->currentIndex());
}

Page::~Page() = default;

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
    if (activeTab().m_view->currentIndex().isValid() && !selected.name.isEmpty())
    {
        updateDescription(selected);
    }
    suggestCurrent();
}

void Page::closedImpl()
{
    for (const Tab& tab : m_tabs)
    {
        tab.m_description->clear();
    }
}

void Page::updateDescription(const Modpack& pack)
{
    QString mods_list = pack.mods;
    activeTab().m_description->setHtml(
        tr("Pack by %1")
            .arg(u"<b>"_s + pack.author.toHtmlEscaped() + u"</b>"_s) +
        u"<br>Minecraft "_s + pack.mcVersion + u"<br><br>"_s +
        pack.description + u"<ul><li>"_s +
        mods_list.replace(u";"_s, u"</li><li>"_s) + u"</li></ul>"_s);
}

void Page::retranslate()
{
    m_tab_widget->setTabText(PublicTab, tr("Public"));
    m_tab_widget->setTabText(ThirdPartyTab, tr("3rd Party"));
    m_tab_widget->setTabText(PrivateTab, tr("Private"));

    m_tabs[PublicTab].m_view->setAccessibleName(tr("Public FTB modpacks"));
    m_tabs[ThirdPartyTab].m_view->setAccessibleName(
        tr("3rd party FTB modpacks"));
    m_tabs[PrivateTab].m_view->setAccessibleName(tr("Private FTB modpacks"));
    for (const Tab& tab : m_tabs)
    {
        tab.m_description->setAccessibleName(tr("Modpack description"));
    }

    m_add_pack_btn->setText(tr("Add pack"));
    m_remove_pack_btn->setText(tr("Remove selected pack"));
    m_sort_by_box->setAccessibleName(tr("Sort by"));
    m_version_label->setText(tr("Version selected:"));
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
    switch (selected.type)
    {
        case PackType::Public:
            model = m_tabs[PublicTab].m_list;
            break;
        case PackType::ThirdParty:
            model = m_tabs[ThirdPartyTab].m_list;
            break;
        case PackType::Private:
            model = m_tabs[PrivateTab].m_list;
            break;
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
    m_tabs[PublicTab].m_list->fill(official);
    m_tabs[ThirdPartyTab].m_list->fill(thirdparty);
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
    m_tabs[PrivateTab].m_list->addPack(pack);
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

void Page::onCurrentPackChanged(QModelIndex current, QModelIndex /*previous*/)
{
    if (!current.isValid())
    {
        onPackSelectionChanged();
        return;
    }
    Modpack selected_pack = current.data(Qt::UserRole).value<Modpack>();
    onPackSelectionChanged(&selected_pack);
}

void Page::onPackSelectionChanged(Modpack* pack)
{
    {
        const QSignalBlocker blocker(m_version_selection_box);
        m_version_selection_box->clear();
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
                m_version_selection_box->addItem(pack->oldVersions.at(i));
            }

            if (!current_added)
            {
                m_version_selection_box->addItem(pack->currentVersion);
            }
            selectedVersion = m_version_selection_box->currentText();
        }
        else
        {
            selected = {};
            selectedVersion.clear();
            activeTab().m_description->clear();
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

void Page::onSortingSelectionChanged(int index)
{
    for (const Tab& tab : m_tabs)
    {
        tab.m_filter->setSorting(index);
    }
}

void Page::onTabChanged(int tab)
{
    activeTab().m_description->clear();
    m_active_tab = (tab >= 0 && tab < TabCount) ? tab : PublicTab;

    const QModelIndex index = activeTab().m_view->currentIndex();
    if (index.isValid())
    {
        auto pack =
            activeTab().m_filter->data(index, Qt::UserRole).value<Modpack>();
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
    Tab& private_tab = m_tabs[PrivateTab];
    const auto index = private_tab.m_view->currentIndex();
    if (!index.isValid())
    {
        return;
    }
    // The view shows the sorted filter model, its rows don't match the rows of
    // the pack list. The list can also change while the question is shown, so
    // keep track of the row.
    const QPersistentModelIndex source_index(
        private_tab.m_filter->mapToSource(index));
    if (!source_index.isValid())
    {
        return;
    }
    const Modpack pack = private_tab.m_list->at(source_index.row());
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
        private_tab.m_list->remove(source_index.row());
    }
    else
    {
        // The list got reset meanwhile (a private pack finished loading), so
        // look the pack up again
        for (int row = 0; row < private_tab.m_list->rowCount(QModelIndex());
             row++)
        {
            if (private_tab.m_list->at(row).packCode == pack.packCode)
            {
                private_tab.m_list->remove(row);
                break;
            }
        }
    }
    onPackSelectionChanged();
}

}  // namespace LegacyFTB

#include "moc_Page.cpp"
