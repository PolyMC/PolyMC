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

#pragma once

#include <memory>
#include <QMainWindow>
#include <QString>
#include <QTimer>
#include <QPersistentModelIndex>
#include <QIcon>
#include <QPoint>

#include "minecraft/MinecraftInstance.h"
#include "ui/pages/BasePage.h"

namespace Ui
{
class ServersPage;
}

struct Server;
class IconLabel;
class QEvent;
class ServersModel;
class MinecraftInstance;

class ServersPage : public QMainWindow, public BasePage
{
    Q_OBJECT

public:
    explicit ServersPage(InstancePtr instance, QWidget* parent = nullptr);
    virtual ~ServersPage();

    void openedImpl() override;
    void closedImpl() override;
    bool apply() override;

    QWidget* asWidget() override
    {
        return this;
    }
    virtual QString displayName() const override
    {
        return tr("Servers");
    }
    virtual QIcon icon() const override;
    virtual QString id() const override
    {
        return QStringLiteral("servers");
    }
    virtual QString helpPage() const override
    {
        return QStringLiteral("Servers-management");
    }
    void retranslate() override;

protected:
    QMenu* createPopupMenu() override;
    void changeEvent(QEvent* event) override;

private:
    int currentServerRow() const;
    void onPingDebounceTimeout();

private Q_SLOTS:
    void updateState();
    void currentChanged(const QModelIndex& current,
                        const QModelIndex& previous);

    void onActionAddTriggered();
    void onActionRemoveTriggered();
    void onActionMoveUpTriggered();
    void onActionMoveDownTriggered();
    void onActionJoinTriggered();
    void onActionRefreshTriggered();

    void onReloadClicked();
    void onBackupResetClicked();
    void onRetrySaveClicked();

    void runningStateChanged(bool running);

    void nameEdited(const QString& name);
    void addressEdited(const QString& address);
    void resourceIndexChanged(int index);

    void ShowContextMenu(const QPoint& pos);

private:  // data
    bool m_locked = true;
    QTimer m_pingDebounce;
    QPersistentModelIndex m_pingDebounceTarget;
    std::unique_ptr<Ui::ServersPage> ui;
    IconLabel* m_errorIcon = nullptr;
    ServersModel* m_model = nullptr;
    InstancePtr m_inst = nullptr;
};
