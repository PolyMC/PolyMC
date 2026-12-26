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

#include "TexturePackPage.h"
#include "Application.h"
#include "modplatform/ModAPI.h"
#include "ui/dialogs/ModDownloadDialog.h"

#include <QAction>

TexturePackPage::TexturePackPage(MinecraftInstance* instance,
                                 TexturePackFolderModel* model,
                                 QWidget* parent)
    : DownloadableResourcesPage(instance, model, parent)
{
    ui->actionViewConfigs->setVisible(false);
    setAllowAddWhileRunning(true);

    setupDownloadAction(tr("Download Texture Packs"),
                        tr("Download texture packs from online mod platforms"));
    connect(ui->actionDownloadItem, &QAction::triggered, this,
            &TexturePackPage::installTexturePacks);
}

QIcon TexturePackPage::icon() const
{
    return APPLICATION->getThemedIcon(QStringLiteral("resourcepacks"));
}

void TexturePackPage::installTexturePacks()
{
    if (!canAdd())
    {
        return;
    }

    ModDownloadDialog download_dialog(m_model, this, ModAPI::ResourcePack,
                                      m_instance);
    if (download_dialog.exec())
    {
        runTasks(download_dialog.getTasks());
    }
}

#include "moc_TexturePackPage.cpp"
