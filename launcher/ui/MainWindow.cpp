// SPDX-License-Identifier: GPL-3.0-only
/*
 *  PolyMC - Minecraft Launcher
 *  Copyright (C) 2022 Sefa Eyeoglu <contact@scrumplex.net>
 *  Copyright (C) 2022 Lenny McLennington <lenny@sneed.church>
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

#include "Application.h"
#include "Logging.h"
#include "BuildConfig.h"

#include "MainWindow.h"

#include <QVariant>
#include <QUrl>
#include <QDir>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QTextStream>
#include <QStandardPaths>
#include <QDateTime>
#include <QItemSelectionModel>
#include <QStringList>
#include <QList>
#include <QDebug>

#include <QKeyEvent>
#include <QAction>
#include <QKeySequence>
#include <QIcon>
#include <QPixmapCache>
#include <QSize>

#include <QApplication>
#include <QMainWindow>
#include <QStatusBar>
#include <QToolBar>
#include <QWidget>
#include <QSizePolicy>
#include <QMenu>
#include <QMenuBar>
#include <QMessageBox>
#include <QInputDialog>
#include <QLabel>
#include <QLineEdit>
#include <QToolButton>
#include <QVBoxLayout>
#include <QWidgetAction>
#include <QShortcut>

#include <InstanceList.h>
#include <InstanceImportTask.h>
#include <FileSystem.h>
#include <icons/IconList.h>
#include <launch/LaunchTask.h>
#include <minecraft/MinecraftInstance.h>
#include <minecraft/auth/AccountList.h>
#include <minecraft/auth/MinecraftAccount.h>
#include <net/Mode.h>
#include <news/NewsChecker.h>
#include <news/NewsEntry.h>
#include <settings/SettingsObject.h>
#include <tools/BaseProfiler.h>
#include <updater/ExternalUpdater.h>
#include <DesktopServices.h>

#include "ui/instanceview/InstanceProxyModel.h"
#include "ui/instanceview/InstanceView.h"
#include "ui/instanceview/InstanceDelegate.h"
#include "ui/widgets/LabeledToolButton.h"
#include "ui/dialogs/NewInstanceDialog.h"
#include "ui/dialogs/NewsDialog.h"
#include "ui/dialogs/ProgressDialog.h"
#include "ui/dialogs/AboutDialog.h"
#include "ui/dialogs/CustomMessageBox.h"
#include "ui/dialogs/IconPickerDialog.h"
#include "ui/dialogs/CopyInstanceDialog.h"
#include "ui/dialogs/ExportInstanceDialog.h"
#include "ui/dialogs/UpdateModpackDialog.h"

#include "KonamiCode.h"

#include "InstanceCopyTask.h"

#include "MMCTime.h"

#include <utility>

using namespace Qt::StringLiterals;

#if defined(WIN32) || defined(_WIN32) || defined(__WIN32__) || defined(__NT__)
// For .lnk creation
#include <windows.h>
#include <shobjidl.h>

// https://stackoverflow.com/a/63443879
HRESULT createLink(const LPCWSTR& target, const LPCWSTR& shortcut,
                   const LPCWSTR& description, const LPCWSTR& arguments)
{
    IShellLinkW* shell_link = nullptr;
    HRESULT result = CoCreateInstance(CLSID_ShellLink, NULL,
                                      CLSCTX_INPROC_SERVER, IID_IShellLinkW,
                                      IID_PPV_ARGS_Helper(&shell_link));
    if (SUCCEEDED(result))
    {
        IPersistFile* persist_file = nullptr;
        shell_link->SetPath(target);
        shell_link->SetArguments(arguments);
        shell_link->SetDescription(description);

        result = shell_link->QueryInterface(
            IID_IPersistFile, IID_PPV_ARGS_Helper(&persist_file));
        if (SUCCEEDED(result))
        {
            result = persist_file->Save(shortcut, TRUE);
            persist_file->Release();
        }
        shell_link->Release();
    }
    return result;
}

#endif

namespace
{
bool isGroupCollapsed(const QString& group)
{
    return APPLICATION->instances()->isGroupCollapsed(group);
}

QString profileInUseFilter(const QString& profile, bool used)
{
    if (used)
    {
        return QObject::tr("%1 (in use)").arg(profile);
    }
    else
    {
        return profile;
    }
}

void configureToolBarButtons(QToolBar* toolbar)
{
    if (!toolbar)
    {
        return;
    }
    const auto actions = toolbar->actions();
    for (QAction* action : actions)
    {
        if (!action || action->isSeparator())
        {
            continue;
        }
        QWidget* widget = toolbar->widgetForAction(action);
        if (!widget)
        {
            continue;
        }
        if (widget->objectName().isEmpty() && !action->objectName().isEmpty())
        {
            widget->setObjectName(action->objectName());
        }
        if (auto* button = qobject_cast<QAbstractButton*>(widget))
        {
            button->setFocusPolicy(Qt::TabFocus);
        }
    }
}
#if !defined(WIN32) && !defined(_WIN32) && !defined(__WIN32__) && \
    !defined(__NT__)
QString quoteDesktopExecArg(QString arg)
{
    arg.replace(u'\r', u' ');
    arg.replace(u'\n', u' ');
    arg.replace(u'\\', u"\\\\\\\\"_s);
    arg.replace(u'"', u"\\\\\""_s);
    arg.replace(u'`', u"\\\\`"_s);
    arg.replace(u'$', u"\\\\$"_s);
    arg.replace(u'%', u"%%"_s);
    return u"\""_s + arg + u"\""_s;
}
#endif
}  // namespace

// WHY: to hold the pre-translation strings together with the T pointer, so it
// can be retranslated without a lot of ugly code
template <typename T>
class Translated
{
public:
    Translated()
    {
    }
    Translated(QWidget* parent)
    {
        m_contained = new T(parent);
    }
    void setTooltipId(const char* tooltip)
    {
        m_tooltip = tooltip;
    }
    void setTextId(const char* text)
    {
        m_text = text;
    }
    operator T*()
    {
        return m_contained;
    }
    T* operator->()
    {
        return m_contained;
    }
    void retranslate()
    {
        if (m_text)
        {
            QString result = QApplication::translate("MainWindow", m_text);
            if (result.contains("%1"_L1))
            {
                result = result.arg(BuildConfig.LAUNCHER_NAME);
            }
            m_contained->setText(result);
        }
        if (m_tooltip)
        {
            QString result = QApplication::translate("MainWindow", m_tooltip);
            if (result.contains("%1"_L1))
            {
                result = result.arg(BuildConfig.LAUNCHER_NAME);
            }
            m_contained->setToolTip(result);
        }
    }

private:
    T* m_contained = nullptr;
    const char* m_text = nullptr;
    const char* m_tooltip = nullptr;
};
using TranslatedAction = Translated<QAction>;
using TranslatedToolButton = Translated<QToolButton>;

class TranslatedToolbar
{
public:
    TranslatedToolbar()
    {
    }
    TranslatedToolbar(QWidget* parent)
    {
        m_contained = new QToolBar(parent);
    }
    void setWindowTitleId(const char* title)
    {
        m_title = title;
    }
    operator QToolBar*()
    {
        return m_contained;
    }
    QToolBar* operator->()
    {
        return m_contained;
    }
    void retranslate()
    {
        if (m_title)
        {
            const QString translated =
                QApplication::translate("MainWindow", m_title);
            m_contained->setWindowTitle(translated);
#ifndef QT_NO_ACCESSIBILITY
            m_contained->setAccessibleName(translated);
#endif
        }
    }

private:
    QToolBar* m_contained = nullptr;
    const char* m_title = nullptr;
};

class MainWindow::Ui
{
public:
    TranslatedAction actionAddInstance;
    // TranslatedAction actionRefresh;
    TranslatedAction actionCheckUpdate;
    TranslatedAction actionSettings;
    TranslatedAction actionMoreNews;
    TranslatedAction actionManageAccounts;
    TranslatedAction actionLaunchInstance;
    TranslatedAction actionKillInstance;
    TranslatedAction actionPauseInstance;
    TranslatedAction actionResumeInstance;
    TranslatedAction actionRenameInstance;
    TranslatedAction actionChangeInstGroup;
    TranslatedAction actionChangeInstIcon;
    TranslatedAction actionCreateShortcut;
    TranslatedAction actionEditInstNotes;
    TranslatedAction actionEditInstance;
    TranslatedAction actionWorlds;
    TranslatedAction actionMods;
    TranslatedAction actionViewSelectedInstFolder;
    TranslatedAction actionViewSelectedMCFolder;
    TranslatedAction actionDeleteInstance;
    TranslatedAction actionMods_Folder;
    TranslatedAction actionConfig_Folder;
    TranslatedAction actionCAT;
    TranslatedAction actionCopyInstance;
    TranslatedAction actionLaunchInstanceOffline;
    TranslatedAction actionLaunchInstanceDemo;
    TranslatedAction actionScreenshots;
    TranslatedAction actionExportInstance;
    TranslatedAction actionUpdateModpack;
    TranslatedAction actionUpdateInstanceFromFile;
    QVector<TranslatedAction*> all_actions;

    LabeledToolButton* renameButton = nullptr;
    LabeledToolButton* changeIconButton = nullptr;

    QMenu* foldersMenu = nullptr;
    TranslatedToolButton foldersMenuButton;
    TranslatedAction actionViewInstanceFolder;
    TranslatedAction actionViewCentralModsFolder;

    QMenu* editMenu = nullptr;
    TranslatedAction actionUndoTrashInstance;

    QMenu* helpMenu = nullptr;
    TranslatedToolButton helpMenuButton;
    TranslatedAction actionReportBug;
    TranslatedAction actionDISCORD;
    TranslatedAction actionREDDIT;
    TranslatedAction actionAbout;

    TranslatedAction actionNoAccountsAdded;
    TranslatedAction actionNoDefaultAccount;

    QVector<TranslatedToolButton*> all_toolbuttons;

    QWidget* centralWidget = nullptr;
    QVBoxLayout* centralLayout = nullptr;
    QLineEdit* instanceSearch = nullptr;
    QStatusBar* statusBar = nullptr;

    QMenuBar* menuBar = nullptr;
    QMenu* fileMenu;
    QMenu* viewMenu;
    QMenu* profileMenu;

    TranslatedAction actionCloseWindow;

    TranslatedAction actionOpenWiki;
    TranslatedAction actionNewsMenuBar;

    TranslatedToolbar mainToolBar;
    TranslatedToolbar instanceToolBar;
    TranslatedToolbar newsToolBar;
    QVector<TranslatedToolbar*> all_toolbars;

    void createMainToolbarActions(MainWindow* window)
    {
        actionAddInstance = TranslatedAction(window);
        actionAddInstance->setObjectName(QStringLiteral("actionAddInstance"));
        actionAddInstance->setIcon(APPLICATION->getThemedIcon(u"new"_s));
        actionAddInstance->setIconVisibleInMenu(false);
        actionAddInstance.setTextId(
            QT_TRANSLATE_NOOP("MainWindow", "Add Instanc&e..."));
        actionAddInstance.setTooltipId(
            QT_TRANSLATE_NOOP("MainWindow", "Add a new instance."));
        actionAddInstance->setShortcut(QKeySequence::New);
        all_actions.append(&actionAddInstance);

        actionViewInstanceFolder = TranslatedAction(window);
        actionViewInstanceFolder->setObjectName(
            QStringLiteral("actionViewInstanceFolder"));
        actionViewInstanceFolder->setIcon(
            APPLICATION->getThemedIcon(u"viewfolder"_s));
        actionViewInstanceFolder.setTextId(
            QT_TRANSLATE_NOOP("MainWindow", "&View Instance Folder"));
        actionViewInstanceFolder.setTooltipId(QT_TRANSLATE_NOOP(
            "MainWindow", "Open the instance folder in a file browser."));
        all_actions.append(&actionViewInstanceFolder);

        actionViewCentralModsFolder = TranslatedAction(window);
        actionViewCentralModsFolder->setObjectName(
            QStringLiteral("actionViewCentralModsFolder"));
        actionViewCentralModsFolder->setIcon(
            APPLICATION->getThemedIcon(u"centralmods"_s));
        actionViewCentralModsFolder.setTextId(
            QT_TRANSLATE_NOOP("MainWindow", "View &Central Mods Folder"));
        actionViewCentralModsFolder.setTooltipId(QT_TRANSLATE_NOOP(
            "MainWindow", "Open the central mods folder in a file browser."));
        all_actions.append(&actionViewCentralModsFolder);

        foldersMenu = new QMenu(window);
        foldersMenu->setObjectName(QStringLiteral("foldersMenu"));
        foldersMenu->setTitle(tr("F&olders"));
        foldersMenu->setToolTipsVisible(true);

        foldersMenu->addAction(actionViewInstanceFolder);
        foldersMenu->addAction(actionViewCentralModsFolder);

        foldersMenuButton = TranslatedToolButton(window);
        foldersMenuButton->setObjectName(QStringLiteral("foldersMenuButton"));
        foldersMenuButton.setTextId(
            QT_TRANSLATE_NOOP("MainWindow", "F&olders"));
        foldersMenuButton.setTooltipId(QT_TRANSLATE_NOOP(
            "MainWindow", "Open one of the folders shared between instances."));
        foldersMenuButton->setMenu(foldersMenu);
        foldersMenuButton->setPopupMode(QToolButton::InstantPopup);
        foldersMenuButton->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
        foldersMenuButton->setIcon(APPLICATION->getThemedIcon(u"viewfolder"_s));
        foldersMenuButton->setFocusPolicy(Qt::TabFocus);
        all_toolbuttons.append(&foldersMenuButton);

        actionSettings = TranslatedAction(window);
        actionSettings->setObjectName(QStringLiteral("actionSettings"));
        actionSettings->setIcon(APPLICATION->getThemedIcon(u"settings"_s));
        actionSettings->setMenuRole(QAction::PreferencesRole);
        actionSettings.setTextId(
            QT_TRANSLATE_NOOP("MainWindow", "Setti&ngs..."));
        actionSettings.setTooltipId(
            QT_TRANSLATE_NOOP("MainWindow", "Change settings."));
        actionSettings->setShortcut(QKeySequence::Preferences);
        all_actions.append(&actionSettings);

        actionUndoTrashInstance = TranslatedAction(window);
        connect(actionUndoTrashInstance, &QAction::triggered, window,
                &MainWindow::undoTrashInstance);
        actionUndoTrashInstance->setObjectName(
            QStringLiteral("actionUndoTrashInstance"));
        actionUndoTrashInstance.setTextId(
            QT_TRANSLATE_NOOP("MainWindow", "&Undo Last Instance Deletion"));
        actionUndoTrashInstance->setEnabled(
            APPLICATION->instances()->trashedSomething());
        actionUndoTrashInstance->setShortcut(QKeySequence(u"Ctrl+Z"_s));
        all_actions.append(&actionUndoTrashInstance);

        if (!BuildConfig.BUG_TRACKER_URL.isEmpty())
        {
            actionReportBug = TranslatedAction(window);
            actionReportBug->setObjectName(QStringLiteral("actionReportBug"));
            actionReportBug->setIcon(APPLICATION->getThemedIcon(u"bug"_s));
            actionReportBug.setTextId(
                QT_TRANSLATE_NOOP("MainWindow", "Report a &Bug..."));
            actionReportBug.setTooltipId(QT_TRANSLATE_NOOP(
                "MainWindow", "Open the bug tracker to report a bug with %1."));
            all_actions.append(&actionReportBug);
        }

        if (!BuildConfig.DISCORD_URL.isEmpty())
        {
            actionDISCORD = TranslatedAction(window);
            actionDISCORD->setObjectName(QStringLiteral("actionDISCORD"));
            actionDISCORD->setIcon(APPLICATION->getThemedIcon(u"discord"_s));
            actionDISCORD.setTextId(
                QT_TRANSLATE_NOOP("MainWindow", "&Discord Guild"));
            actionDISCORD.setTooltipId(
                QT_TRANSLATE_NOOP("MainWindow", "Open %1 Discord guild."));
            all_actions.append(&actionDISCORD);
        }

        if (!BuildConfig.SUBREDDIT_URL.isEmpty())
        {
            actionREDDIT = TranslatedAction(window);
            actionREDDIT->setObjectName(QStringLiteral("actionREDDIT"));
            actionREDDIT->setIcon(APPLICATION->getThemedIcon(u"reddit-alien"_s));
            actionREDDIT.setTextId(
                QT_TRANSLATE_NOOP("MainWindow", "Sub&reddit"));
            actionREDDIT.setTooltipId(
                QT_TRANSLATE_NOOP("MainWindow", "Open %1 subreddit."));
            all_actions.append(&actionREDDIT);
        }

        actionAbout = TranslatedAction(window);
        actionAbout->setObjectName(QStringLiteral("actionAbout"));
        actionAbout->setIcon(APPLICATION->getThemedIcon(u"about"_s));
        actionAbout->setMenuRole(QAction::AboutRole);
        actionAbout.setTextId(QT_TRANSLATE_NOOP("MainWindow", "&About %1"));
        actionAbout.setTooltipId(
            QT_TRANSLATE_NOOP("MainWindow", "View information about %1."));
        all_actions.append(&actionAbout);

        if (BuildConfig.UPDATER_ENABLED)
        {
            actionCheckUpdate = TranslatedAction(window);
            actionCheckUpdate->setObjectName(
                QStringLiteral("actionCheckUpdate"));
            actionCheckUpdate->setIcon(
                APPLICATION->getThemedIcon(u"checkupdate"_s));
            actionCheckUpdate.setTextId(
                QT_TRANSLATE_NOOP("MainWindow", "&Update..."));
            actionCheckUpdate.setTooltipId(QT_TRANSLATE_NOOP(
                "MainWindow", "Check for new updates for %1."));
            actionCheckUpdate->setMenuRole(QAction::ApplicationSpecificRole);
            all_actions.append(&actionCheckUpdate);
        }

        actionCAT = TranslatedAction(window);
        actionCAT->setObjectName(QStringLiteral("actionCAT"));
        actionCAT->setCheckable(true);
        actionCAT->setIcon(APPLICATION->getThemedIcon(u"cat"_s));
        actionCAT.setTextId(QT_TRANSLATE_NOOP("MainWindow", "&Meow"));
        actionCAT.setTooltipId(
            QT_TRANSLATE_NOOP("MainWindow", "It's a fluffy kitty :3"));
        actionCAT->setPriority(QAction::LowPriority);
        actionCAT->setVisible(
            APPLICATION->settings()->get(u"ShowCatButton"_s).toBool());
        all_actions.append(&actionCAT);

        // profile menu and its actions
        actionManageAccounts = TranslatedAction(window);
        actionManageAccounts->setObjectName(
            QStringLiteral("actionManageAccounts"));
        actionManageAccounts.setTextId(
            QT_TRANSLATE_NOOP("MainWindow", "&Manage Accounts..."));
        // FIXME: no tooltip!
        actionManageAccounts->setCheckable(false);
        actionManageAccounts->setIcon(APPLICATION->getThemedIcon(u"accounts"_s));
        all_actions.append(&actionManageAccounts);
    }

    void createMainToolbar(QMainWindow* window)
    {
        mainToolBar = TranslatedToolbar(window);
        mainToolBar->setVisible(
            menuBar->isNativeMenuBar() ||
            !APPLICATION->settings()->get(u"MenuBarInsteadOfToolBar"_s).toBool());
        mainToolBar->setObjectName(QStringLiteral("mainToolBar"));
        mainToolBar->setMovable(true);
        mainToolBar->setAllowedAreas(Qt::TopToolBarArea |
                                     Qt::BottomToolBarArea);
        mainToolBar->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
        mainToolBar->setFloatable(false);
        mainToolBar.setWindowTitleId(
            QT_TRANSLATE_NOOP("MainWindow", "Main Toolbar"));

        mainToolBar->addAction(actionAddInstance);

        mainToolBar->addSeparator();

        QWidgetAction* folders_button_action = new QWidgetAction(window);
        folders_button_action->setDefaultWidget(foldersMenuButton);
        mainToolBar->addAction(folders_button_action);

        mainToolBar->addAction(actionSettings);

        QMenu* toolbar_help_menu = new QMenu(window);
        toolbar_help_menu->setToolTipsVisible(true);

        if (!BuildConfig.BUG_TRACKER_URL.isEmpty())
        {
            toolbar_help_menu->addAction(actionReportBug);
        }

        if (!BuildConfig.DISCORD_URL.isEmpty())
        {
            toolbar_help_menu->addAction(actionDISCORD);
        }

        if (!BuildConfig.SUBREDDIT_URL.isEmpty())
        {
            toolbar_help_menu->addAction(actionREDDIT);
        }

        toolbar_help_menu->addAction(actionAbout);

        helpMenuButton = TranslatedToolButton(window);
        helpMenuButton->setObjectName(QStringLiteral("helpMenuButton"));
        helpMenuButton.setTextId(QT_TRANSLATE_NOOP("MainWindow", "Help"));
        helpMenuButton.setTooltipId(
            QT_TRANSLATE_NOOP("MainWindow", "Get help with %1 or Minecraft."));
        helpMenuButton->setMenu(toolbar_help_menu);
        helpMenuButton->setPopupMode(QToolButton::InstantPopup);
        helpMenuButton->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
        helpMenuButton->setIcon(APPLICATION->getThemedIcon(u"help"_s));
        helpMenuButton->setFocusPolicy(Qt::TabFocus);
        all_toolbuttons.append(&helpMenuButton);
        QWidgetAction* help_button_action = new QWidgetAction(window);
        help_button_action->setDefaultWidget(helpMenuButton);
        mainToolBar->addAction(help_button_action);

        if (BuildConfig.UPDATER_ENABLED)
        {
            mainToolBar->addAction(actionCheckUpdate);
        }

        mainToolBar->addSeparator();

        mainToolBar->addAction(actionCAT);

        configureToolBarButtons(mainToolBar);

        all_toolbars.append(&mainToolBar);
        window->addToolBar(Qt::TopToolBarArea, mainToolBar);
    }

    void createMenuBar(QMainWindow* window)
    {
        menuBar = new QMenuBar(window);
        menuBar->setObjectName(QStringLiteral("menuBar"));
        menuBar->setVisible(
            APPLICATION->settings()->get(u"MenuBarInsteadOfToolBar"_s).toBool());

        fileMenu = menuBar->addMenu(tr("&File"));
        fileMenu->addAction(actionAddInstance);
        fileMenu->addAction(actionLaunchInstance);
        fileMenu->addAction(actionLaunchInstanceOffline);
        fileMenu->addAction(actionLaunchInstanceDemo);
        fileMenu->addAction(actionKillInstance);
        fileMenu->addAction(actionPauseInstance);
        fileMenu->addAction(actionResumeInstance);
        fileMenu->addAction(actionCloseWindow);
        fileMenu->addSeparator();
        fileMenu->addAction(actionEditInstance);
        fileMenu->addAction(actionEditInstNotes);
        fileMenu->addAction(actionMods);
        fileMenu->addAction(actionWorlds);
        fileMenu->addAction(actionScreenshots);
        fileMenu->addAction(actionChangeInstGroup);
        fileMenu->addSeparator();
        fileMenu->addAction(actionViewSelectedMCFolder);
        fileMenu->addAction(actionMods_Folder);
        fileMenu->addAction(actionConfig_Folder);
        fileMenu->addAction(actionViewSelectedInstFolder);
        fileMenu->addSeparator();
        fileMenu->addAction(actionExportInstance);
        fileMenu->addAction(actionUpdateModpack);
        fileMenu->addAction(actionUpdateInstanceFromFile);
        fileMenu->addAction(actionDeleteInstance);
        fileMenu->addAction(actionCopyInstance);
        fileMenu->addSeparator();
        fileMenu->addAction(actionSettings);

        editMenu = menuBar->addMenu(tr("&Edit"));
        editMenu->addAction(actionUndoTrashInstance);

        viewMenu = menuBar->addMenu(tr("&View"));
        viewMenu->addAction(actionCAT);
        viewMenu->addSeparator();

        menuBar->addMenu(foldersMenu);

        profileMenu = menuBar->addMenu(tr("&Profiles"));
        profileMenu->addAction(actionManageAccounts);

        helpMenu = menuBar->addMenu(tr("&Help"));
        helpMenu->addAction(actionAbout);
        helpMenu->addAction(actionOpenWiki);
        helpMenu->addAction(actionNewsMenuBar);
        helpMenu->addSeparator();
        if (!BuildConfig.BUG_TRACKER_URL.isEmpty())
        {
            helpMenu->addAction(actionReportBug);
        }
        if (!BuildConfig.DISCORD_URL.isEmpty())
        {
            helpMenu->addAction(actionDISCORD);
        }
        if (!BuildConfig.SUBREDDIT_URL.isEmpty())
        {
            helpMenu->addAction(actionREDDIT);
        }
        helpMenu->addSeparator();
        if (BuildConfig.UPDATER_ENABLED)
        {
            helpMenu->addAction(actionCheckUpdate);
        }

        window->setMenuBar(menuBar);
    }

    void createMenuActions(MainWindow* window)
    {
        actionCloseWindow = TranslatedAction(window);
        actionCloseWindow->setObjectName(QStringLiteral("actionCloseWindow"));
        actionCloseWindow.setTextId(
            QT_TRANSLATE_NOOP("MainWindow", "Close &Window"));
        actionCloseWindow.setTooltipId(
            QT_TRANSLATE_NOOP("MainWindow", "Close the current window"));
        actionCloseWindow->setShortcut(QKeySequence::Close);
        connect(actionCloseWindow, &QAction::triggered, APPLICATION,
                &Application::closeCurrentWindow);
        all_actions.append(&actionCloseWindow);

        actionOpenWiki = TranslatedAction(window);
        actionOpenWiki->setObjectName(QStringLiteral("actionOpenWiki"));
        actionOpenWiki.setTextId(QT_TRANSLATE_NOOP("MainWindow", "%1 &Help"));
        actionOpenWiki.setTooltipId(
            QT_TRANSLATE_NOOP("MainWindow", "Open the %1 wiki"));
        connect(actionOpenWiki, &QAction::triggered, window,
                &MainWindow::on_actionOpenWiki_triggered);
        all_actions.append(&actionOpenWiki);

        actionNewsMenuBar = TranslatedAction(window);
        actionNewsMenuBar->setObjectName(QStringLiteral("actionNewsMenuBar"));
        actionNewsMenuBar.setTextId(
            QT_TRANSLATE_NOOP("MainWindow", "%1 &News"));
        actionNewsMenuBar.setTooltipId(QT_TRANSLATE_NOOP(
            "MainWindow",
            "Open the development blog to read more news about %1."));
        connect(actionNewsMenuBar, &QAction::triggered, window,
                &MainWindow::on_actionMoreNews_triggered);
        all_actions.append(&actionNewsMenuBar);
    }

    // "Instance actions" are actions that require an instance to be selected
    // (i.e. "new instance" is not here) Actions that also require other
    // conditions (e.g. a running instance) won't be changed.
    void setInstanceActionsEnabled(bool enabled)
    {
        actionEditInstance->setEnabled(enabled);
        actionEditInstNotes->setEnabled(enabled);
        actionMods->setEnabled(enabled);
        actionWorlds->setEnabled(enabled);
        actionScreenshots->setEnabled(enabled);
        actionChangeInstGroup->setEnabled(enabled);
        actionViewSelectedMCFolder->setEnabled(enabled);
        actionMods_Folder->setEnabled(enabled);
        actionConfig_Folder->setEnabled(enabled);
        actionViewSelectedInstFolder->setEnabled(enabled);
        actionExportInstance->setEnabled(enabled);
        actionUpdateModpack->setEnabled(enabled);
        actionUpdateInstanceFromFile->setEnabled(enabled);
        actionDeleteInstance->setEnabled(enabled);
        actionCopyInstance->setEnabled(enabled);
    }

    void createStatusBar(QMainWindow* window)
    {
        statusBar = new QStatusBar(window);
        statusBar->setObjectName(QStringLiteral("statusBar"));
        window->setStatusBar(statusBar);
    }

    void createNewsToolbar(QMainWindow* window)
    {
        newsToolBar = TranslatedToolbar(window);
        newsToolBar->setObjectName(QStringLiteral("newsToolBar"));
        newsToolBar->setMovable(true);
        newsToolBar->setAllowedAreas(Qt::TopToolBarArea |
                                     Qt::BottomToolBarArea);
        newsToolBar->setIconSize(QSize(16, 16));
        newsToolBar->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
        newsToolBar->setFloatable(false);
        newsToolBar.setWindowTitleId(
            QT_TRANSLATE_NOOP("MainWindow", "News Toolbar"));

        actionMoreNews = TranslatedAction(window);
        actionMoreNews->setObjectName(QStringLiteral("actionMoreNews"));
        actionMoreNews->setIcon(APPLICATION->getThemedIcon(u"news"_s));
        actionMoreNews.setTextId(
            QT_TRANSLATE_NOOP("MainWindow", "More news..."));
        actionMoreNews.setTooltipId(QT_TRANSLATE_NOOP(
            "MainWindow",
            "Open the development blog to read more news about %1."));
        all_actions.append(&actionMoreNews);
        newsToolBar->addAction(actionMoreNews);
        configureToolBarButtons(newsToolBar);

        all_toolbars.append(&newsToolBar);
        window->addToolBar(Qt::BottomToolBarArea, newsToolBar);
    }

    void createInstanceActions(QMainWindow* window)
    {
        // NOTE: not added to toolbar, but used for instance context menu (right
        // click)
        actionChangeInstIcon = TranslatedAction(window);
        actionChangeInstIcon->setObjectName(
            QStringLiteral("actionChangeInstIcon"));
        actionChangeInstIcon->setIconVisibleInMenu(true);
        actionChangeInstIcon.setTextId(
            QT_TRANSLATE_NOOP("MainWindow", "Change Icon"));
        actionChangeInstIcon.setTooltipId(QT_TRANSLATE_NOOP(
            "MainWindow", "Change the selected instance's icon."));
        all_actions.append(&actionChangeInstIcon);

        changeIconButton = new LabeledToolButton(window);
        changeIconButton->setObjectName(QStringLiteral("changeIconButton"));
        changeIconButton->setIcon(APPLICATION->getThemedIcon(u"news"_s));
        changeIconButton->setToolTip(actionChangeInstIcon->toolTip());
        changeIconButton->setSizePolicy(QSizePolicy::Expanding,
                                        QSizePolicy::Preferred);

        // NOTE: not added to toolbar, but used for instance context menu (right
        // click)
        actionRenameInstance = TranslatedAction(window);
        actionRenameInstance->setObjectName(
            QStringLiteral("actionRenameInstance"));
        actionRenameInstance.setTextId(
            QT_TRANSLATE_NOOP("MainWindow", "Rename"));
        actionRenameInstance.setTooltipId(
            QT_TRANSLATE_NOOP("MainWindow", "Rename the selected instance."));
        all_actions.append(&actionRenameInstance);

        // the rename label is inside the rename tool button
        renameButton = new LabeledToolButton(window);
        renameButton->setObjectName(QStringLiteral("renameButton"));
        renameButton->setToolTip(actionRenameInstance->toolTip());
        renameButton->setSizePolicy(QSizePolicy::Expanding,
                                    QSizePolicy::Preferred);

        actionLaunchInstance = TranslatedAction(window);
        actionLaunchInstance->setObjectName(
            QStringLiteral("actionLaunchInstance"));
        actionLaunchInstance.setTextId(
            QT_TRANSLATE_NOOP("MainWindow", "&Launch"));
        actionLaunchInstance.setTooltipId(
            QT_TRANSLATE_NOOP("MainWindow", "Launch the selected instance."));
        all_actions.append(&actionLaunchInstance);

        actionLaunchInstanceOffline = TranslatedAction(window);
        actionLaunchInstanceOffline->setObjectName(
            QStringLiteral("actionLaunchInstanceOffline"));
        actionLaunchInstanceOffline.setTextId(
            QT_TRANSLATE_NOOP("MainWindow", "Launch &Offline"));
        actionLaunchInstanceOffline.setTooltipId(QT_TRANSLATE_NOOP(
            "MainWindow", "Launch the selected instance in offline mode."));
        all_actions.append(&actionLaunchInstanceOffline);

        actionLaunchInstanceDemo = TranslatedAction(window);
        actionLaunchInstanceDemo->setObjectName(
            QStringLiteral("actionLaunchInstanceDemo"));
        actionLaunchInstanceDemo.setTextId(
            QT_TRANSLATE_NOOP("MainWindow", "Launch &Demo"));
        actionLaunchInstanceDemo.setTooltipId(QT_TRANSLATE_NOOP(
            "MainWindow", "Launch the selected instance in demo mode."));
        all_actions.append(&actionLaunchInstanceDemo);

        actionKillInstance = TranslatedAction(window);
        actionKillInstance->setObjectName(QStringLiteral("actionKillInstance"));
        actionKillInstance->setDisabled(true);
        actionKillInstance.setTextId(QT_TRANSLATE_NOOP("MainWindow", "&Kill"));
        actionKillInstance.setTooltipId(
            QT_TRANSLATE_NOOP("MainWindow", "Kill the running instance"));
        actionKillInstance->setShortcut(QKeySequence(tr("Ctrl+K")));
        all_actions.append(&actionKillInstance);

        actionPauseInstance = TranslatedAction(window);
        actionPauseInstance->setObjectName(
            QStringLiteral("actionPauseInstance"));
        actionPauseInstance->setDisabled(true);
        actionPauseInstance.setTextId(
            QT_TRANSLATE_NOOP("MainWindow", "&Pause"));
        actionPauseInstance.setTooltipId(
            QT_TRANSLATE_NOOP("MainWindow", "Pause the running instance"));
        all_actions.append(&actionPauseInstance);

        actionResumeInstance = TranslatedAction(window);
        actionResumeInstance->setObjectName(
            QStringLiteral("actionResumeInstance"));
        actionResumeInstance->setDisabled(true);
        actionResumeInstance->setVisible(false);
        actionResumeInstance.setTextId(
            QT_TRANSLATE_NOOP("MainWindow", "&Resume"));
        actionResumeInstance.setTooltipId(
            QT_TRANSLATE_NOOP("MainWindow", "Resume the paused instance"));
        all_actions.append(&actionResumeInstance);

        actionEditInstance = TranslatedAction(window);
        actionEditInstance->setObjectName(QStringLiteral("actionEditInstance"));
        actionEditInstance.setTextId(
            QT_TRANSLATE_NOOP("MainWindow", "Edit Inst&ance..."));
        actionEditInstance.setTooltipId(QT_TRANSLATE_NOOP(
            "MainWindow", "Change the instance settings, mods and versions."));
        actionEditInstance->setShortcut(QKeySequence(tr("Ctrl+I")));
        all_actions.append(&actionEditInstance);

        actionEditInstNotes = TranslatedAction(window);
        actionEditInstNotes->setObjectName(
            QStringLiteral("actionEditInstNotes"));
        actionEditInstNotes.setTextId(
            QT_TRANSLATE_NOOP("MainWindow", "E&dit Notes..."));
        actionEditInstNotes.setTooltipId(QT_TRANSLATE_NOOP(
            "MainWindow", "Edit the notes for the selected instance."));
        all_actions.append(&actionEditInstNotes);

        actionMods = TranslatedAction(window);
        actionMods->setObjectName(QStringLiteral("actionMods"));
        actionMods.setTextId(QT_TRANSLATE_NOOP("MainWindow", "View &Mods"));
        actionMods.setTooltipId(
            QT_TRANSLATE_NOOP("MainWindow", "View the mods of this instance."));
        all_actions.append(&actionMods);

        actionWorlds = TranslatedAction(window);
        actionWorlds->setObjectName(QStringLiteral("actionWorlds"));
        actionWorlds.setTextId(QT_TRANSLATE_NOOP("MainWindow", "&View Worlds"));
        actionWorlds.setTooltipId(QT_TRANSLATE_NOOP(
            "MainWindow", "View the worlds of this instance."));
        all_actions.append(&actionWorlds);

        actionScreenshots = TranslatedAction(window);
        actionScreenshots->setObjectName(QStringLiteral("actionScreenshots"));
        actionScreenshots.setTextId(
            QT_TRANSLATE_NOOP("MainWindow", "Manage &Screenshots"));
        actionScreenshots.setTooltipId(QT_TRANSLATE_NOOP(
            "MainWindow", "View and upload screenshots for this instance."));
        all_actions.append(&actionScreenshots);

        actionChangeInstGroup = TranslatedAction(window);
        actionChangeInstGroup->setObjectName(
            QStringLiteral("actionChangeInstGroup"));
        actionChangeInstGroup.setTextId(
            QT_TRANSLATE_NOOP("MainWindow", "&Change Group..."));
        actionChangeInstGroup.setTooltipId(QT_TRANSLATE_NOOP(
            "MainWindow", "Change the selected instance's group."));
        actionChangeInstGroup->setShortcut(QKeySequence(tr("Ctrl+G")));
        all_actions.append(&actionChangeInstGroup);

        // FIXME: Add a way to create shortcuts on Mac.
#ifndef __APPLE__
        actionCreateShortcut = TranslatedAction(window);
        actionCreateShortcut->setObjectName(
            QStringLiteral("actionCreateShortcut"));
        actionCreateShortcut.setTextId(
            QT_TRANSLATE_NOOP("MainWindow", "Create desktop shortcut"));
        actionCreateShortcut.setTooltipId(QT_TRANSLATE_NOOP(
            "MainWindow", "Create a desktop shortcut to launch the instance."));
        all_actions.append(&actionCreateShortcut);
#endif

        actionViewSelectedMCFolder = TranslatedAction(window);
        actionViewSelectedMCFolder->setObjectName(
            QStringLiteral("actionViewSelectedMCFolder"));
        actionViewSelectedMCFolder.setTextId(
            QT_TRANSLATE_NOOP("MainWindow", "Minec&raft Folder"));
        actionViewSelectedMCFolder.setTooltipId(
            QT_TRANSLATE_NOOP("MainWindow",
                              "Open the selected instance's Minecraft folder "
                              "in a file browser."));
        actionViewSelectedMCFolder->setShortcut(QKeySequence(tr("Ctrl+M")));
        all_actions.append(&actionViewSelectedMCFolder);

        actionMods_Folder = TranslatedAction(window);
        actionMods_Folder->setObjectName(QStringLiteral("actionMods_Folder"));
        actionMods_Folder.setTextId(
            QT_TRANSLATE_NOOP("MainWindow", "M&ods Folder"));
        actionMods_Folder.setTooltipId(
            QT_TRANSLATE_NOOP("MainWindow", "Open the instance's mods folder."));
        all_actions.append(&actionMods_Folder);

        actionConfig_Folder = TranslatedAction(window);
        actionConfig_Folder->setObjectName(
            QStringLiteral("actionConfig_Folder"));
        actionConfig_Folder.setTextId(
            QT_TRANSLATE_NOOP("MainWindow", "Confi&g Folder"));
        actionConfig_Folder.setTooltipId(QT_TRANSLATE_NOOP(
            "MainWindow", "Open the instance's config folder."));
        // Qt on macOS is "smart" and will eat up this action when added to the
        // menu bar because it starts with the word "config"... Docs:
        // https://doc.qt.io/qt-5/qmenubar.html#qmenubar-as-a-global-menu-bar
        actionConfig_Folder->setMenuRole(QAction::NoRole);
        all_actions.append(&actionConfig_Folder);

        actionViewSelectedInstFolder = TranslatedAction(window);
        actionViewSelectedInstFolder->setObjectName(
            QStringLiteral("actionViewSelectedInstFolder"));
        actionViewSelectedInstFolder.setTextId(
            QT_TRANSLATE_NOOP("MainWindow", "&Instance Folder"));
        actionViewSelectedInstFolder.setTooltipId(QT_TRANSLATE_NOOP(
            "MainWindow",
            "Open the selected instance's root folder in a file browser."));
        all_actions.append(&actionViewSelectedInstFolder);

        actionExportInstance = TranslatedAction(window);
        actionExportInstance->setObjectName(
            QStringLiteral("actionExportInstance"));
        actionExportInstance.setTextId(
            QT_TRANSLATE_NOOP("MainWindow", "E&xport Instance..."));
        actionExportInstance.setTooltipId(QT_TRANSLATE_NOOP(
            "MainWindow", "Export the selected instance as a zip file."));
        actionExportInstance->setShortcut(QKeySequence(tr("Ctrl+E")));
        all_actions.append(&actionExportInstance);

        actionUpdateModpack = TranslatedAction(window);
        actionUpdateModpack->setObjectName(
            QStringLiteral("actionUpdateModpack"));
        actionUpdateModpack.setTextId(
            QT_TRANSLATE_NOOP("MainWindow", "Update &Modpack..."));
        actionUpdateModpack.setTooltipId(QT_TRANSLATE_NOOP(
            "MainWindow",
            "Update or change the version of the selected modpack."));
        actionUpdateModpack->setVisible(false);
        all_actions.append(&actionUpdateModpack);

        actionUpdateInstanceFromFile = TranslatedAction(window);
        actionUpdateInstanceFromFile->setObjectName(
            QStringLiteral("actionUpdateInstanceFromFile"));
        actionUpdateInstanceFromFile.setTextId(
            QT_TRANSLATE_NOOP("MainWindow", "&Update from File..."));
        actionUpdateInstanceFromFile.setTooltipId(QT_TRANSLATE_NOOP(
            "MainWindow",
            "Update the selected instance from a local .zip or .mrpack "
            "modpack."));
        all_actions.append(&actionUpdateInstanceFromFile);

        actionDeleteInstance = TranslatedAction(window);
        actionDeleteInstance->setObjectName(
            QStringLiteral("actionDeleteInstance"));
        actionDeleteInstance.setTextId(
            QT_TRANSLATE_NOOP("MainWindow", "Dele&te Instance"));
        actionDeleteInstance.setTooltipId(
            QT_TRANSLATE_NOOP("MainWindow", "Delete the selected instance."));
        actionDeleteInstance->setShortcuts(
            {QKeySequence(tr("Backspace")), QKeySequence::Delete});
        actionDeleteInstance->setAutoRepeat(false);
        all_actions.append(&actionDeleteInstance);

        actionCopyInstance = TranslatedAction(window);
        actionCopyInstance->setObjectName(QStringLiteral("actionCopyInstance"));
        actionCopyInstance->setIcon(APPLICATION->getThemedIcon(u"copy"_s));
        actionCopyInstance.setTextId(
            QT_TRANSLATE_NOOP("MainWindow", "Cop&y Instance..."));
        actionCopyInstance.setTooltipId(
            QT_TRANSLATE_NOOP("MainWindow", "Copy the selected instance."));
        actionCopyInstance->setShortcut(QKeySequence(tr("Ctrl+D")));
        all_actions.append(&actionCopyInstance);

        setInstanceActionsEnabled(false);
    }

    void createInstanceToolbar(QMainWindow* window)
    {
        instanceToolBar = TranslatedToolbar(window);
        instanceToolBar->setObjectName(QStringLiteral("instanceToolBar"));
        // disabled until we have an instance selected
        instanceToolBar->setEnabled(false);
        instanceToolBar->setMovable(true);
        instanceToolBar->setAllowedAreas(Qt::LeftToolBarArea |
                                         Qt::RightToolBarArea);
        instanceToolBar->setToolButtonStyle(Qt::ToolButtonTextOnly);
        instanceToolBar->setFloatable(false);
        instanceToolBar.setWindowTitleId(
            QT_TRANSLATE_NOOP("MainWindow", "Instance Toolbar"));

        instanceToolBar->addWidget(changeIconButton);
        instanceToolBar->addWidget(renameButton);

        instanceToolBar->addSeparator();

        instanceToolBar->addAction(actionLaunchInstance);
        instanceToolBar->addAction(actionKillInstance);
        instanceToolBar->addAction(actionPauseInstance);
        instanceToolBar->addAction(actionResumeInstance);

        instanceToolBar->addSeparator();

        instanceToolBar->addAction(actionEditInstance);
        instanceToolBar->addAction(actionEditInstNotes);
        instanceToolBar->addAction(actionMods);
        instanceToolBar->addAction(actionWorlds);
        instanceToolBar->addAction(actionScreenshots);
        instanceToolBar->addAction(actionChangeInstGroup);
#ifndef __APPLE__
        instanceToolBar->addAction(actionCreateShortcut);
#endif

        instanceToolBar->addSeparator();

        instanceToolBar->addAction(actionViewSelectedMCFolder);
        instanceToolBar->addAction(actionMods_Folder);
        instanceToolBar->addAction(actionConfig_Folder);
        instanceToolBar->addAction(actionViewSelectedInstFolder);

        instanceToolBar->addSeparator();

        instanceToolBar->addAction(actionExportInstance);
        instanceToolBar->addAction(actionUpdateModpack);
        instanceToolBar->addAction(actionUpdateInstanceFromFile);
        instanceToolBar->addAction(actionDeleteInstance);
        instanceToolBar->addAction(actionCopyInstance);

        configureToolBarButtons(instanceToolBar);

        all_toolbars.append(&instanceToolBar);
        window->addToolBar(Qt::RightToolBarArea, instanceToolBar);
    }

    void setupUi(MainWindow* window)
    {
        if (window->objectName().isEmpty())
        {
            window->setObjectName(QStringLiteral("MainWindow"));
        }
        window->resize(800, 600);
        window->setWindowIcon(APPLICATION->getThemedIcon(u"logo"_s));
        window->setWindowTitle(APPLICATION->applicationDisplayName());
#ifndef QT_NO_ACCESSIBILITY
        window->setAccessibleName(BuildConfig.LAUNCHER_NAME);
#endif

        createMainToolbarActions(window);
        createMenuActions(window);
        createInstanceActions(window);

        createMenuBar(window);

        createMainToolbar(window);

        centralWidget = new QWidget(window);
        centralWidget->setObjectName(QStringLiteral("centralWidget"));
        centralLayout = new QVBoxLayout(centralWidget);
        centralLayout->setSpacing(4);
        centralLayout->setObjectName(QStringLiteral("centralLayout"));
        centralLayout->setSizeConstraint(QLayout::SetDefaultConstraint);
        centralLayout->setContentsMargins(8, 8, 8, 0);

        instanceSearch = new QLineEdit(centralWidget);
        instanceSearch->setObjectName(QStringLiteral("instanceSearch"));
        instanceSearch->setPlaceholderText(
            QApplication::translate("MainWindow", "Search instances..."));
        instanceSearch->setAccessibleName(
            QApplication::translate("MainWindow", "Search instances"));
        instanceSearch->setClearButtonEnabled(true);
        instanceSearch->setFocusPolicy(Qt::StrongFocus);
        centralLayout->addWidget(instanceSearch);

        window->setCentralWidget(centralWidget);

        createStatusBar(window);
        createNewsToolbar(window);
        createInstanceToolbar(window);

        window->updateToolsMenu();

        retranslateUi(window);

        QMetaObject::connectSlotsByName(window);
    }  // setupUi

    void retranslateUi(MainWindow* window)
    {
        // all the actions
        for (auto* item : std::as_const(all_actions))
        {
            item->retranslate();
        }
        for (auto* item : std::as_const(all_toolbars))
        {
            item->retranslate();
        }
        for (auto* item : std::as_const(all_toolbuttons))
        {
            item->retranslate();
        }
        changeIconButton->setToolTip(actionChangeInstIcon->toolTip());
        renameButton->setToolTip(actionRenameInstance->toolTip());
#ifndef QT_NO_ACCESSIBILITY
        changeIconButton->setAccessibleName(actionChangeInstIcon->text());
#endif
        instanceSearch->setPlaceholderText(tr("Search instances..."));
#ifndef QT_NO_ACCESSIBILITY
        instanceSearch->setAccessibleName(tr("Search instances"));
#endif

        // playtime counter
        if (window->m_statusCenter)
        {
            window->updateStatusCenter();
        }
    }  // retranslateUi
};

MainWindow::MainWindow(QWidget* parent)
    : QMainWindow(parent), ui(new MainWindow::Ui)
{
    ui->setupUi(this);

    // Qt doesn't like vertical moving toolbars, so we have to force them...
    // See https://github.com/PolyMC/PolyMC/issues/493
    connect(ui->instanceToolBar, &QToolBar::orientationChanged, this,
            &MainWindow::keepInstanceToolbarVertical);

    // OSX magic.
    setUnifiedTitleAndToolBarOnMac(true);

    // Global shortcuts
    {
        // FIXME: This is kinda weird. and bad. We need some kind of managed
        // shutdown.
        auto* quit_shortcut = new QShortcut(QKeySequence::Quit, this);
        connect(quit_shortcut, &QShortcut::activated, qApp,
                &QCoreApplication::quit);
    }

    // Konami Code
    {
        secretEventFilter = new KonamiCode(this);
        connect(secretEventFilter, &KonamiCode::triggered, this,
                &MainWindow::konamiTriggered);
    }

    // Add the news label to the news toolbar.
    {
        m_newsChecker.reset(
            new NewsChecker(APPLICATION->network(), BuildConfig.NEWS_RSS_URL));
        newsLabel = new QToolButton();
        newsLabel->setObjectName(QStringLiteral("newsLabel"));
        newsLabel->setIcon(APPLICATION->getThemedIcon(u"news"_s));
        QSizePolicy news_policy(QSizePolicy::Ignored, QSizePolicy::Preferred);
        news_policy.setHorizontalStretch(1);
        newsLabel->setSizePolicy(news_policy);
        newsLabel->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
        newsLabel->setFocusPolicy(Qt::TabFocus);
#ifndef QT_NO_ACCESSIBILITY
        newsLabel->setAccessibleDescription(tr("Latest news"));
#endif
        ui->newsToolBar->insertWidget(ui->actionMoreNews, newsLabel);
        QObject::connect(newsLabel, &QAbstractButton::clicked, this,
                         &MainWindow::newsButtonClicked);
        QObject::connect(m_newsChecker.get(), &NewsChecker::newsLoaded, this,
                         &MainWindow::updateNewsLabel);
        updateNewsLabel();
    }

    // Create the instance list widget
    {
        view = new InstanceView(ui->centralWidget);
        view->setObjectName(QStringLiteral("instanceView"));
#ifndef QT_NO_ACCESSIBILITY
        view->setAccessibleName(tr("Instances"));
#endif

        view->setSelectionMode(QAbstractItemView::SingleSelection);
        // FIXME: leaks ListViewDelegate
        view->setItemDelegate(new ListViewDelegate(this));
        view->setFrameShape(QFrame::NoFrame);
        // do not show ugly blue border on the mac
        view->setAttribute(Qt::WA_MacShowFocusRect, false);

        view->installEventFilter(this);
        view->setContextMenuPolicy(Qt::CustomContextMenu);
        connect(view, &QWidget::customContextMenuRequested, this,
                &MainWindow::showInstanceContextMenu);
        connect(view, &InstanceView::droppedURLs, this,
                &MainWindow::droppedURLs, Qt::QueuedConnection);

        proxymodel = new InstanceProxyModel(this);
        proxymodel->setSourceModel(APPLICATION->instances());
        proxymodel->sort(0);
        connect(proxymodel, &InstanceProxyModel::dataChanged, this,
                &MainWindow::instanceDataChanged);

        view->setModel(proxymodel);
        view->setSourceOfGroupCollapseStatus(&isGroupCollapsed);
        connect(view, &InstanceView::groupStateChanged,
                APPLICATION->instances(), &InstanceList::onGroupStateChanged);
        ui->centralLayout->addWidget(view, 1);
    }
    // Instance search
    {
        connect(ui->instanceSearch, &QLineEdit::textChanged, proxymodel,
                &InstanceProxyModel::setSearchTerm);
        connect(ui->instanceSearch, &QLineEdit::returnPressed, this,
                &MainWindow::selectFirstInstance);

        auto* focus_search = new QShortcut(QKeySequence::Find, this);
        connect(focus_search, &QShortcut::activated, this,
                &MainWindow::focusInstanceSearch);

        auto* clear_search = new QShortcut(QKeySequence(Qt::Key_Escape), this);
        connect(clear_search, &QShortcut::activated, this,
                &MainWindow::clearInstanceSearch);
    }
    // The cat background
    {
        const bool cat_enabled =
            APPLICATION->settings()->get(u"TheCat"_s).toBool();
        ui->actionCAT->setChecked(cat_enabled);
        connect(ui->actionCAT, &QAction::toggled, this,
                &MainWindow::onCatToggled);
        setCatBackground(cat_enabled);
    }
    // start instance when double-clicked
    connect(view, &InstanceView::activated, this,
            &MainWindow::instanceActivated);

    // track the selection -- update the instance toolbar
    connect(view->selectionModel(), &QItemSelectionModel::currentChanged, this,
            &MainWindow::instanceChanged);

    // track icon changes and update the toolbar!
    connect(APPLICATION->icons(), &IconList::iconUpdated, this,
            &MainWindow::iconUpdated);

    // model reset -> selection is invalid. All the instance pointers are wrong.
    connect(APPLICATION->instances(), &InstanceList::dataIsInvalid, this,
            &MainWindow::selectionBad);

    // handle newly added instances
    connect(APPLICATION->instances(), &InstanceList::instanceSelectRequest,
            this, &MainWindow::instanceSelectRequest);
    connect(APPLICATION->instances(), &InstanceList::trashInstanceFailed, this,
            &MainWindow::onTrashInstanceFailed);
    connect(APPLICATION->instances(), &InstanceList::deleteInstanceFailed, this,
            &MainWindow::onDeleteInstanceFailed);

    // When the global settings page closes, we want to know about it and update
    // our state
    connect(APPLICATION, &Application::globalSettingsClosed, this,
            &MainWindow::globalSettingsClosed);
    connect(APPLICATION, &Application::catThemeChanged, this,
            &MainWindow::updateCat);
    connect(APPLICATION, &Application::applicationThemeChanged, this,
            &MainWindow::onThemeOrAccentChanged);
    connect(APPLICATION, &Application::dynamicAccentChanged, this,
            &MainWindow::onThemeOrAccentChanged);

    m_statusLeft = new QLabel(tr("No instance selected"), this);
    m_statusLeft->setObjectName(QStringLiteral("statusInstanceLabel"));
    // Let the description shrink so a long one doesn't inflate MainWindow's
    // minimum width.
    m_statusLeft->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    m_statusCenter = new QLabel(tr("Total playtime: 0s"), this);
    m_statusCenter->setObjectName(QStringLiteral("statusPlaytimeLabel"));
    statusBar()->addPermanentWidget(m_statusLeft, 1);
    statusBar()->addPermanentWidget(m_statusCenter, 0);

    // Add "manage accounts" button, right align
    QWidget* spacer = new QWidget();
    spacer->setObjectName(QStringLiteral("mainToolBarSpacer"));
    spacer->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
    ui->mainToolBar->addWidget(spacer);

    accountMenu = new QMenu(this);
    accountMenu->setObjectName(QStringLiteral("accountMenu"));
    // Use undocumented property...
    // https://stackoverflow.com/questions/7121718/create-a-scrollbar-in-a-submenu-qt
    accountMenu->setStyleSheet(u"QMenu { menu-scrollable: 1; }"_s);

    accountMenuButton = new QToolButton(this);
    accountMenuButton->setObjectName(QStringLiteral("accountMenuButton"));
    accountMenuButton->setMenu(accountMenu);
    accountMenuButton->setPopupMode(QToolButton::InstantPopup);
    accountMenuButton->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    accountMenuButton->setIcon(APPLICATION->getThemedIcon(u"noaccount"_s));
#ifndef QT_NO_ACCESSIBILITY
    accountMenuButton->setAccessibleDescription(tr("Manage accounts"));
#endif

    QWidgetAction* account_menu_button_action = new QWidgetAction(this);
    account_menu_button_action->setDefaultWidget(accountMenuButton);

    ui->mainToolBar->addAction(account_menu_button_action);

    // Update the menu when the active account changes.
    connect(APPLICATION->accounts(), &AccountList::defaultAccountChanged, this,
            &MainWindow::defaultAccountChanged);
    connect(APPLICATION->accounts(), &AccountList::listChanged, this,
            &MainWindow::repopulateAccountsMenu);

    // Show initial account
    defaultAccountChanged();

    // TODO: refresh accounts here?
    // auto accounts = APPLICATION->accounts();

    // load the news
    {
        m_newsChecker->reloadNews();
        updateNewsLabel();
    }

    if (BuildConfig.UPDATER_ENABLED && APPLICATION->updater())
    {
        updatesAllowedChanged(APPLICATION->updatesAreAllowed());

        connect(ui->actionCheckUpdate, &QAction::triggered, this,
                &MainWindow::checkForUpdates);
        connect(APPLICATION->updater(),
                &ExternalUpdater::canCheckForUpdatesChanged, this,
                &MainWindow::updatesAllowedChanged);
    }

    setSelectedInstanceById(
        APPLICATION->settings()->get(u"SelectedInstance"_s).toString());

    // removing this looks stupid
    view->setFocus();

    retranslateUi();
}

// macOS always has a native menu bar, so these fixes are not applicable
// Other systems may or may not have a native menu bar (most do not - it seems
// like only Ubuntu Unity does)
#ifndef Q_OS_MACOS
void MainWindow::keyReleaseEvent(QKeyEvent* event)
{
    if (event->key() == Qt::Key_Alt &&
        !APPLICATION->settings()->get(u"MenuBarInsteadOfToolBar"_s).toBool())
    {
        ui->menuBar->setVisible(!ui->menuBar->isVisible());
    }
    else
    {
        QMainWindow::keyReleaseEvent(event);
    }
}
#endif

void MainWindow::keepInstanceToolbarVertical()
{
    ui->instanceToolBar->setOrientation(Qt::Vertical);
}

void MainWindow::retranslateUi()
{
    auto* accounts = APPLICATION->accounts();
    const MinecraftAccountPtr default_account = accounts->defaultAccount();
    if (default_account)
    {
        const QString profile_label = profileInUseFilter(
            default_account->profileName(), default_account->isInUse());
        accountMenuButton->setText(profile_label);
    }
    else
    {
        accountMenuButton->setText(tr("Profiles"));
    }
#ifndef QT_NO_ACCESSIBILITY
    if (view)
    {
        view->setAccessibleName(tr("Instances"));
    }
    if (newsLabel)
    {
        newsLabel->setAccessibleDescription(tr("Latest news"));
    }
    if (accountMenuButton)
    {
        accountMenuButton->setAccessibleDescription(tr("Manage accounts"));
    }
#endif

    if (m_selectedInstance)
    {
        m_statusLeft->setText(m_selectedInstance->getStatusbarDescription());
    }
    else
    {
        m_statusLeft->setText(tr("No instance selected"));
    }

    ui->retranslateUi(this);
}

MainWindow::~MainWindow()
{
}

QMenu* MainWindow::createPopupMenu()
{
    QMenu* filtered_menu = QMainWindow::createPopupMenu();
    filtered_menu->removeAction(ui->mainToolBar->toggleViewAction());
    return filtered_menu;
}

void MainWindow::konamiTriggered()
{
    qCDebug(lcLauncher) << "Super Secret Mode ACTIVATED!";
}

void MainWindow::showInstanceContextMenu(const QPoint& pos)
{
    // The actions made here belong to the menu, so they are gone with it
    // instead of piling up on every right click
    QMenu menu;
    QList<QAction*> actions;

    QAction* separator_action = new QAction(u""_s, &menu);
    separator_action->setSeparator(true);

    const bool on_instance = view->indexAt(pos).isValid() && m_selectedInstance;
    if (on_instance)
    {
        actions = ui->instanceToolBar->actions();

        // replace the change icon widget with an actual action
        actions.replace(0, ui->actionChangeInstIcon);

        // replace the rename widget with an actual action
        actions.replace(1, ui->actionRenameInstance);

        // add header
        actions.prepend(separator_action);
        QAction* header_action = new QAction(m_selectedInstance->name(), &menu);
        header_action->setEnabled(false);
        actions.prepend(header_action);
    }
    else
    {
        const auto group = view->groupNameAt(pos);

        QAction* header_action = new QAction(BuildConfig.LAUNCHER_NAME, &menu);
        header_action->setEnabled(false);

        QAction* create_instance_action =
            new QAction(tr("Create instance"), &menu);
        create_instance_action->setToolTip(ui->actionAddInstance->toolTip());
        if (!group.isNull())
        {
            QVariantMap group_data;
            group_data[u"group"_s] = group;
            create_instance_action->setData(group_data);
        }

        connect(create_instance_action, &QAction::triggered, this,
                &MainWindow::on_actionAddInstance_triggered);

        actions.prepend(separator_action);
        actions.prepend(header_action);
        actions.append(create_instance_action);
        if (!group.isNull())
        {
            QAction* delete_group_action =
                new QAction(tr("Delete group '%1'").arg(group), &menu);
            QVariantMap group_data;
            group_data[u"group"_s] = group;
            delete_group_action->setData(group_data);
            connect(delete_group_action, &QAction::triggered, this,
                    &MainWindow::deleteGroup);
            actions.append(delete_group_action);
        }

        QAction* undo_trash_action =
            new QAction(tr("Undo last trash instance"), &menu);
        connect(undo_trash_action, &QAction::triggered, this,
                &MainWindow::undoTrashInstance);
        undo_trash_action->setEnabled(
            APPLICATION->instances()->trashedSomething());
        actions.append(undo_trash_action);
    }
    menu.addActions(actions);
    /*
    if (on_instance)
        menu.setEnabled(m_selectedInstance->canLaunch());
    */
    menu.exec(view->mapToGlobal(pos));
}

