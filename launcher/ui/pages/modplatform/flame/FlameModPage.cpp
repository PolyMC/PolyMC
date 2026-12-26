// SPDX-License-Identifier: GPL-3.0-only
/*
 *  PolyMC - Minecraft Launcher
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

#include "FlameModPage.h"
#include "modplatform/flame/FlameAPI.h"
#include "ui_ModPage.h"

#include <QComboBox>
#include <QItemSelectionModel>
#include <QPushButton>

#include "Application.h"
#include "FlameModModel.h"
#include "ui/dialogs/ModDownloadDialog.h"

FlameModPage::FlameModPage(ModDownloadDialog* dialog, ModAPI::ResourceType type,
                           MinecraftInstance* instance)
    : ModPage(dialog, type, instance, new FlameAPI())
{
    // index is used to set the sorting with the flame api
    ui->sortByBox->addItem(tr("Sort by Featured"));
    ui->sortByBox->addItem(tr("Sort by Popularity"));
    ui->sortByBox->addItem(tr("Sort by Last Updated"));
    ui->sortByBox->addItem(tr("Sort by Name"));
    ui->sortByBox->addItem(tr("Sort by Author"));
    ui->sortByBox->addItem(tr("Sort by Downloads"));

    initializeListModel(new FlameMod::ListModel(this));
}

QIcon FlameModPage::icon() const
{
    return APPLICATION->getThemedIcon(QStringLiteral("flame"));
}

bool FlameModPage::validateVersion(ModPlatform::IndexedVersion& version,
                                   QString minecraft,
                                   ModAPI::ModLoaderTypes loaders) const
{
    if (version.downloadUrl.isEmpty())
    {
        return false;
    }

    if (!minecraft.isEmpty() && !version.mcVersion.contains(minecraft))
    {
        return false;
    }

    if (m_resourceType == ModAPI::Mod && loaders != ModAPI::Unspecified &&
        !version.loaders.isEmpty())
    {
        const auto loader_strings = FlameAPI::getModLoaderStrings(loaders);
        if (!loader_strings.isEmpty())
        {
            for (const auto& remote_loader : std::as_const(version.loaders))
            {
                if (loader_strings.contains(remote_loader))
                {
                    return true;
                }
            }
            return false;
        }
    }

    return true;
}

bool FlameModPage::optedOut(ModPlatform::IndexedVersion& version) const
{
    return version.downloadUrl.isEmpty();
}

#include "moc_FlameModPage.cpp"
