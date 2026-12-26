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

#include "ModrinthModPage.h"
#include "modplatform/modrinth/ModrinthAPI.h"
#include "ui_ModPage.h"

#include "ModrinthModModel.h"
#include "ui/dialogs/ModDownloadDialog.h"

#include <QItemSelectionModel>

#include <utility>

ModrinthModPage::ModrinthModPage(ModDownloadDialog* dialog,
                                 ModAPI::ResourceType type,
                                 MinecraftInstance* instance,
                                 Modrinth::Source source)
    : ModPage(dialog, type, instance, new ModrinthAPI(source)),
      m_source(std::move(source))
{
    // index is used to set the sorting with the modrinth api
    ui->sortByBox->addItem(tr("Sort by Relevance"));
    ui->sortByBox->addItem(tr("Sort by Downloads"));
    ui->sortByBox->addItem(tr("Sort by Follows"));
    ui->sortByBox->addItem(tr("Sort by Last Updated"));
    ui->sortByBox->addItem(tr("Sort by Newest"));

    initializeListModel(new Modrinth::ListModel(this));
}

bool ModrinthModPage::validateVersion(ModPlatform::IndexedVersion& ver,
                                      QString mcversion,
                                      ModAPI::ModLoaderTypes loaders) const
{
    const bool mc_compatible =
        mcversion.isEmpty() || ver.mcVersion.contains(mcversion);
    if (!mc_compatible)
    {
        return false;
    }

    if (m_resourceType != ModAPI::Mod || loaders == ModAPI::Unspecified)
    {
        return true;
    }

    const auto loader_strings = ModrinthAPI::getModLoaderStrings(loaders);
    if (loader_strings.isEmpty())
    {
        return true;
    }

    for (const auto& remote_loader : std::as_const(ver.loaders))
    {
        if (loader_strings.contains(remote_loader))
        {
            return true;
        }
    }
    return false;
}

#include "moc_ModrinthModPage.cpp"