void MainWindow::updateMainToolBar()
{
    ui->menuBar->setVisible(
        APPLICATION->settings()->get(u"MenuBarInsteadOfToolBar"_s).toBool());
    ui->mainToolBar->setVisible(
        ui->menuBar->isNativeMenuBar() ||
        !APPLICATION->settings()->get(u"MenuBarInsteadOfToolBar"_s).toBool());
}

void MainWindow::selectFirstInstance()
{
    const auto first = proxymodel->index(0, 0);
    if (first.isValid())
    {
        view->selectionModel()->setCurrentIndex(
            first, QItemSelectionModel::ClearAndSelect);
    }
}

void MainWindow::focusInstanceSearch()
{
    ui->instanceSearch->setFocus();
    ui->instanceSearch->selectAll();
}

void MainWindow::clearInstanceSearch()
{
    if (ui->instanceSearch->hasFocus() && !ui->instanceSearch->text().isEmpty())
    {
        ui->instanceSearch->clear();
        view->setFocus();
    }
}

void MainWindow::launchSelectedInstance()
{
    APPLICATION->launch(m_selectedInstance, true, false);
}

void MainWindow::launchSelectedInstanceOffline()
{
    APPLICATION->launch(m_selectedInstance, false, false);
}

void MainWindow::launchSelectedInstanceDemo()
{
    APPLICATION->launch(m_selectedInstance, false, true);
}

