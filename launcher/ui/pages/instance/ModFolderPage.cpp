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

#include "ModFolderPage.h"
#include "ui_ExternalResourcesPage.h"

#include <QAction>
#include <QDir>
#include <QItemSelectionModel>
#include <QMessageBox>
#include <QPointer>
#include <QString>

#include <utility>

#include "Application.h"
#include "ui/dialogs/ModDownloadDialog.h"

#include "minecraft/Component.h"
#include "minecraft/MinecraftInstance.h"
#include "minecraft/PackProfile.h"
#include "minecraft/VersionFilterData.h"
#include "minecraft/mod/Mod.h"

#include "modplatform/ModAPI.h"

using namespace Qt::StringLiterals;

QIcon ModFolderPage::icon() const
{
    return APPLICATION->getThemedIcon(u"loadermods"_s);
}

QIcon CoreModFolderPage::icon() const
{
    return APPLICATION->getThemedIcon(u"coremods"_s);
}

ModFolderPage::ModFolderPage(MinecraftInstance* instance,
                             ModFolderModel* mods,
                             QWidget* parent)
    : DownloadableResourcesPage(instance, mods, parent), m_modModel(mods)
{
    setupDownloadAction(tr("Download mods"),
                        tr("Download mods from online mod platforms"));
    connect(ui->actionDownloadItem, &QAction::triggered, this,
            &ModFolderPage::installMods);

    setupUpdateActions(
        ModAPI::Mod,
        tr("Try to check or update all selected mods (all mods if none are "
           "selected)"));

    DownloadableResourcesPage::runningStateChanged(m_instance->isRunning());
}

bool ModFolderPage::shouldDisplay() const
{
    return true;
}

bool ModFolderPage::onSelectionChanged(const QModelIndex& current,
                                       const QModelIndex& /*previous*/)
{
    const auto source_current = m_filterModel->mapToSource(current);
    if (!source_current.isValid())
    {
        return true;
    }
    const int row = source_current.row();
    ui->frame->updateWithMod(static_cast<Mod&>(m_modModel->at(row)));

    return true;
}

void ModFolderPage::removeItem()
{
    if (!m_controlsEnabled)
    {
        return;
    }

    const auto selection = m_filterModel->mapSelectionToSource(
        ui->treeView->selectionModel()->selection());
    m_modModel->deleteMods(selection.indexes());
}

void ModFolderPage::installMods()
{
    if (!m_controlsEnabled)
    {
        return;
    }
    if (m_instance->typeName() != "Minecraft"_L1)
    {
        return;  // this is a null instance or a legacy instance
    }

    const auto profile =
        static_cast<MinecraftInstance*>(m_instance)->getPackProfile();
    if (profile->getModLoaders() == ModAPI::Unspecified)
    {
        const auto reply = QMessageBox::question(
            this, tr("Missing Mod Loader"),
            tr("No recognized mod loader was detected on this instance. "
               "You can still browse and select a loader manually in Filter "
               "options.\n\nDo you want to continue?"),
            QMessageBox::Yes | QMessageBox::No, QMessageBox::No);
        if (reply != QMessageBox::Yes)
        {
            return;
        }
    }

    ModDownloadDialog download_dialog(m_modModel, this, ModAPI::Mod,
                                      m_instance);
    if (download_dialog.exec())
    {
        runTasks(download_dialog.getTasks());
    }
}

CoreModFolderPage::CoreModFolderPage(MinecraftInstance* instance,
                                     ModFolderModel* mods,
                                     QWidget* parent)
    : ModFolderPage(instance, mods, parent)
{
}

bool CoreModFolderPage::shouldDisplay() const
{
    if (!m_instance)
    {
        return true;
    }

    const auto profile = m_instance->getPackProfile();
    if (!profile->getComponent(u"net.minecraftforge"_s))
    {
        return false;
    }
    if (!profile->getComponent(u"net.minecraft"_s))
    {
        return false;
    }
    return profile->getComponent(u"net.minecraft"_s)->getReleaseDateTime() <
           g_version_filter_data.legacyCutoffDate;
}

#include "moc_ModFolderPage.cpp"
