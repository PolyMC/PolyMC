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

#pragma once

#include <QDialog>
#include <QVBoxLayout>
#include <QString>

#include <memory>

#include "minecraft/mod/ResourceFolderModel.h"

class MinecraftInstance;
class ExternalResourcesPage;

class WorldDataPacksDialog : public QDialog
{
    Q_OBJECT
public:
    WorldDataPacksDialog(MinecraftInstance* instance, const QString& world,
                         const QString& directory, QWidget* parent);

    ~WorldDataPacksDialog();

private Q_SLOTS:
    void focusSearch();

private:
    std::unique_ptr<ResourceFolderModel> m_model;
    QVBoxLayout* m_verticalLayout;
    ExternalResourcesPage* m_page;
};