void MainWindow::launchSelectedInstanceWithProfiler()
{
    launchSelectedInstanceWithProfilerAction(true);
}

void MainWindow::launchSelectedInstanceWithProfilerOffline()
{
    launchSelectedInstanceWithProfilerAction(false);
}

void MainWindow::launchSelectedInstanceWithProfilerAction(bool online)
{
    auto* action = qobject_cast<QAction*>(sender());
    if (!action)
    {
        return;
    }
    auto* profiler = APPLICATION->profiler(action->data().toString());
    if (!profiler)
    {
        return;
    }
    APPLICATION->launch(m_selectedInstance, online, false, profiler);
}

void MainWindow::updateToolsMenu()
{
    QToolButton* launch_button = qobject_cast<QToolButton*>(
        ui->instanceToolBar->widgetForAction(ui->actionLaunchInstance));

    const bool can_launch =
        m_selectedInstance && m_selectedInstance->canLaunch();
    auto* instance = qobject_cast<MinecraftInstance*>(m_selectedInstance.get());
    const bool can_demo = can_launch && instance && instance->supportsDemo();

    ui->actionLaunchInstance->setEnabled(can_launch);
    ui->actionLaunchInstanceOffline->setEnabled(can_launch);
    ui->actionLaunchInstanceDemo->setEnabled(can_demo);

    QMenu* launch_menu = ui->actionLaunchInstance->menu();
    if (launch_button)
    {
        launch_button->setPopupMode(QToolButton::MenuButtonPopup);
    }
    if (launch_menu)
    {
        // The launch actions are owned by launch_menu. Delete them later
        // instead of letting clear() delete them right away: this runs when one
        // of them gets triggered, while that action is still emitting its
        // signals.
        for (auto* action : launch_menu->actions())
        {
            launch_menu->removeAction(action);
            if (action->parent() == launch_menu)
            {
                action->deleteLater();
            }
        }
    }
    else
    {
        launch_menu = new QMenu(this);
    }

    QAction* normal_launch = launch_menu->addAction(tr("Launch"));
    normal_launch->setShortcut(QKeySequence::Open);
    QAction* normal_launch_offline =
        launch_menu->addAction(tr("Launch Offline"));
    normal_launch_offline->setShortcut(QKeySequence(tr("Ctrl+Shift+O")));
    QAction* normal_launch_demo = launch_menu->addAction(tr("Launch Demo"));
    normal_launch_demo->setShortcut(QKeySequence(tr("Ctrl+Alt+O")));
    normal_launch->setEnabled(can_launch);
    normal_launch_offline->setEnabled(can_launch);
    normal_launch_demo->setEnabled(can_demo);
    if (m_selectedInstance)
    {
        connect(normal_launch, &QAction::triggered, this,
                &MainWindow::launchSelectedInstance);
        connect(normal_launch_offline, &QAction::triggered, this,
                &MainWindow::launchSelectedInstanceOffline);
        connect(normal_launch_demo, &QAction::triggered, this,
                &MainWindow::launchSelectedInstanceDemo);
    }

    const QString profilers_title = tr("Profilers");
    launch_menu->addSeparator()->setText(profilers_title);
    const auto& profilers = APPLICATION->profilers();
    for (auto it = profilers.cbegin(); it != profilers.cend(); ++it)
    {
        const QString& profiler_id = it->first;
        const auto& profiler = it->second;
        QAction* profiler_action = launch_menu->addAction(profiler->name());
        QAction* profiler_offline_action =
            launch_menu->addAction(tr("%1 Offline").arg(profiler->name()));
        QString error;
        if (!profiler->check(&error))
        {
            profiler_action->setDisabled(true);
            profiler_offline_action->setDisabled(true);
            const QString profiler_tooltip =
                tr("Profiler not setup correctly. Go into settings, \"External "
                   "Tools\".");
            profiler_action->setToolTip(profiler_tooltip);
            profiler_offline_action->setToolTip(profiler_tooltip);
        }
        else if (m_selectedInstance)
        {
            profiler_action->setEnabled(m_selectedInstance->canLaunch());
            profiler_offline_action->setEnabled(
                m_selectedInstance->canLaunch());
            profiler_action->setData(profiler_id);
            profiler_offline_action->setData(profiler_id);

            connect(profiler_action, &QAction::triggered, this,
                    &MainWindow::launchSelectedInstanceWithProfiler);
            connect(profiler_offline_action, &QAction::triggered, this,
                    &MainWindow::launchSelectedInstanceWithProfilerOffline);
        }
        else
        {
            profiler_action->setDisabled(true);
            profiler_offline_action->setDisabled(true);
        }
    }
    ui->actionLaunchInstance->setMenu(launch_menu);
}

