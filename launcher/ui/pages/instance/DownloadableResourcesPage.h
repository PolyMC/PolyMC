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

#include <QString>

#include <memory>
#include <vector>

#include "ExternalResourcesPage.h"
#include "ModDownloadTask.h"
#include "QObjectPtr.h"
#include "modplatform/ModTypes.h"

class DownloadableResourcesPage : public ExternalResourcesPage
{
    Q_OBJECT
public:
    DownloadableResourcesPage(MinecraftInstance* instance,
                              ResourceFolderModel* model,
                              QWidget* parent = nullptr);

    void runningStateChanged(bool running) override;

protected:
    // Wire Check for Updates and Disable/Enable Update Check actions
    void setupUpdateActions(ModPlatform::ResourceType type,
                            const QString& tooltip);

    // run the given download tasks
    void runTasks(std::vector<unique_qobject_ptr<ModDownloadTask>> tasks);

protected Q_SLOTS:
    void updateResources();
    void disableUpdates();
    void onDisableUpdatesChange();

private:
    void updateDisableUpdatesAction();
    [[nodiscard]] bool checkAllowUpdate() const;
    void updateUpdateAction();
    void onResourcesUpdateFinished();

    ModPlatform::ResourceType m_resource_type = ModPlatform::Mod;
    bool m_has_update_actions = false;
};
