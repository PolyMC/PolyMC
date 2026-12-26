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

#include "VanillaPage.h"
#include "ui_VanillaPage.h"

#include <QButtonGroup>
#include <QTabBar>
#include <QCheckBox>
#include <QLineEdit>
#include <QPushButton>
#include <QRadioButton>
#include <QStringList>

#include "Application.h"
#include "BaseVersionList.h"
#include "Version.h"
#include "meta/Index.h"
#include "meta/VersionList.h"
#include "minecraft/VanillaInstanceCreationTask.h"
#include "ui/dialogs/NewInstanceDialog.h"
#include "ui/widgets/VersionListView.h"
#include "ui/widgets/VersionSelectWidget.h"

using namespace Qt::StringLiterals;

QIcon VanillaPage::icon() const
{
    return APPLICATION->getThemedIcon(u"minecraft"_s);
}

VanillaPage::VanillaPage(NewInstanceDialog* dialog, QWidget* parent)
    : QWidget(parent), dialog(dialog), ui(new Ui::VanillaPage)
{
    ui->setupUi(this);
    ui->tabWidget->tabBar()->hide();
    connect(ui->versionList, &VersionSelectWidget::selectedVersionChanged, this,
            &VanillaPage::setSelectedVersion);
    filterChanged();
    connect(ui->alphaFilter, &QCheckBox::toggled, this,
            &VanillaPage::filterChanged);
    connect(ui->betaFilter, &QCheckBox::toggled, this,
            &VanillaPage::filterChanged);
    connect(ui->snapshotFilter, &QCheckBox::toggled, this,
            &VanillaPage::filterChanged);
    connect(ui->oldSnapshotFilter, &QCheckBox::toggled, this,
            &VanillaPage::filterChanged);
    connect(ui->releaseFilter, &QCheckBox::toggled, this,
            &VanillaPage::filterChanged);
    connect(ui->experimentsFilter, &QCheckBox::toggled, this,
            &VanillaPage::filterChanged);
    connect(ui->refreshBtn, &QPushButton::clicked, this, &VanillaPage::refresh);

    connect(ui->loaderVersionList, &VersionSelectWidget::selectedVersionChanged,
            this, &VanillaPage::setSelectedLoaderVersion);
    connect(ui->loaderBtnGroup, &QButtonGroup::buttonToggled, this,
            &VanillaPage::onLoaderFilterToggled);
    connect(ui->loaderRefreshBtn, &QPushButton::clicked, this,
            &VanillaPage::loaderRefresh);
    connect(ui->searchEdit, &QLineEdit::textChanged, this,
            &VanillaPage::triggerSearch);
}

void VanillaPage::openedImpl()
{
    suggestCurrent();
    if (!initialized)
    {
        const auto version_list =
            APPLICATION->metadataIndex()->get(u"net.minecraft"_s);
        ui->versionList->initialize(version_list.get());
        initialized = true;
    }
}

void VanillaPage::focusSearch()
{
    ui->searchEdit->setFocus();
    ui->searchEdit->selectAll();
}

void VanillaPage::refresh()
{
    ui->versionList->loadList();
}

void VanillaPage::loaderRefresh()
{
    if (ui->noneFilter->isChecked())
    {
        return;
    }
    ui->loaderVersionList->loadList();
}

void VanillaPage::filterChanged()
{
    QStringList filters;
    if (ui->alphaFilter->isChecked())
    {
        filters << u"(old_alpha)"_s;
    }
    if (ui->betaFilter->isChecked())
    {
        filters << u"(old_beta)"_s;
    }
    if (ui->snapshotFilter->isChecked())
    {
        filters << u"(snapshot)"_s;
    }
    if (ui->oldSnapshotFilter->isChecked())
    {
        filters << u"(old_snapshot)"_s;
    }
    if (ui->releaseFilter->isChecked())
    {
        filters << u"(release)"_s;
    }
    if (ui->experimentsFilter->isChecked())
    {
        filters << u"(experiment)"_s;
    }
    const QString regexp = filters.join(u'|');
    ui->versionList->setRegexpFilter(BaseVersionList::TypeRole, regexp);
}

void VanillaPage::onLoaderFilterToggled(QAbstractButton* /*button*/,
                                        bool checked)
{
    if (!checked)
    {
        return;
    }
    loaderFilterChanged();
}

