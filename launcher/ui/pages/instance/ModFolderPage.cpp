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

#include "ui/dialogs/CustomMessageBox.h"
#include "ui/dialogs/ModDownloadDialog.h"
#include "ui/dialogs/ModUpdateDialog.h"

#include "minecraft/MinecraftInstance.h"
#include "minecraft/PackProfile.h"
#include "minecraft/VersionFilterData.h"
#include "minecraft/mod/MetadataHandler.h"
#include "minecraft/mod/Mod.h"

#include "modplatform/ModAPI.h"

ModFolderPage::ModFolderPage(BaseInstance* inst,
                             std::shared_ptr<ModFolderModel> mods,
                             QWidget* parent)
    : DownloadableResourcesPage(inst, mods, parent), m_modModel(mods)
{
    // This is structured like that so that these changes
    // do not affect the Resource pack and Shader pack tabs
    {
        setupDownloadAction(tr("Download mods"),
                            tr("Download mods from online mod platforms"));
        connect(ui->actionDownloadItem, &QAction::triggered, this,
                &ModFolderPage::installMods);

        ui->actionUpdateItem->setToolTip(
            tr("Try to check or update all selected mods (all mods if none are "
               "selected)"));
        ui->actionsToolbar->insertActionAfter(ui->actionAddItem,
                                              ui->actionUpdateItem);
        connect(ui->actionUpdateItem, &QAction::triggered, this,
                &ModFolderPage::updateMods);

        connect(ui->actionDisableUpdates, &QAction::triggered, this,
                &ModFolderPage::disableUpdates);
        connect(ui->treeView->selectionModel(),
                &QItemSelectionModel::selectionChanged, this,
                &ModFolderPage::updateDisableUpdatesAction);

        connect(ui->treeView->selectionModel(),
                &QItemSelectionModel::selectionChanged, this,
                &ModFolderPage::updateUpdateAction);

        connect(mods.get(), &ModFolderModel::rowsInserted, this,
                &ModFolderPage::updateUpdateAction);

        connect(mods.get(), &ModFolderModel::rowsRemoved, this,
                &ModFolderPage::updateUpdateAction);

        connect(mods.get(), &ModFolderModel::updateFinished, this,
                &ModFolderPage::onModsUpdateFinished);

        ModFolderPage::runningStateChanged(m_instance &&
                                           m_instance->isRunning());
    }
}

void ModFolderPage::updateDisableUpdatesAction()
{
    ui->actionDisableUpdates->setEnabled(
        m_controlsEnabled && ui->treeView->selectionModel()->hasSelection());
    onDisableUpdatesChange();
}

bool ModFolderPage::checkAllowUpdate()
{
    return m_controlsEnabled &&
           (ui->treeView->selectionModel()->hasSelection() ||
            !m_modModel->empty());
}

void ModFolderPage::updateUpdateAction()
{
    ui->actionUpdateItem->setEnabled(checkAllowUpdate());
}

void ModFolderPage::onModsUpdateFinished()
{
    ui->actionUpdateItem->setEnabled(checkAllowUpdate());

    // Prevent a weird crash when trying to open the mods page
    // twice in a session o.O
    disconnect(m_modModel.get(), &ModFolderModel::updateFinished, this, 0);
}

void ModFolderPage::runningStateChanged(bool running)
{
    ExternalResourcesPage::runningStateChanged(running);
    updateUpdateAction();
    updateDisableUpdatesAction();
}

bool ModFolderPage::shouldDisplay() const
{
    return true;
}

bool ModFolderPage::onSelectionChanged(const QModelIndex& current,
                                       const QModelIndex& /*previous*/)
{
    auto sourceCurrent = m_filterModel->mapToSource(current);
    int row = sourceCurrent.row();
    Mod const* m = m_modModel->at(row);
    if (m)
    {
        ui->frame->updateWithMod(*m);
    }

    return true;
}

void ModFolderPage::removeItem()
{
    if (!m_controlsEnabled)
    {
        return;
    }

    auto selection = m_filterModel->mapSelectionToSource(
        ui->treeView->selectionModel()->selection());
    m_modModel->deleteMods(selection.indexes());
}

void ModFolderPage::installMods()
{
    if (!m_controlsEnabled)
    {
        return;
    }
    if (m_instance->typeName() != "Minecraft")
    {
        return;  // this is a null instance or a legacy instance
    }

    auto profile =
        static_cast<MinecraftInstance*>(m_instance)->getPackProfile();
    if (profile->getModLoaders() == ModAPI::Unspecified)
    {
        QMessageBox::critical(this, tr("Error"),
                              tr("Please install a mod loader first!"));
        return;
    }

    ModDownloadDialog mdownload(m_modModel, this, ModAPI::Mod, m_instance);
    if (mdownload.exec())
    {
        runTasks(mdownload.getTasks());
    }
}

