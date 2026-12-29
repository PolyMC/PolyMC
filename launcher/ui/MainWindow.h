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
 *      Authors: Andrew Okin
 *               Peterix
 *               Orochimarufan <orochimarufan.x3@gmail.com>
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
#include <QList>
#include <QUrl>
#include <QString>
#include <QPoint>
#include <QModelIndex>

#include "minecraft/MinecraftInstance.h"
#include "QObjectPtr.h"
#include "tasks/Task.h"

class LaunchController;
class NewsChecker;
class QToolButton;
class InstanceProxyModel;
class LabeledToolButton;
class QLabel;
class InstanceView;
class InstanceTask;

class MainWindow : public QMainWindow
{
    Q_OBJECT

    class Ui;

public:
    explicit MainWindow(QWidget* parent = nullptr);
    ~MainWindow();

    bool eventFilter(QObject* obj, QEvent* ev) override;
    void closeEvent(QCloseEvent* event) override;
    void changeEvent(QEvent* event) override;
    void paintEvent(QPaintEvent* event) override;

    void checkInstancePathForProblems();
    void checkAccountLoadProblems();

    void updatesAllowedChanged(bool allowed);

    void droppedURLs(QList<QUrl> urls);
Q_SIGNALS:
    void firstPaintDone();

protected:
    QMenu* createPopupMenu() override;

private Q_SLOTS:
    void onCatToggled(bool state);
    void keepInstanceToolbarVertical();

    void onActionAboutTriggered();
    void onActionAddInstanceTriggered();
    void onActionCopyInstanceTriggered();
    void onActionChangeInstGroupTriggered();
    void onActionChangeInstIconTriggered();
    void onActionCreateShortcutTriggered();

    void onActionViewInstanceFolderTriggered();
    void onActionModsFolderTriggered();
    void onActionConfigFolderTriggered();
    void onActionViewSelectedInstFolderTriggered();
    void onActionViewSelectedMCFolderTriggered();
    void onActionViewCentralModsFolderTriggered();

    void refreshInstances();
    void checkForUpdates();

    void onActionSettingsTriggered();
    void onActionManageAccountsTriggered();
    void onActionMoreNewsTriggered();
    void newsButtonClicked();

    void onActionLaunchInstanceTriggered();
    void onActionLaunchInstanceOfflineTriggered();
    void onActionLaunchInstanceDemoTriggered();
    void onActionKillInstanceTriggered();
    void onActionPauseInstanceTriggered();
    void onActionResumeInstanceTriggered();

    void onActionDeleteInstanceTriggered();
    void onTrashInstanceFailed(QString id, QString name);
    void onDeleteInstanceFailed(QString id, QString name);

    void deleteGroup();
    void undoTrashInstance();

    void onActionExportInstanceTriggered();
    void onActionUpdateModpackTriggered();
    void onActionUpdateInstanceFromFileTriggered();
    void onActionRenameInstanceTriggered();

    void openActionUrl();
    void openInstancePage();

    /**
     * called when an icon is changed in the icon model.
     */
    void iconUpdated(QString icon);

    void showInstanceContextMenu(const QPoint& pos);
    void updateMainToolBar();
    void updateToolsMenu();
    void instanceActivated(QModelIndex index);
    void instanceChanged(const QModelIndex& current,
                         const QModelIndex& previous);
    void instanceSelectRequest(QString id);
    void instanceDataChanged(const QModelIndex& first, const QModelIndex& last);
    void selectionBad();
    void defaultAccountChanged();
    void changeActiveAccount();
    void repopulateAccountsMenu();
    void updateNewsLabel();
    void updateCat();
    void onThemeOrAccentChanged();
    void globalSettingsClosed();

#ifndef Q_OS_MACOS
    void keyReleaseEvent(QKeyEvent* event) override;
#endif

    void refreshCurrentInstance(bool running);

private:
    void retranslateUi();

    void addInstance(const QString& url = QString());
    void setCatBackground(bool enabled);
    void updateInstanceToolIcon(const QString& key);
    void setSelectedInstanceById(const QString& id);
    void updateStatusCenter();

    void selectFirstInstance();
    void focusInstanceSearch();
    void clearInstanceSearch();
    void launchSelectedInstanceWithProfiler();
    void launchSelectedInstanceWithProfilerOffline();
    void launchSelectedInstanceWithProfilerAction(bool online);
    void onSuspendStatusChanged();

    void runModalTask(Task* task);
    void instanceFromInstanceTask(InstanceTask* task);

private:
    std::unique_ptr<Ui> ui;

    // these are managed by Qt's memory management model!
    InstanceView* view = nullptr;
    InstanceProxyModel* proxymodel = nullptr;
    QToolButton* newsLabel = nullptr;
    QLabel* m_statusLeft = nullptr;
    QLabel* m_statusCenter = nullptr;
    QMenu* accountMenu = nullptr;
    QToolButton* accountMenuButton = nullptr;

    NewsChecker* m_newsChecker = nullptr;

    InstancePtr m_selectedInstance;
    QString m_currentInstIcon;
    bool m_first_paint_done = false;
    bool m_warned_account_load_error = false;
};