void VanillaPage::loaderFilterChanged()
{
    if (!m_selectedVersion)
    {
        ui->loaderVersionList->setExactFilter(
            BaseVersionList::ParentVersionRole, u"AAA"_s);  // empty list
        ui->loaderVersionList->setEmptyString(
            tr("No Minecraft version is selected."));
        ui->loaderVersionList->setEmptyMode(VersionListView::String);
        return;
    }

    const QString minecraft_version = m_selectedVersion->descriptor();

    if (ui->noneFilter->isChecked())
    {
        ui->loaderVersionList->setExactFilter(
            BaseVersionList::ParentVersionRole, u"AAA"_s);  // empty list
        ui->loaderVersionList->setEmptyString(tr("No mod loader is selected."));
        ui->loaderVersionList->setEmptyMode(VersionListView::String);
        return;
    }
    else if (ui->forgeFilter->isChecked())
    {
        ui->loaderVersionList->setExactFilter(
            BaseVersionList::ParentVersionRole, minecraft_version);
        m_selectedLoader = u"net.minecraftforge"_s;
    }
    else if (ui->neoForgeFilter->isChecked())
    {
        ui->loaderVersionList->setExactFilter(
            BaseVersionList::ParentVersionRole, minecraft_version);
        m_selectedLoader = u"net.neoforged.neoforge"_s;
    }
    else if (ui->fabricFilter->isChecked())
    {
        // FIXME: dirty hack because the launcher is unaware of Fabric's
        // dependencies
        if (Version(minecraft_version) >= Version(u"1.14"_s))
        {  // Fabric/Quilt supported
            ui->loaderVersionList->setExactFilter(
                BaseVersionList::ParentVersionRole, u""_s);
        }
        else
        {  // Fabric/Quilt unsupported
            ui->loaderVersionList->setExactFilter(
                BaseVersionList::ParentVersionRole, u"AAA"_s);  // clear list
        }
        m_selectedLoader = u"net.fabricmc.fabric-loader"_s;
    }
    else if (ui->quiltFilter->isChecked())
    {
        // FIXME: dirty hack because the launcher is unaware of Quilt's
        // dependencies (same as Fabric)
        if (Version(minecraft_version) >= Version(u"1.14"_s))
        {  // Fabric/Quilt supported
            ui->loaderVersionList->setExactFilter(
                BaseVersionList::ParentVersionRole, u""_s);
        }
        else
        {  // Fabric/Quilt unsupported
            ui->loaderVersionList->setExactFilter(
                BaseVersionList::ParentVersionRole, u"AAA"_s);  // clear list
        }
        m_selectedLoader = u"org.quiltmc.quilt-loader"_s;
    }
    else if (ui->liteLoaderFilter->isChecked())
    {
        ui->loaderVersionList->setExactFilter(
            BaseVersionList::ParentVersionRole, minecraft_version);
        m_selectedLoader = u"com.mumfrey.liteloader"_s;
    }

    const auto version_list = APPLICATION->metadataIndex()->get(m_selectedLoader);
    ui->loaderVersionList->initialize(version_list.get());
    ui->loaderVersionList->selectRecommended();
    ui->loaderVersionList->setEmptyString(
        tr("No versions are currently available for Minecraft %1")
            .arg(minecraft_version));
}

VanillaPage::~VanillaPage()
{
    delete ui;
}

bool VanillaPage::shouldDisplay() const
{
    return true;
}

void VanillaPage::retranslate()
{
    ui->retranslateUi(this);
}

BaseVersionPtr VanillaPage::selectedVersion() const
{
    return m_selectedVersion;
}

BaseVersionPtr VanillaPage::selectedLoaderVersion() const
{
    return m_selectedLoaderVersion;
}

QString VanillaPage::selectedLoader() const
{
    return m_selectedLoader;
}

void VanillaPage::suggestCurrent()
{
    if (!isOpened)
    {
        return;
    }

    if (!m_selectedVersion)
    {
        dialog->setSuggestedPack();
        return;
    }

    // There isn't a selected version if the version list is empty
    if (ui->loaderVersionList->selectedVersion() == nullptr)
    {
        dialog->setSuggestedPack(m_selectedVersion->descriptor(),
                                 new VanillaCreationTask(m_selectedVersion));
    }
    else
    {
        dialog->setSuggestedPack(
            m_selectedVersion->descriptor(),
            new VanillaCreationTask(m_selectedVersion, m_selectedLoader,
                                    m_selectedLoaderVersion));
    }
    dialog->setSuggestedIcon(u"default"_s);
}

void VanillaPage::setSelectedVersion(BaseVersionPtr version)
{
    m_selectedVersion = version;
    loaderFilterChanged();
    suggestCurrent();
}

void VanillaPage::setSelectedLoaderVersion(BaseVersionPtr version)
{
    m_selectedLoaderVersion = version;
    suggestCurrent();
}

void VanillaPage::triggerSearch()
{
    ui->versionList->setFuzzyFilter(BaseVersionList::VersionRole,
                                    ui->searchEdit->text());
}

#include "moc_VanillaPage.cpp"
