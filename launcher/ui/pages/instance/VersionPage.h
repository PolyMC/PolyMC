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

#pragma once

#include <QMainWindow>
#include <QModelIndex>
#include <QPoint>
#include <QSortFilterProxyModel>
#include <QString>

#include <memory>

#include "minecraft/Component.h"
#include "minecraft/MinecraftInstance.h"
#include "minecraft/PackProfile.h"
#include "ui/pages/BasePage.h"

namespace Ui
{
class VersionPage;
}

class VersionPage : public QMainWindow, public BasePage
{
    Q_OBJECT

public:
    explicit VersionPage(MinecraftInstance* instance, QWidget* parent = nullptr);
    virtual ~VersionPage();
    virtual QString displayName() const override
    {
        return tr("Version");
    }
    virtual QIcon icon() const override;
    virtual QString id() const override
    {
        return QStringLiteral("version");
    }
    virtual QString helpPage() const override
    {
        return QStringLiteral("Instance-Version");
    }
    virtual bool shouldDisplay() const override;
    void retranslate() override;
    void focusSearch() override;

private Q_SLOTS:
    void on_actionChange_version_triggered();
    void on_actionInstall_Forge_triggered();
    void on_actionInstall_NeoForge_triggered();
    void on_actionInstall_Fabric_triggered();
    void on_actionInstall_Quilt_triggered();
    void on_actionAdd_Empty_triggered();
    void on_actionInstall_LiteLoader_triggered();
    void on_actionReload_triggered();
    void on_actionRemove_triggered();
    void on_actionMove_up_triggered();
    void on_actionMove_down_triggered();
    void on_actionAdd_to_Minecraft_jar_triggered();
    void on_actionReplace_Minecraft_jar_triggered();
    void on_actionRevert_triggered();
    void on_actionEdit_triggered();
    void on_actionInstall_mods_triggered();
    void on_actionCustomize_triggered();
    void on_actionDownload_All_triggered();

    void on_actionMinecraftFolder_triggered();
    void on_actionLibrariesFolder_triggered();

    void updateVersionControls();

private:
    Component* current() const;
    int currentRow() const;
    void updateButtons(int row = -1);
    void preselect(int row = 0);
    int doUpdate();

protected:
    QMenu* createPopupMenu() override;

    /// FIXME: this shouldn't be necessary!
    bool reloadPackProfile();

private:
    Ui::VersionPage* ui;
    QSortFilterProxyModel* m_filterModel;
    PackProfile* m_profile = nullptr;
    MinecraftInstance* m_inst;
    int currentIdx = 0;
    bool controlsEnabled = false;

public Q_SLOTS:
    void versionCurrent(const QModelIndex& current,
                        const QModelIndex& previous);

private Q_SLOTS:
    void updateRunningStatus(bool running);
    void onGameUpdateError(QString error);
    void packageCurrent(const QModelIndex& current,
                        const QModelIndex& previous);
    void showContextMenu(const QPoint& pos);
    void onFilterTextChanged(const QString& text);
};