void MainWindow::repopulateAccountsMenu()
{
    // The account actions are owned by accountMenu. Delete them later instead
    // of letting clear() delete them right away: this runs when one of them
    // gets triggered, while that action is still emitting its signals.
    ui->profileMenu->clear();
    for (auto* action : accountMenu->actions())
    {
        accountMenu->removeAction(action);
        if (action->parent() == accountMenu)
        {
            action->deleteLater();
        }
    }

    auto* accounts = APPLICATION->accounts();
    const MinecraftAccountPtr default_account = accounts->defaultAccount();

    if (default_account)
    {
        const QString profile_label = profileInUseFilter(
            default_account->profileName(), default_account->isInUse());
        accountMenuButton->setText(profile_label);
    }

    ui->all_actions.removeAll(&ui->actionNoAccountsAdded);
    if (accounts->count() <= 0)
    {
        ui->actionNoAccountsAdded = TranslatedAction(accountMenu);
        ui->actionNoAccountsAdded->setObjectName(
            QStringLiteral("actionNoAccountsAdded"));
        ui->actionNoAccountsAdded.setTextId(
            QT_TRANSLATE_NOOP("MainWindow", "No accounts added!"));
        ui->actionNoAccountsAdded->setEnabled(false);
        accountMenu->addAction(ui->actionNoAccountsAdded);
        ui->profileMenu->addAction(ui->actionNoAccountsAdded);
        ui->all_actions.append(&ui->actionNoAccountsAdded);
        ui->actionNoAccountsAdded.retranslate();
    }
    else
    {
        // TODO: Nicer way to iterate?
        for (int i = 0; i < accounts->count(); i++)
        {
            const MinecraftAccountPtr account = accounts->at(i);
            const QString profile_label =
                profileInUseFilter(account->profileName(), account->isInUse());
            // Owned by the menu, so they get deleted when the menu is rebuilt
            // instead of piling up
            QAction* action = new QAction(profile_label, accountMenu);
            action->setData(i);
            action->setCheckable(true);
            if (default_account == account)
            {
                action->setChecked(true);
            }

            const auto face = account->getFace();
            if (!face.isNull())
            {
                action->setIcon(face);
            }
            else
            {
                action->setIcon(APPLICATION->getThemedIcon(u"noaccount"_s));
            }

            const int highest_number_key = 9;
            if (i < highest_number_key)
            {
                action->setShortcut(QKeySequence(tr("Ctrl+%1").arg(i + 1)));
            }

            accountMenu->addAction(action);
            ui->profileMenu->addAction(action);
            connect(action, &QAction::triggered, this,
                    &MainWindow::changeActiveAccount);
        }
    }

    accountMenu->addSeparator();
    ui->profileMenu->addSeparator();

    ui->all_actions.removeAll(&ui->actionNoDefaultAccount);
    ui->actionNoDefaultAccount = TranslatedAction(accountMenu);
    ui->actionNoDefaultAccount->setObjectName(
        QStringLiteral("actionNoDefaultAccount"));
    ui->actionNoDefaultAccount.setTextId(
        QT_TRANSLATE_NOOP("MainWindow", "No Default Account"));
    ui->actionNoDefaultAccount->setCheckable(true);
    ui->actionNoDefaultAccount->setIcon(
        APPLICATION->getThemedIcon(u"noaccount"_s));
    ui->actionNoDefaultAccount->setData(-1);
    ui->actionNoDefaultAccount->setShortcut(QKeySequence(tr("Ctrl+0")));
    if (!default_account)
    {
        ui->actionNoDefaultAccount->setChecked(true);
    }

    accountMenu->addAction(ui->actionNoDefaultAccount);
    ui->profileMenu->addAction(ui->actionNoDefaultAccount);
    connect(ui->actionNoDefaultAccount, &QAction::triggered, this,
            &MainWindow::changeActiveAccount);
    ui->all_actions.append(&ui->actionNoDefaultAccount);
    ui->actionNoDefaultAccount.retranslate();

    accountMenu->addSeparator();
    ui->profileMenu->addSeparator();
    accountMenu->addAction(ui->actionManageAccounts);
    ui->profileMenu->addAction(ui->actionManageAccounts);
}

