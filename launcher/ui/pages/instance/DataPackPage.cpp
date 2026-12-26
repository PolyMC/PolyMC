// SPDX-License-Identifier: GPL-3.0-only
/*
 *  PolyMC - Minecraft Launcher
 *  Copyright (c) 2026 crueter <crueter@crueter.xyz>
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
 */

#include "DataPackPage.h"
#include "Application.h"
#include "modplatform/ModAPI.h"
#include "ui/dialogs/ModDownloadDialog.h"

#include <QAction>

DataPackPage::DataPackPage(MinecraftInstance* instance,
                           DataPackFolderModel* model,
                           QWidget* parent)
    : DownloadableResourcesPage(instance, model, parent)
{
    ui->actionViewConfigs->setVisible(false);
    setAllowAddWhileRunning(true);

    setupDownloadAction(tr("Download Data Packs"),
                        tr("Download data packs from online mod platforms"));
    connect(ui->actionDownloadItem, &QAction::triggered, this,
            &DataPackPage::installDataPacks);

    setupUpdateActions(
        ModAPI::DataPack,
        tr("Try to check or update all selected data packs (all data packs if "
           "none are selected)"));
}

QIcon DataPackPage::icon() const
{
    return APPLICATION->getThemedIcon(QStringLiteral("datapacks"));
}

void DataPackPage::installDataPacks()
{
    if (!canAdd())
    {
        return;
    }

    ModDownloadDialog download_dialog(m_model, this, ModAPI::DataPack,
                                      m_instance);
    if (download_dialog.exec())
    {
        runTasks(download_dialog.getTasks());
    }
}

#include "moc_DataPackPage.cpp"