void ModFolderPage::updateMods()
{
    if (!m_controlsEnabled)
    {
        return;
    }

    bool was_watching = m_modModel->stopWatching();

    auto selection =
        m_filterModel
            ->mapSelectionToSource(ui->treeView->selectionModel()->selection())
            .indexes();
    auto mods_list = m_modModel->selectedMods(selection);

    bool use_all = mods_list.empty();
    if (use_all)
    {
        mods_list = m_modModel->allMods();
    }

    auto tempModList = mods_list;
    for (auto mod : tempModList)
    {
        if (mod->metadata() && mod->metadata()->hasDoUpdates() &&
            mod->metadata()->do_updates == "false")
        {
            mods_list.removeAll(mod);
        }
    }

    ModUpdateDialog update_dialog(this, ModAPI::Mod, m_instance, m_modModel,
                                  mods_list);
    update_dialog.checkCandidates();

    if (update_dialog.aborted())
    {
        CustomMessageBox::selectable(this, tr("Aborted"),
                                     tr("The mod updater was aborted!"),
                                     QMessageBox::Warning)
            ->show();
    }
    else if (update_dialog.noUpdates())
    {
        // The list can be empty here, when updates are disabled for all the
        // mods
        QString message;
        if (mods_list.size() == 1)
        {
            message =
                tr("'%1' is up-to-date! :)").arg(mods_list.front()->name());
        }
        else if (use_all)
        {
            message = tr("All mods are up-to-date! :)");
        }
        else
        {
            message = tr("All selected mods are up-to-date! :)");
        }
        CustomMessageBox::selectable(this, tr("Update checker"), message)
            ->exec();
    }
    else if (update_dialog.exec())
    {
        runTasks(update_dialog.getTasks());
    }

    if (was_watching)
    {
        m_modModel->startWatching();
    }
}

void ModFolderPage::disableUpdates()
{
    if (!m_controlsEnabled)
    {
        return;
    }

    bool was_watching = m_modModel->stopWatching();

    auto selection =
        m_filterModel
            ->mapSelectionToSource(ui->treeView->selectionModel()->selection())
            .indexes();
    auto mods_list = m_modModel->selectedMods(selection);

    QList<Mod*> missing_metadata;
    for (auto* mod : std::as_const(mods_list))
    {
        if (!mod->metadata())
        {
            missing_metadata.append(mod);
        }
    }

    const bool generated_single =
        mods_list.length() == 1 && missing_metadata.length() == 1;

    if (!missing_metadata.isEmpty())
    {
        QPointer<ModFolderPage> self(this);
        auto model = m_modModel;
        ModUpdateDialog metadataGenDialog(this, ModAPI::Mod, m_instance,
                                          m_modModel, missing_metadata, false);
        metadataGenDialog.ensureMetadata();
        if (!self)
        {
            if (was_watching)
            {
                model->startWatching();
            }
            return;
        }
    }

    if (!generated_single)
    {
        QDir dir = m_modModel->indexDir();
        for (const auto& mod : std::as_const(mods_list))
        {
            if (mod->metadata())
            {
                mod->metadata()->do_updates =
                    (mod->metadata()->hasDoUpdates() &&
                     mod->metadata()->do_updates == "true")
                        ? "false"
                        : "true";
                Metadata::update(dir, *(mod->metadata()));
            }
        }
    }

    onDisableUpdatesChange();

    if (was_watching)
    {
        m_modModel->startWatching();
    }
}

void ModFolderPage::onDisableUpdatesChange()
{
    auto selection =
        m_filterModel
            ->mapSelectionToSource(ui->treeView->selectionModel()->selection())
            .indexes();
    auto mods_list = m_modModel->selectedMods(selection);

    if (ui->treeView->selectionModel()->hasSelection() && !mods_list.isEmpty())
    {
        if (mods_list.length() > 1)
        {
            ui->actionDisableUpdates->setText(tr("Invert Update Check"));
        }
        else if (mods_list.first()->metadata() &&
                 mods_list.first()->metadata()->hasDoUpdates() &&
                 mods_list.first()->metadata()->do_updates == "true")
        {
            ui->actionDisableUpdates->setText(tr("Disable Update Check"));
        }
        else if (!mods_list.first()->metadata())
        {
            ui->actionDisableUpdates->setText(tr("Generate Metadata"));
        }
        else
        {
            ui->actionDisableUpdates->setText(tr("Enable Update Check"));
        }
    }
    else
    {
        ui->actionDisableUpdates->setText(tr("Disable Update Check"));
    }
}

CoreModFolderPage::CoreModFolderPage(BaseInstance* inst,
                                     std::shared_ptr<ModFolderModel> mods,
                                     QWidget* parent)
    : ModFolderPage(inst, mods, parent)
{
}

bool CoreModFolderPage::shouldDisplay() const
{
    if (ModFolderPage::shouldDisplay())
    {
        auto inst = dynamic_cast<MinecraftInstance*>(m_instance);
        if (!inst)
        {
            return true;
        }

        auto version = inst->getPackProfile();

        if (!version)
        {
            return true;
        }
        if (!version->getComponent("net.minecraftforge"))
        {
            return false;
        }
        if (!version->getComponent("net.minecraft"))
        {
            return false;
        }
        if (version->getComponent("net.minecraft")->getReleaseDateTime() <
            g_VersionFilterData.legacyCutoffDate)
        {
            return true;
        }
    }
    return false;
}

#include "moc_ModFolderPage.cpp"