void MainWindow::updatesAllowedChanged(bool allowed)
{
    if (!BuildConfig.UPDATER_ENABLED)
    {
        return;
    }
    ui->actionCheckUpdate->setEnabled(allowed);
}

/*
 * Assumes the sender is a QAction
 */
void MainWindow::changeActiveAccount()
{
    QAction* action = qobject_cast<QAction*>(sender());
    if (!action)
    {
        return;
    }

    // Profile's associated Mojang username
    if (action->data().userType() != QMetaType::Int)
    {
        return;
    }

    const QVariant action_data = action->data();
    bool valid = false;
    int index = action_data.toInt(&valid);
    if (!valid)
    {
        index = -1;
    }
    auto* accounts = APPLICATION->accounts();
    MinecraftAccountPtr new_account = nullptr;
    if (index >= 0 && index < accounts->count())
    {
        new_account = accounts->at(index);
    }
    if (accounts->defaultAccount() == new_account)
    {
        action->setChecked(true);
        return;
    }
    accounts->setDefaultAccount(new_account);
}

void MainWindow::defaultAccountChanged()
{
    repopulateAccountsMenu();

    const MinecraftAccountPtr account =
        APPLICATION->accounts()->defaultAccount();

    // FIXME: this needs adjustment for MSA
    if (account && account->profileName() != ""_L1)
    {
        const QString profile_label =
            profileInUseFilter(account->profileName(), account->isInUse());
        accountMenuButton->setText(profile_label);
        const auto face = account->getFace();
        if (face.isNull())
        {
            accountMenuButton->setIcon(APPLICATION->getThemedIcon(u"noaccount"_s));
        }
        else
        {
            accountMenuButton->setIcon(face);
        }
        return;
    }

    // Set the icon to the "no account" icon.
    accountMenuButton->setIcon(APPLICATION->getThemedIcon(u"noaccount"_s));
    accountMenuButton->setText(tr("Profiles"));
}

