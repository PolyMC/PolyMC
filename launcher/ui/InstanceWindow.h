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

#pragma once

#include <QMainWindow>
#include <QString>
#include <QStringList>
#include <QUrl>

#include "launch/LaunchTask.h"
#include "minecraft/MinecraftInstance.h"

#include "ui/pages/BasePageContainer.h"

#include "QObjectPtr.h"

class QDragEnterEvent;
class QDragMoveEvent;
class QDropEvent;
class QMimeData;
class QPushButton;
class PageContainer;
class InstanceWindow : public QMainWindow, public BasePageContainer
{
    Q_OBJECT

public:
    explicit InstanceWindow(InstancePtr proc, QWidget* parent = nullptr);
    virtual ~InstanceWindow();

    bool selectPage(QString page) override;
    void refreshContainer() override;

    QString instanceId() const;

    // save all settings and changes (prepare for launch)
    bool saveAll();

    // request closing the window (from a page)
    bool requestClose() override;

Q_SIGNALS:
    void isClosing();

private Q_SLOTS:
    void on_closeButton_clicked();
    void on_btnKillMinecraft_clicked();
    void on_btnPauseMinecraft_clicked();
    void on_btnLaunchMinecraftOffline_clicked();
    void on_btnLaunchMinecraftDemo_clicked();

    void runningStateChanged(bool running);
    void on_instanceStatusChanged(MinecraftInstance::Status,
                                  MinecraftInstance::Status status);
    void onIconUpdated(QString key);
    void onInstancePropertiesChanged(MinecraftInstance* instance);
    void updateLocalAccent();
    void processPendingDrops();

protected:
    void closeEvent(QCloseEvent*) override;
    void dragEnterEvent(QDragEnterEvent* event) override;
    void dragMoveEvent(QDragMoveEvent* event) override;
    void dragLeaveEvent(QDragLeaveEvent* event) override;
    void dropEvent(QDropEvent* event) override;
    bool eventFilter(QObject* object, QEvent* event) override;

private:
    void updateLaunchButtons();
    [[nodiscard]] bool isInternalDrag(const QDropEvent* event) const;
    [[nodiscard]] bool canAcceptDropMime(const QMimeData* mime) const;
    void enqueueDroppedUrls(const QList<QUrl>& urls);

private:
    InstancePtr m_instance;
    bool m_doNotSave = false;
    bool m_handling_external_drop = false;
    PageContainer* m_container = nullptr;
    QPushButton* m_closeButton = nullptr;
    QPushButton* m_killButton = nullptr;
    QPushButton* m_pauseButton = nullptr;
    QPushButton* m_launchOfflineButton = nullptr;
    QPushButton* m_launchDemoButton = nullptr;
    QStringList m_pending_drop_paths;
};
