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
 */

#pragma once

#include <QDialog>
#include <QHash>
#include <QList>
#include <QString>
#include <QVBoxLayout>
#include <map>
#include <memory>
#include <vector>

#include "modplatform/ModTypes.h"

#include "ModDownloadTask.h"
#include "minecraft/mod/ResourceFolderModel.h"
#include "ui/pages/BasePageProvider.h"

class MinecraftInstance;
class PageContainer;
class QDialogButtonBox;

class ModDownloadDialog final : public QDialog, public BasePageProvider
{
    Q_OBJECT

public:
    explicit ModDownloadDialog(ResourceFolderModel* mods,
                               QWidget* parent, ModPlatform::ResourceType type,
                               MinecraftInstance* instance);
    ~ModDownloadDialog() override = default;

    QString dialogTitle() override;
    QList<BasePage*> getPages() override;

    void addSelectedMod(const QString& name,
                        unique_qobject_ptr<ModDownloadTask> task);
    void removeSelectedMod(const QString& name = QString());
    bool isModSelected(const QString& name, const QString& filename) const;
    bool isModSelected(const QString& name) const;

    std::vector<unique_qobject_ptr<ModDownloadTask>> getTasks();
    ResourceFolderModel* mods;

public Q_SLOTS:
    void confirm();
    void accept() override;
    void reject() override;

private Q_SLOTS:
    void selectedPageChanged(BasePage* previous, BasePage* selected);

private:
    // Adds the dependencies of the picked mods, returns false to go back
    bool resolveDependencies();

    PageContainer* m_container = nullptr;
    QDialogButtonBox* m_buttons = nullptr;
    QVBoxLayout* m_verticalLayout = nullptr;

    std::map<QString, unique_qobject_ptr<ModDownloadTask>> modTask;
    // Dependencies added to modTask, and the mod needing them
    QHash<QString, QString> m_required_by;
    ModPlatform::ResourceType m_type;
    QString m_typeString;
    MinecraftInstance* m_instance;
};