bool MainWindow::eventFilter(QObject* obj, QEvent* ev)
{
    if (obj == view)
    {
        if (ev->type() == QEvent::KeyPress)
        {
            secretEventFilter->input(ev);
            const auto* key_event = static_cast<const QKeyEvent*>(ev);
            switch (key_event->key())
            {
                    /*
                case Qt::Key_Enter:
                case Qt::Key_Return:
                    activateInstance(m_selectedInstance);
                    return true;
                    */
                case Qt::Key_Delete:
                    on_actionDeleteInstance_triggered();
                    return true;
                case Qt::Key_F5:
                    refreshInstances();
                    return true;
                case Qt::Key_F2:
                    on_actionRenameInstance_triggered();
                    return true;
                default:
                    break;
            }
        }
    }
    return QMainWindow::eventFilter(obj, ev);
}

void MainWindow::updateNewsLabel()
{
    if (m_newsChecker->isLoadingNews())
    {
        newsLabel->setText(tr("Loading news..."));
        newsLabel->setEnabled(false);
        ui->actionMoreNews->setVisible(false);
    }
    else
    {
        const QList<NewsEntry> entries = m_newsChecker->getNewsEntries();
        if (entries.length() > 0)
        {
            newsLabel->setText(entries[0].title);
            newsLabel->setEnabled(true);
            ui->actionMoreNews->setVisible(true);
        }
        else
        {
            newsLabel->setText(tr("No news available."));
            newsLabel->setEnabled(false);
            ui->actionMoreNews->setVisible(false);
        }
    }
}

void MainWindow::onCatToggled(bool state)
{
    setCatBackground(state);
    APPLICATION->settings()->set(u"TheCat"_s, state);
}

void MainWindow::setCatBackground(bool enabled)
{
    if (enabled)
    {
        const QDateTime now = QDateTime::currentDateTime();
        const QDateTime birthday(QDate(now.date().year(), 11, 30), QTime(0, 0));
        const QDateTime christmas_start(
            QDate(now.date().year(), 12, 5),
            QTime(0,
                  0));  // should start early December instead of on Christmas
        const QDateTime christmas_end(QDate(now.date().year(), 1, 7),
                                      QTime(0, 0));  // end at midnight of the 7th
        const QDateTime milk_start(QDate(now.date().year(), 6, 1),
                                   QTime(0, 0));  // National Dairy Month
        const QDateTime milk_end(QDate(now.date().year(), 7, 1), QTime(0, 0));

        QString cat = u"default"_s;
        const QString cat_style =
            APPLICATION->settings()->get(u"CatStyle"_s).toString();

        if (cat_style == "Manul"_L1)
        {
            cat = u"manul"_s;
        }
        else if (cat_style == "Floppa"_L1)
        {
            cat = u"floppa"_s;
        }
        else if (cat_style == "Jinx"_L1)
        {
            cat = u"jinx"_s;
        }

        if (christmas_start <= now || now < christmas_end)
        {
            cat += u"Catmas"_s;
        }
        else if (qAbs(now.daysTo(birthday)) <= 12)
        {
            cat += u"Cattiversary"_s;
        }
        else if (milk_start <= now && now < milk_end)
        {
            cat += u"Catmilk"_s;
        }
        else
        {
            cat += u"Cat"_s;
        }

        QString cat_position = APPLICATION->settings()
                                   ->get(u"CatPosition"_s)
                                   .toString()
                                   .toLower()
                                   .trimmed();
        if (cat_position != "top left"_L1 && cat_position != "bottom left"_L1 &&
            cat_position != "bottom right"_L1 && cat_position != "top right"_L1)
        {
            cat_position = u"top right"_s;
        }

        view->setStyleSheet(uR"(
InstanceView
{
    background-image: url(:/backgrounds/%1);
    background-attachment: fixed;
    background-clip: padding;
    background-position: %2;
    background-repeat: none;
    background-color:palette(base);
})"_s
                                .arg(cat, cat_position));
    }
    else
    {
        view->setStyleSheet(QString());
    }
}

void MainWindow::runModalTask(Task* task)
{
    ProgressDialog load_dialog(this);
    load_dialog.setSkipButton(true, tr("Abort"));
    load_dialog.execWithTask(task);

    if (task->getState() == Task::State::Failed)
    {
        CustomMessageBox::selectable(this, tr("Error"), task->failReason(),
                                     QMessageBox::Critical)
            ->show();
    }
    else if (task->wasSuccessful())
    {
        const QStringList warnings = task->warnings();
        if (warnings.count())
        {
            CustomMessageBox::selectable(
                this, tr("Warnings"), warnings.join(u'\n'), QMessageBox::Warning)
                ->show();
        }
    }
    else if (task->getState() == Task::State::AbortedByUser)
    {
        CustomMessageBox::selectable(
            this, tr("Task aborted"),
            tr("The task has been aborted by the user."),
            QMessageBox::Information)
            ->show();
    }

    qCDebug(lcLauncher) << "MainWindow::runModalTask: execWithTask exited properly";
}

void MainWindow::instanceFromInstanceTask(InstanceTask* task)
{
    unique_qobject_ptr<Task> wrapped_task(
        APPLICATION->instances()->wrapInstanceTask(task));
    runModalTask(wrapped_task.get());
}

void MainWindow::on_actionCopyInstance_triggered()
{
    if (!m_selectedInstance)
    {
        return;
    }
    auto instance = m_selectedInstance;

    CopyInstanceDialog copy_instance_dialog(instance, this);
    if (!copy_instance_dialog.exec())
    {
        return;
    }

    auto* copy_task = new InstanceCopyTask(
        instance, copy_instance_dialog.shouldCopySaves(),
        copy_instance_dialog.shouldKeepPlaytime());
    copy_task->setName(copy_instance_dialog.instName());
    copy_task->setGroup(copy_instance_dialog.instGroup());
    copy_task->setIcon(copy_instance_dialog.iconKey());
    unique_qobject_ptr<Task> task(
        APPLICATION->instances()->wrapInstanceTask(copy_task));
    runModalTask(task.get());
}

