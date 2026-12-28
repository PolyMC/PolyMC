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
class MinecraftLauncher;
class InstanceView;
class KonamiCode;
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

    void checkInstancePathForProblems();

    void updatesAllowedChanged(bool allowed);

    void droppedURLs(QList<QUrl> urls);
Q_SIGNALS:
    void isClosing();

protected:
    QMenu* createPopupMenu() override;

private Q_SLOTS:
    void onCatToggled(bool state);

    void keepInstanceToolbarVertical();

    void on_actionAbout_triggered();

    void on_actionAddInstance_triggered();

    void on_actionREDDIT_triggered();

    void on_actionDISCORD_triggered();

    void on_actionCopyInstance_triggered();

    void on_actionChangeInstGroup_triggered();

    void on_actionChangeInstIcon_triggered();

    void on_actionCreateShortcut_triggered();

    void on_changeIconButton_clicked(bool)
    {
        on_actionChangeInstIcon_triggered();
    }

    void on_actionViewInstanceFolder_triggered();

    void on_actionMods_Folder_triggered();

    void on_actionConfig_Folder_triggered();

    void on_actionViewSelectedInstFolder_triggered();

    void on_actionViewSelectedMCFolder_triggered();

    void refreshInstances();

    void on_actionViewCentralModsFolder_triggered();

    void checkForUpdates();

    void on_actionSettings_triggered();

    void on_actionManageAccounts_triggered();

    void on_actionReportBug_triggered();

    void on_actionOpenWiki_triggered();

    void on_actionMoreNews_triggered();

    void newsButtonClicked();

    void on_actionLaunchInstance_triggered();

    void on_actionLaunchInstanceOffline_triggered();

    void on_actionLaunchInstanceDemo_triggered();

    void on_actionKillInstance_triggered();

    void on_actionPauseInstance_triggered();

    void on_actionResumeInstance_triggered();

    void on_actionDeleteInstance_triggered();
    void onTrashInstanceFailed(QString id, QString name);
    void onDeleteInstanceFailed(QString id, QString name);

    void deleteGroup();
    void undoTrashInstance();

    void on_actionExportInstance_triggered();

    void on_actionUpdateModpack_triggered();

    void on_actionUpdateInstanceFromFile_triggered();

    void on_actionRenameInstance_triggered();
    void on_renameButton_clicked(bool)
    {
        on_actionRenameInstance_triggered();
    }

    void on_actionEditInstance_triggered();

    void on_actionEditInstNotes_triggered();

    void on_actionMods_triggered();

    void on_actionWorlds_triggered();

    void on_actionScreenshots_triggered();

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

    void instanceDataChanged(const QModelIndex& first,
                             const QModelIndex& last);

    void selectionBad();

    void defaultAccountChanged();

    void changeActiveAccount();

    void repopulateAccountsMenu();

    void updateNewsLabel();

    void updateCat();
    void onThemeOrAccentChanged();

    void konamiTriggered();

    void globalSettingsClosed();

#ifndef Q_OS_MACOS
    void keyReleaseEvent(QKeyEvent* event) override;
#endif

    void refreshCurrentInstance(bool running);

private:
    void retranslateUi();

    void addInstance(const QString& url = QString());
    void activateInstance(InstancePtr instance);
    void setCatBackground(bool enabled);
    void updateInstanceToolIcon(const QString& key);
    void setSelectedInstanceById(const QString& id);
    void updateStatusCenter();

    void selectFirstInstance();
    void focusInstanceSearch();
    void clearInstanceSearch();
    void launchSelectedInstance();
    void launchSelectedInstanceOffline();
    void launchSelectedInstanceDemo();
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
    KonamiCode* secretEventFilter = nullptr;

    unique_qobject_ptr<NewsChecker> m_newsChecker;

    InstancePtr m_selectedInstance;
    QString m_currentInstIcon;
};