void MainWindow::addInstance(const QString& url)
{
    QString group_name;
    if (auto* action = qobject_cast<QAction*>(sender()))
    {
        group_name = action->data().toMap().value(u"group"_s).toString();
    }

    if (group_name.isEmpty())
    {
        group_name = APPLICATION->settings()
                         ->get(u"LastUsedGroupForNewInstance"_s)
                         .toString();
    }

    InstanceTask* creation_task = nullptr;
    {
        // Destroy NewInstanceDialog (and all loaded modpack browser pages and
        // logo caches) before running the download/extraction task so transient
        // browser memory is released before new instance objects are allocated.
        NewInstanceDialog new_instance_dialog(group_name, url, this);
        if (!new_instance_dialog.exec())
        {
            QPixmapCache::clear();
            return;
        }

        APPLICATION->settings()->set(u"LastUsedGroupForNewInstance"_s,
                                     new_instance_dialog.instGroup());
        creation_task = new_instance_dialog.extractTask();
    }
    QPixmapCache::clear();
    if (creation_task)
    {
        instanceFromInstanceTask(creation_task);
        QPixmapCache::clear();
    }
}

void MainWindow::on_actionAddInstance_triggered()
{
    addInstance();
}

void MainWindow::droppedURLs(QList<QUrl> urls)
{
    for (const auto& url : urls)
    {
        if (url.isLocalFile())
        {
            addInstance(url.toLocalFile());
        }
        else
        {
            addInstance(url.toString());
        }
        // Only process one dropped file...
        break;
    }
}

void MainWindow::on_actionREDDIT_triggered()
{
    DesktopServices::openUrl(QUrl(BuildConfig.SUBREDDIT_URL));
}

void MainWindow::on_actionDISCORD_triggered()
{
    DesktopServices::openUrl(QUrl(BuildConfig.DISCORD_URL));
}

void MainWindow::on_actionChangeInstIcon_triggered()
{
    if (!m_selectedInstance)
    {
        return;
    }
    auto instance = m_selectedInstance;

    IconPickerDialog dialog(this);
    dialog.execWithSelection(instance->iconKey());
    if (dialog.result() == QDialog::Accepted)
    {
        instance->setIconKey(dialog.selectedIconKey);
        if (m_selectedInstance == instance)
        {
            updateInstanceToolIcon(dialog.selectedIconKey);
        }
    }
}

void MainWindow::iconUpdated(QString icon)
{
    if (icon == m_currentInstIcon)
    {
        const auto instance_icon = APPLICATION->icons()->getIcon(m_currentInstIcon);
        ui->actionChangeInstIcon->setIcon(instance_icon);
        ui->changeIconButton->setIcon(instance_icon);
    }
    if (view && view->viewport())
    {
        view->viewport()->update();
    }
}

void MainWindow::updateInstanceToolIcon(const QString& key)
{
    m_currentInstIcon = key;
    const auto icon = APPLICATION->icons()->getIcon(m_currentInstIcon);
    ui->actionChangeInstIcon->setIcon(icon);
    ui->changeIconButton->setIcon(icon);
}

void MainWindow::onThemeOrAccentChanged()
{
    if (view && view->viewport())
    {
        view->viewport()->update();
    }
}

void MainWindow::setSelectedInstanceById(const QString& id)
{
    if (id.isNull())
    {
        return;
    }
    const QModelIndex index =
        APPLICATION->instances()->getInstanceIndexById(id);
    if (index.isValid())
    {
        const QModelIndex selection_index = proxymodel->mapFromSource(index);
        view->selectionModel()->setCurrentIndex(
            selection_index, QItemSelectionModel::ClearAndSelect);
        updateStatusCenter();
    }
}

void MainWindow::on_actionChangeInstGroup_triggered()
{
    if (!m_selectedInstance)
    {
        return;
    }

    bool ok = false;
    const InstanceId instance_id = m_selectedInstance->id();
    QString name(APPLICATION->instances()->getInstanceGroup(instance_id));
    auto groups = APPLICATION->instances()->getGroups();
    groups.insert(0, u""_s);
    groups.sort(Qt::CaseInsensitive);
    const int current_index = groups.indexOf(name);

    name = QInputDialog::getItem(this, tr("Group name"),
                                 tr("Enter a new group name."), groups,
                                 current_index, true, &ok);
    name = name.simplified();
    if (ok)
    {
        APPLICATION->instances()->setInstanceGroup(instance_id, name);
    }
}

void MainWindow::on_actionCreateShortcut_triggered()
{
    if (!m_selectedInstance)
    {
        return;
    }

    const QString desktop =
        QStandardPaths::writableLocation(QStandardPaths::DesktopLocation);
    const QString executable_path = APPLICATION->applicationFilePath();
    const InstanceId instance_id = m_selectedInstance->id();
    const QString name = m_selectedInstance->name();
    QString safe_name = FS::removeInvalidFilenameChars(name);
    safe_name.replace(QStringLiteral(".."), QStringLiteral("_"));
    if (safe_name.isEmpty())
    {
        safe_name = QStringLiteral("Instance");
    }
#if defined(WIN32) || defined(_WIN32) || defined(__WIN32__) || defined(__NT__)
    QString escaped_instance_id = instance_id;
    escaped_instance_id.replace(u'"', QStringLiteral("\\\""));
    const QString shortcut_path = QDir::toNativeSeparators(FS::pathCombine(
        desktop, QStringLiteral("Launch %1.lnk").arg(safe_name)));
    createLink(
        QDir::toNativeSeparators(executable_path).toStdWString().c_str(),
        shortcut_path.toStdWString().c_str(),
        QStringLiteral("Launch instance %1").arg(name).toStdWString().c_str(),
        QStringLiteral("-l \"%1\"")
            .arg(escaped_instance_id)
            .toStdWString()
            .c_str());
#else
    QString safe_instance_id = FS::removeInvalidFilenameChars(instance_id);
    safe_instance_id.replace(".."_L1, "_"_L1);
    if (safe_instance_id.isEmpty())
    {
        safe_instance_id = safe_name;
    }
    const QString exec_command =
        APPLICATION->isFlatpak()
            ? QStringLiteral("flatpak run org.polymc.PolyMC")
            : quoteDesktopExecArg(executable_path);
    QString desktop_name = name;
    desktop_name.replace(u'\r', u' ').replace(u'\n', u' ');
    QString icon_name = BuildConfig.LAUNCHER_DESKTOPFILENAME;
    if (icon_name.endsWith(".desktop"_L1))
    {
        icon_name.chop(8);
    }

    QFile shortcut_file(FS::pathCombine(
        desktop, QStringLiteral("Launch %1.desktop").arg(safe_instance_id)));
    if (shortcut_file.open(QFile::WriteOnly | QFile::Truncate))
    {
        QTextStream out(&shortcut_file);
        out << "[Desktop Entry]\n"
            << "Type=Application\n"
            << "Name=" << desktop_name << "\n"
            << "Icon=" << icon_name << "\n"
            << "Exec=" << exec_command << " -l "
            << quoteDesktopExecArg(instance_id) << " %U\n"
            << "Terminal=false\n";
        out.flush();
        shortcut_file.setPermissions(shortcut_file.permissions() |
                                     QFileDevice::ExeOwner);
    }
    shortcut_file.close();
#endif
}

void MainWindow::deleteGroup()
{
    auto* action = qobject_cast<QAction*>(sender());
    if (!action)
    {
        return;
    }
    const auto map = action->data().toMap();
    if (!map.contains(u"group"_s))
    {
        return;
    }
    const QString group_name = map[u"group"_s].toString();
    if (!group_name.isEmpty())
    {
        const auto reply = QMessageBox::question(
            this, tr("Delete group"),
            tr("Are you sure you want to delete the group %1?").arg(group_name),
            QMessageBox::Yes | QMessageBox::No);
        if (reply == QMessageBox::Yes)
        {
            APPLICATION->instances()->deleteGroup(group_name);
        }
    }
}

void MainWindow::undoTrashInstance()
{
    APPLICATION->instances()->undoTrashInstance();
}

void MainWindow::on_actionViewInstanceFolder_triggered()
{
    const QString instance_dir =
        APPLICATION->settings()->get(u"InstanceDir"_s).toString();
    DesktopServices::openPath(instance_dir);
}

void MainWindow::refreshInstances()
{
    APPLICATION->instances()->loadList();
}

void MainWindow::on_actionViewCentralModsFolder_triggered()
{
    DesktopServices::openPath(
        APPLICATION->settings()->get(u"CentralModsDir"_s).toString(), true);
}

void MainWindow::on_actionMods_Folder_triggered()
{
    if (m_selectedInstance)
    {
        const QString mods_folder = m_selectedInstance->modsRoot();
        DesktopServices::openPath(QDir(mods_folder).absolutePath(), true);
    }
}

void MainWindow::on_actionConfig_Folder_triggered()
{
    if (m_selectedInstance)
    {
        const QString config_folder =
            m_selectedInstance->instanceConfigFolder();
        DesktopServices::openPath(QDir(config_folder).absolutePath());
    }
}

void MainWindow::checkForUpdates()
{
    if (auto* updater = APPLICATION->updater())
    {
        updater->setBetaAllowed(
            APPLICATION->settings()->get(u"UpdateChannel"_s).toString() == "beta"_L1);
        updater->checkForUpdates();
    }
    else
    {
        qCWarning(lcLauncher) << "Updater not set up. Cannot check for updates.";
    }
}

void MainWindow::on_actionSettings_triggered()
{
    APPLICATION->ShowGlobalSettings(this, u"global-settings"_s);
}

void MainWindow::globalSettingsClosed()
{
    // FIXME: quick HACK to make this work. improve, optimize.
    APPLICATION->instances()->loadList();
    proxymodel->invalidate();
    proxymodel->sort(0);
    updateMainToolBar();
    updateToolsMenu();
    updateStatusCenter();
    updateCat();
    ui->actionCAT->setVisible(
        APPLICATION->settings()->get(u"ShowCatButton"_s).toBool());
    // This needs to be done to prevent UI elements disappearing in the event
    // the config is changed but PolyMC exits abnormally, causing the window
    // state to never be saved:
    APPLICATION->settings()->set(u"MainWindowState"_s, saveState().toBase64());
    update();
}

void MainWindow::on_actionEditInstNotes_triggered()
{
    APPLICATION->showInstanceWindow(m_selectedInstance, u"notes"_s);
}

void MainWindow::on_actionWorlds_triggered()
{
    APPLICATION->showInstanceWindow(m_selectedInstance, u"worlds"_s);
}

void MainWindow::on_actionMods_triggered()
{
    APPLICATION->showInstanceWindow(m_selectedInstance, u"mods"_s);
}

void MainWindow::on_actionEditInstance_triggered()
{
    APPLICATION->showInstanceWindow(m_selectedInstance);
}

void MainWindow::on_actionScreenshots_triggered()
{
    APPLICATION->showInstanceWindow(m_selectedInstance, u"screenshots"_s);
}

void MainWindow::on_actionManageAccounts_triggered()
{
    APPLICATION->ShowGlobalSettings(this, u"accounts"_s);
}

void MainWindow::on_actionReportBug_triggered()
{
    DesktopServices::openUrl(QUrl(BuildConfig.BUG_TRACKER_URL));
}

void MainWindow::on_actionOpenWiki_triggered()
{
    DesktopServices::openUrl(QUrl(BuildConfig.HELP_URL.arg(u""_s)));
}

void MainWindow::on_actionMoreNews_triggered()
{
    auto entries = m_newsChecker->getNewsEntries();
    NewsDialog news_dialog(entries, this);
    news_dialog.exec();
}

void MainWindow::newsButtonClicked()
{
    auto entries = m_newsChecker->getNewsEntries();
    NewsDialog news_dialog(entries, this);
    news_dialog.toggleArticleList();
    news_dialog.exec();
}

void MainWindow::on_actionAbout_triggered()
{
    AboutDialog dialog(this);
    dialog.exec();
}

void MainWindow::on_actionDeleteInstance_triggered()
{
    if (!m_selectedInstance || m_selectedInstance->isRunning())
    {
        return;
    }

    auto instance = m_selectedInstance;
    const auto id = instance->id();

    const auto response =
        CustomMessageBox::selectable(
            this, tr("CAREFUL!"),
            tr("About to delete: %1\nThis instance will be "
               "trashed.\nYou can recover the instance from the "
               "system trashbin.\n\nAre you sure?")
                .arg(instance->name()),
            QMessageBox::Warning, QMessageBox::Yes | QMessageBox::No,
            QMessageBox::No)
            ->exec();
    if (response == QMessageBox::Yes)
    {
        APPLICATION->instances()->trashInstance(id);
    }
}

void MainWindow::onTrashInstanceFailed(QString id, QString name)
{
    if (!isVisible())
    {
        return;
    }

    const auto response =
        CustomMessageBox::selectable(
            this, tr("CAREFUL!"),
            tr("About to delete: %1\nMoving the instance to the system "
               "trashbin failed.\nThe instance will now be deleted. This is "
               "PERMANENT, and you CANNOT get your data back.\n\nAre you sure?")
                .arg(name),
            QMessageBox::Warning, QMessageBox::Yes | QMessageBox::No,
            QMessageBox::No)
            ->exec();
    if (response == QMessageBox::Yes)
    {
        APPLICATION->instances()->deleteInstance(id);
    }
}

void MainWindow::onDeleteInstanceFailed(QString /*id*/, QString name)
{
    if (!isVisible())
    {
        return;
    }

    CustomMessageBox::selectable(
        this, tr("Error"),
        tr("Failed to completely delete '%1'. Some files may still be in use.")
            .arg(name),
        QMessageBox::Warning)
        ->exec();
}

void MainWindow::on_actionExportInstance_triggered()
{
    if (m_selectedInstance)
    {
        ExportInstanceDialog dialog(m_selectedInstance, this);
        dialog.exec();
    }
}

void MainWindow::on_actionUpdateModpack_triggered()
{
    if (!m_selectedInstance || !m_selectedInstance->isManagedPack() ||
        m_selectedInstance->isRunning())
    {
        return;
    }

    UpdateModpackDialog dialog(m_selectedInstance, this);
    dialog.exec();
}

void MainWindow::on_actionUpdateInstanceFromFile_triggered()
{
    if (!m_selectedInstance || m_selectedInstance->isRunning())
    {
        return;
    }

    const QString filter =
        tr("Modpacks (*.zip *.mrpack);;Zip archive (*.zip);;Modrinth pack "
           "(*.mrpack)");
    const QUrl url = QFileDialog::getOpenFileUrl(
        this, tr("Choose modpack archive"), QUrl(), filter);
    if (!url.isValid())
    {
        return;
    }

    const QString file_name = url.isLocalFile()
                                  ? QFileInfo(url.toLocalFile()).fileName()
                                  : url.fileName();
    const auto response =
        CustomMessageBox::selectable(
            this, tr("Update instance from file"),
            tr("Update '%1' from '%2'?\n\nMake sure you have backed up "
               "important worlds and configs before updating, as pack "
               "overrides may overwrite existing files.")
                .arg(m_selectedInstance->name(), file_name),
            QMessageBox::Warning, QMessageBox::Yes | QMessageBox::Cancel,
            QMessageBox::Cancel)
            ->exec();
    if (response != QMessageBox::Yes)
    {
        return;
    }

    auto* import_task = new InstanceImportTask(url, this);
    import_task->setName(m_selectedInstance->name());
    import_task->setIcon(m_selectedInstance->iconKey());
    import_task->setTargetInstanceId(m_selectedInstance->id());
    const unique_qobject_ptr<Task> task(
        APPLICATION->instances()->wrapInstanceTask(import_task));
    runModalTask(task.get());
}

void MainWindow::on_actionRenameInstance_triggered()
{
    if (m_selectedInstance)
    {
        view->edit(view->currentIndex());
    }
}

void MainWindow::on_actionViewSelectedInstFolder_triggered()
{
    if (m_selectedInstance)
    {
        const QString instance_root = m_selectedInstance->instanceRoot();
        DesktopServices::openPath(QDir(instance_root).absolutePath());
    }
}

void MainWindow::on_actionViewSelectedMCFolder_triggered()
{
    if (m_selectedInstance)
    {
        const QString game_root = m_selectedInstance->gameRoot();
        if (!FS::ensureFilePathExists(game_root))
        {
            // TODO: report error
            return;
        }
        DesktopServices::openPath(QDir(game_root).absolutePath());
    }
}

void MainWindow::closeEvent(QCloseEvent* event)
{
    // Save the window state and geometry.
    APPLICATION->settings()->set(u"MainWindowState"_s, saveState().toBase64());
    APPLICATION->settings()->set(u"MainWindowGeometry"_s,
                                 saveGeometry().toBase64());
    event->accept();
    Q_EMIT isClosing();
}

void MainWindow::changeEvent(QEvent* event)
{
    if (event->type() == QEvent::LanguageChange)
    {
        retranslateUi();
    }
    QMainWindow::changeEvent(event);
}

void MainWindow::instanceActivated(QModelIndex index)
{
    if (!index.isValid())
    {
        return;
    }
    const QString id = index.data(InstanceList::InstanceIDRole).toString();
    const InstancePtr instance = APPLICATION->instances()->getInstanceById(id);
    if (!instance)
    {
        return;
    }

    activateInstance(instance);
}

void MainWindow::on_actionLaunchInstance_triggered()
{
    if (m_selectedInstance && !m_selectedInstance->isRunning())
    {
        APPLICATION->launch(m_selectedInstance);
    }
}

void MainWindow::activateInstance(InstancePtr instance)
{
    APPLICATION->launch(instance);
}

void MainWindow::on_actionLaunchInstanceOffline_triggered()
{
    if (m_selectedInstance)
    {
        APPLICATION->launch(m_selectedInstance, false);
    }
}

void MainWindow::on_actionLaunchInstanceDemo_triggered()
{
    if (m_selectedInstance)
    {
        APPLICATION->launch(m_selectedInstance, false, true);
    }
}

void MainWindow::on_actionKillInstance_triggered()
{
    if (m_selectedInstance && m_selectedInstance->isRunning())
    {
        APPLICATION->kill(m_selectedInstance);
    }
}

void MainWindow::on_actionPauseInstance_triggered()
{
    if (m_selectedInstance && m_selectedInstance->canSuspend() &&
        !m_selectedInstance->isSuspended())
    {
        auto launch_task = m_selectedInstance->getLaunchTask();
        if (launch_task)
        {
            launch_task->suspend();
        }
    }
}

void MainWindow::on_actionResumeInstance_triggered()
{
    if (m_selectedInstance && m_selectedInstance->isSuspended())
    {
        auto launch_task = m_selectedInstance->getLaunchTask();
        if (launch_task)
        {
            launch_task->resume();
        }
    }
}

void MainWindow::instanceChanged(const QModelIndex& current,
                                 const QModelIndex& /*previous*/)
{
    if (m_selectedInstance)
    {
        disconnect(m_selectedInstance.get(),
                   &MinecraftInstance::runningStatusChanged, this,
                   &MainWindow::refreshCurrentInstance);
        disconnect(m_selectedInstance.get(),
                   &MinecraftInstance::suspendStatusChanged, this,
                   &MainWindow::onSuspendStatusChanged);
    }
    if (!current.isValid())
    {
        APPLICATION->settings()->set(u"SelectedInstance"_s, QString());
        selectionBad();
        return;
    }
    const QString id = current.data(InstanceList::InstanceIDRole).toString();
    m_selectedInstance = APPLICATION->instances()->getInstanceById(id);
    if (m_selectedInstance)
    {
        ui->instanceToolBar->setEnabled(true);
        ui->setInstanceActionsEnabled(true);
        const bool can_launch = m_selectedInstance->canLaunch();
        const bool can_demo = can_launch && m_selectedInstance->supportsDemo();

        ui->actionLaunchInstance->setEnabled(can_launch);
        ui->actionLaunchInstanceOffline->setEnabled(can_launch);
        ui->actionLaunchInstanceDemo->setEnabled(can_demo);

        ui->actionKillInstance->setEnabled(m_selectedInstance->isRunning());
        ui->actionPauseInstance->setEnabled(m_selectedInstance->canSuspend() &&
                                            !m_selectedInstance->isSuspended());
        ui->actionPauseInstance->setVisible(!m_selectedInstance->isSuspended());
        ui->actionResumeInstance->setEnabled(m_selectedInstance->isSuspended());
        ui->actionResumeInstance->setVisible(m_selectedInstance->isSuspended());
        ui->actionExportInstance->setEnabled(m_selectedInstance->canExport());
        const bool is_managed = m_selectedInstance->isManagedPack();
        ui->actionUpdateModpack->setVisible(is_managed);
        ui->actionUpdateModpack->setEnabled(is_managed &&
                                            !m_selectedInstance->isRunning());
        ui->actionUpdateInstanceFromFile->setEnabled(
            !m_selectedInstance->isRunning());
        ui->actionDeleteInstance->setEnabled(!m_selectedInstance->isRunning());
        ui->renameButton->setText(m_selectedInstance->name());
        m_statusLeft->setText(m_selectedInstance->getStatusbarDescription());
        updateStatusCenter();
        updateInstanceToolIcon(m_selectedInstance->iconKey());

        updateToolsMenu();

        APPLICATION->settings()->set(u"SelectedInstance"_s,
                                     m_selectedInstance->id());

        connect(m_selectedInstance.get(),
                &MinecraftInstance::runningStatusChanged, this,
                &MainWindow::refreshCurrentInstance);
        connect(m_selectedInstance.get(),
                &MinecraftInstance::suspendStatusChanged, this,
                &MainWindow::onSuspendStatusChanged);
    }
    else
    {
        ui->instanceToolBar->setEnabled(false);
        ui->setInstanceActionsEnabled(false);
        ui->actionLaunchInstance->setEnabled(false);
        ui->actionLaunchInstanceOffline->setEnabled(false);
        ui->actionLaunchInstanceDemo->setEnabled(false);
        ui->actionKillInstance->setEnabled(false);
        ui->actionPauseInstance->setEnabled(false);
        ui->actionPauseInstance->setVisible(true);
        ui->actionResumeInstance->setEnabled(false);
        ui->actionResumeInstance->setVisible(false);
        APPLICATION->settings()->set(u"SelectedInstance"_s, QString());
        selectionBad();
        return;
    }
}

void MainWindow::onSuspendStatusChanged()
{
    refreshCurrentInstance(true);
}

void MainWindow::instanceSelectRequest(QString id)
{
    setSelectedInstanceById(id);
}

void MainWindow::instanceDataChanged(const QModelIndex& first,
                                     const QModelIndex& last)
{
    const auto current = view->selectionModel()->currentIndex();
    const QItemSelection selection(first, last);
    if (selection.contains(current))
    {
        instanceChanged(current, current);
    }
}

void MainWindow::selectionBad()
{
    // start by reseting everything...
    if (m_selectedInstance)
    {
        disconnect(m_selectedInstance.get(),
                   &MinecraftInstance::runningStatusChanged, this,
                   &MainWindow::refreshCurrentInstance);
        disconnect(m_selectedInstance.get(),
                   &MinecraftInstance::suspendStatusChanged, this,
                   &MainWindow::onSuspendStatusChanged);
    }
    m_selectedInstance = nullptr;

    statusBar()->clearMessage();
    ui->instanceToolBar->setEnabled(false);
    ui->setInstanceActionsEnabled(false);
    ui->actionKillInstance->setEnabled(false);
    ui->actionPauseInstance->setEnabled(false);
    ui->actionPauseInstance->setVisible(true);
    ui->actionResumeInstance->setEnabled(false);
    ui->actionResumeInstance->setVisible(false);
    ui->actionUpdateModpack->setEnabled(false);
    ui->actionUpdateModpack->setVisible(false);
    updateToolsMenu();
    ui->renameButton->setText(tr("Rename Instance"));
    updateInstanceToolIcon(u"grass"_s);

    // ...and then see if we can enable the previously selected instance
    setSelectedInstanceById(
        APPLICATION->settings()->get(u"SelectedInstance"_s).toString());
}

void MainWindow::checkInstancePathForProblems()
{
    const QString instance_folder =
        APPLICATION->settings()->get(u"InstanceDir"_s).toString();
    if (FS::checkProblemticPathJava(QDir(instance_folder)))
    {
        QMessageBox warning(this);
        warning.setText(
            tr("Your instance folder contains \'!\' and this is known to cause "
               "Java problems!"));
        warning.setInformativeText(
            tr("You have now two options: <br/>"
               " - change the instance folder in the settings <br/>"
               " - move this installation of %1 to a different folder")
                .arg(BuildConfig.LAUNCHER_NAME));
        warning.setDefaultButton(QMessageBox::Ok);
        warning.exec();
    }
    const QString temp_folder_text =
        tr("This is a problem: <br/>"
           " - The launcher will likely be deleted without warning by the "
           "operating system <br/>"
           " - close the launcher now and extract it to a real location, not a "
           "temporary folder");
    const QString absolute_path = QDir(instance_folder).absolutePath();
    if (absolute_path.contains("Rar$"_L1, Qt::CaseInsensitive))
    {
        QMessageBox warning(this);
        warning.setText(
            tr("Your instance folder contains \'Rar$\' - that means you "
               "haven't extracted the launcher archive!"));
        warning.setInformativeText(temp_folder_text);
        warning.setDefaultButton(QMessageBox::Ok);
        warning.exec();
    }
    else if (absolute_path.startsWith(QDir::tempPath()) ||
             absolute_path.contains("/TempState/"_L1))
    {
        QMessageBox warning(this);
        warning.setText(
            tr("Your instance folder is in a temporary folder: \'%1\'!")
                .arg(QDir::tempPath()));
        warning.setInformativeText(temp_folder_text);
        warning.setDefaultButton(QMessageBox::Ok);
        warning.exec();
    }
}

void MainWindow::updateStatusCenter()
{
    m_statusCenter->setVisible(
        APPLICATION->settings()->get(u"ShowGlobalGameTime"_s).toBool());

    const int64_t time_played = APPLICATION->instances()->getTotalPlayTime();
    if (time_played > 0)
    {
        m_statusCenter->setText(
            tr("Total playtime: %1").arg(Time::prettifyDuration(time_played)));
    }
    else
    {
        m_statusCenter->setText(tr("Total playtime: 0s"));
    }
}

void MainWindow::updateCat()
{
    ui->actionCAT->setVisible(
        APPLICATION->settings()->get(u"ShowCatButton"_s).toBool());
    setCatBackground(APPLICATION->settings()->get(u"TheCat"_s).toBool());
}

void MainWindow::refreshCurrentInstance(bool /*running*/)
{
    const auto current = view->selectionModel()->currentIndex();
    instanceChanged(current, current);
}

#include "moc_MainWindow.cpp"
