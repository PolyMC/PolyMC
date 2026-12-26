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
#include "Exception.h"
#include "MMCZip.h"

#include "net/PasteUpload.h"
#include "ui/MainWindow.h"
#include "ui/InstanceWindow.h"

#include "ui/instanceview/AccessibleInstanceView.h"

#include "ui/pages/BasePageProvider.h"
#include "ui/pages/global/LauncherPage.h"
#include "ui/pages/global/MinecraftPage.h"
#include "ui/pages/global/JavaPage.h"
#include "ui/pages/global/LanguagePage.h"
#include "ui/pages/global/ProxyPage.h"
#include "ui/pages/global/ExternalToolsPage.h"
#include "ui/pages/global/AccountListPage.h"
#include "ui/pages/global/APIPage.h"
#include "ui/pages/global/CustomCommandsPage.h"

#include "ui/themes/ITheme.h"
#include "ui/themes/SystemTheme.h"
#include "ui/themes/DarkTheme.h"
#include "ui/themes/BrightTheme.h"
#include "ui/themes/CustomTheme.h"

#if defined(Q_OS_WIN) && QT_VERSION < QT_VERSION_CHECK(6, 8, 0)
#include "ui/WinDarkmode.h"
#endif

#include "ui/setupwizard/SetupWizard.h"
#include "ui/setupwizard/LanguageWizardPage.h"
#include "ui/setupwizard/JavaWizardPage.h"
#include "ui/setupwizard/PasteWizardPage.h"

#include "ui/dialogs/CustomMessageBox.h"

#include "ui/pagedialog/PageDialog.h"

#include "ApplicationMessage.h"

#include <iostream>
#include <cstdio>
#include <utility>

#include <QAccessible>
#include <QByteArray>
#include <QCommandLineParser>
#include <QDialog>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QFont>
#include <QFontInfo>
#include <QHostInfo>
#include <QLatin1String>
#include <QMessageBox>
#include <QNetworkAccessManager>
#include <QNetworkProxy>
#include <QStandardPaths>
#include <QStringConverter>
#include <QStringList>
#include <QDebug>
#include <QMutex>
#include <QTextStream>
#include <QWindow>
#include <QIcon>

#include "InstanceList.h"
#include "LaunchController.h"

#include <minecraft/auth/AccountList.h>
#include "icons/IconList.h"
#include "net/HttpMetaCache.h"

#include "ui/GuiUtil.h"

#include "java/JavaInstallList.h"

#include "updater/ExternalUpdater.h"
#ifdef Q_OS_MACOS
#include "updater/MacSparkleUpdater.h"
#endif

#include "tools/JProfiler.h"
#include "tools/JVisualVM.h"
#include "tools/MCEditTool.h"

#include "settings/INISettingsObject.h"
#include "settings/Setting.h"
#include "settings/SettingsObject.h"

#include "translations/TranslationsModel.h"
#include "meta/Index.h"

#include <FileSystem.h>
#include <DesktopServices.h>
#include <LocalPeer.h>

using namespace Qt::StringLiterals;

#ifdef Q_OS_LINUX
#include <dlfcn.h>
#include "gamemode_client.h"
#endif

#ifdef Q_OS_MACOS
#include <QApplicationStateChangeEvent>
#include <QEvent>
#endif

#if defined(Q_OS_OPENBSD)
#include <QEvent>
#include <QLayout>
#include <QScreen>
#include <algorithm>
#endif

#if defined Q_OS_WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <stdio.h>
#endif

#define STRINGIFY(x) #x
#define TOSTRING(x) STRINGIFY(x)

namespace
{
QMutex logMutex;
bool logShutdown = false;

void appDebugOutput(QtMsgType type, const QMessageLogContext& context,
                    const QString& msg)
{
    thread_local bool logging = false;
    if (logging)
    {
        return;
    }

    QMutexLocker locker(&logMutex);
    if (logShutdown)
    {
        return;
    }

    const char* levels = "DWCFIS";

    auto* app = APPLICATION;
    qint64 msecstotal = app ? app->timeSinceStart() : 0;
    qint64 seconds = msecstotal / 1000;
    qint64 msecs = msecstotal % 1000;
    char buf[1025] = {0};
    ::snprintf(buf, 1024, "%5lld.%03lld", seconds, msecs);

    QString out;
    if (context.category && strcmp(context.category, "default") != 0)
    {
        out = QStringLiteral("%1 %2 [%3] %4\n")
                  .arg(QString::fromLatin1(buf), QChar::fromLatin1(levels[type]),
                       QString::fromLatin1(context.category), msg);
    }
    else
    {
        out = QStringLiteral("%1 %2 %3\n")
                  .arg(QString::fromLatin1(buf), QChar::fromLatin1(levels[type]),
                       msg);
    }

    logging = true;
    if (app && app->logFile && app->logFile->isOpen())
    {
        app->logFile->write(out.toUtf8());
        app->logFile->flush();
    }
    QTextStream err(stderr);
    err.setEncoding(QStringConverter::System);
    err << out;
    err.flush();
    fflush(stderr);
    logging = false;
}

}  // namespace

Application::Application(int& argc, char** argv) : QApplication(argc, argv)
{
    startTime.start();
    // HACK: QuaZip ctor calls codecForLocale() which ultimately does writes
    // to an unguarded static. QuaZip can be called on multiple workers
    MMCZip::initTextCodecs();

#if defined Q_OS_WIN32
    // attach the parent console
    if (AttachConsole(ATTACH_PARENT_PROCESS))
    {
        // if attach succeeds, reopen and sync all the i/o
        FILE* reopened;
        if (freopen_s(&reopened, "CON", "w", stdout) == 0)
        {
            std::cout.sync_with_stdio();
        }
        if (freopen_s(&reopened, "CON", "w", stderr) == 0)
        {
            std::cerr.sync_with_stdio();
        }
        if (freopen_s(&reopened, "CON", "r", stdin) == 0)
        {
            std::cin.sync_with_stdio();
        }
        auto out = GetStdHandle(STD_OUTPUT_HANDLE);
        DWORD written;
        const char* endline = "\n";
        WriteConsole(out, endline, static_cast<DWORD>(strlen(endline)),
                     &written, NULL);
        consoleAttached = true;
    }
#endif
    setOrganizationName(BuildConfig.LAUNCHER_NAME);
    setOrganizationDomain(BuildConfig.LAUNCHER_DOMAIN);
    setApplicationName(BuildConfig.LAUNCHER_NAME);
    setApplicationDisplayName(
        u"%1 %2"_s.arg(BuildConfig.LAUNCHER_DISPLAYNAME,
                             BuildConfig.printableVersionString()));
    setApplicationVersion(BuildConfig.printableVersionString());
    setDesktopFileName(BuildConfig.LAUNCHER_DESKTOPFILENAME);

    // Don't quit on hiding the last window
    this->setQuitOnLastWindowClosed(false);

    // Commandline parsing
    QCommandLineParser parser;
    parser.setApplicationDescription(BuildConfig.LAUNCHER_NAME);

    parser.addOptions(
        {{{u"d"_s, u"dir"_s},
          u"Use a custom path as application root (use '.' for current "
          "directory)"_s,
          u"directory"_s},
         {{u"l"_s, u"launch"_s},
          u"Launch the specified instance (by instance ID)"_s,
          u"instance"_s},
         {{u"s"_s, u"server"_s},
          u"Join the specified server on launch (only valid in combination with "
          "--launch)"_s,
          u"address"_s},
         {{u"a"_s, u"profile"_s},
          u"Use the account specified by its profile name (only valid in "
          "combination with --launch)"_s,
          u"profile"_s},
         {{u"I"_s, u"import"_s},
          u"Import instance from specified zip (local path or URL)"_s,
          u"file"_s}});
    parser.addHelpOption();
    parser.addVersionOption();

    parser.process(arguments());

    m_instanceIdToLaunch = parser.value(u"launch"_s);
    m_serverToJoin = parser.value(u"server"_s);
    m_profileToUse = parser.value(u"profile"_s);
    m_zipToImport = QUrl::fromUserInput(
        parser.value(u"import"_s), QDir::currentPath(), QUrl::AssumeLocalFile);

    // error if --launch is missing with --server or --profile
    if ((!m_serverToJoin.isEmpty() || !m_profileToUse.isEmpty()) &&
        m_instanceIdToLaunch.isEmpty())
    {
        std::cerr << "--server and --profile can only be used in combination "
                     "with --launch!"
                  << std::endl;
        m_status = Application::Failed;
        return;
    }

    QString origcwdPath = QDir::currentPath();
    QString binPath = applicationDirPath();

    {
        // Root path is used for updates and portable data
#if defined(Q_OS_LINUX) || defined(Q_OS_FREEBSD) || defined(Q_OS_OPENBSD)
        QDir foo(
            FS::pathCombine(binPath, u".."_s));  // typically portable-root or /usr
        m_rootPath = foo.absolutePath();
#elif defined(Q_OS_WIN32)
        m_rootPath = binPath;
#elif defined(Q_OS_MACOS)
        QDir foo(FS::pathCombine(binPath, u"../.."_s));
        m_rootPath = foo.absolutePath();
        // on macOS, touch the root to force Finder to reload the .app metadata
        // (and fix any icon change issues)
        FS::updateTimestamp(m_rootPath);
#endif
    }

    QString adjustedBy;
    QString dataPath;
    // change folder
    QString dirParam = parser.value(u"dir"_s);
    if (!dirParam.isEmpty())
    {
        // the dir param. it makes multimc data path point to whatever the user
        // specified on command line
        adjustedBy = u"Command line"_s;
        dataPath = dirParam;
    }
    else
    {
        QDir foo(FS::pathCombine(
            QStandardPaths::writableLocation(QStandardPaths::AppDataLocation),
            u".."_s));
        dataPath = foo.absolutePath();
        adjustedBy = u"Persistent data path"_s;

#ifdef Q_OS_LINUX
        // TODO: this should be removed in a future version
        // TODO: provide a migration path similar to macOS migration
        QDir bar(FS::pathCombine(QStandardPaths::writableLocation(
                                     QStandardPaths::GenericDataLocation),
                                 u"polymc"_s));
        if (bar.exists())
        {
            dataPath = bar.absolutePath();
            adjustedBy = u"Legacy data path"_s;
        }
#endif

#ifndef Q_OS_MACOS
        if (QFile::exists(FS::pathCombine(m_rootPath, u"portable.txt"_s)))
        {
            dataPath = m_rootPath;
            adjustedBy = u"Portable data path"_s;
        }
#endif
    }

    if (!FS::ensureFolderPathExists(dataPath))
    {
        showFatalErrorMessage(
            u"The launcher data folder could not be created."_s,
            u"The launcher data folder could not be created.\n"
                    "\n"
                    "Make sure you have the right permissions to the launcher "
                    "data folder and any folder needed to access it.\n"
                    "(%1)\n"
                    "\n"
                    "The launcher cannot continue until you fix this problem."_s
                .arg(dataPath));
        return;
    }
    if (!QDir::setCurrent(dataPath))
    {
        showFatalErrorMessage(
            u"The launcher data folder could not be opened."_s,
            u"The launcher data folder could not be opened.\n"
                    "\n"
                    "Make sure you have the right permissions to the launcher "
                    "data folder.\n"
                    "(%1)\n"
                    "\n"
                    "The launcher cannot continue until you fix this problem."_s
                .arg(dataPath));
        return;
    }

    /*
     * Establish the mechanism for communication with an already running PolyMC
     * that uses the same data path. If there is one, tell it what the user
     * actually wanted to do and exit. We want to initialize this before logging
     * to avoid messing with the log of a potential already running copy.
     */
    auto appID = ApplicationId::fromPathAndVersion(
        QDir::currentPath(), BuildConfig.printableVersionString());
    {
        // FIXME: you can run the same binaries with multiple data dirs and they
        // won't clash. This could cause issues for updates.
        m_peerInstance = new LocalPeer(this, appID);
        connect(m_peerInstance, &LocalPeer::messageReceived, this,
                &Application::messageReceived);
        if (m_peerInstance->isClient())
        {
            int timeout = 2000;

            if (m_instanceIdToLaunch.isEmpty())
            {
                ApplicationMessage activate;
                activate.command = u"activate"_s;
                m_peerInstance->sendMessage(activate.serialize(), timeout);

                if (!m_zipToImport.isEmpty())
                {
                    ApplicationMessage import;
                    import.command = u"import"_s;
                    import.args.insert(u"path"_s, m_zipToImport.toString());
                    m_peerInstance->sendMessage(import.serialize(), timeout);
                }
            }
            else
            {
                ApplicationMessage launch;
                launch.command = u"launch"_s;
                launch.args[u"id"_s] = m_instanceIdToLaunch;

                if (!m_serverToJoin.isEmpty())
                {
                    launch.args[u"server"_s] = m_serverToJoin;
                }
                if (!m_profileToUse.isEmpty())
                {
                    launch.args[u"profile"_s] = m_profileToUse;
                }
                m_peerInstance->sendMessage(launch.serialize(), timeout);
            }
            m_status = Application::Succeeded;
            return;
        }
    }

    // init the logger
    {
        static const QString logBase = BuildConfig.LAUNCHER_NAME + u"-%0.log"_s;
        FS::replaceFile(logBase.arg(3), logBase.arg(4));
        FS::replaceFile(logBase.arg(2), logBase.arg(3));
        FS::replaceFile(logBase.arg(1), logBase.arg(2));
        FS::replaceFile(logBase.arg(0), logBase.arg(1));

        logFile = std::unique_ptr<QFile>(new QFile(logBase.arg(0)));
        if (!logFile->open(QIODevice::WriteOnly | QIODevice::Text |
                           QIODevice::Truncate))
        {
            showFatalErrorMessage(
                u"The launcher data folder is not writable!"_s,
                u"The launcher couldn't create a log file - the data folder "
                    "is not writable.\n"
                    "\n"
                    "Make sure you have write permissions to the data folder.\n"
                    "(%1)\n"
                    "\n"
                    "The launcher cannot continue until you fix this problem."_s
                    .arg(dataPath));
            return;
        }
        {
            QMutexLocker locker(&logMutex);
            logShutdown = false;
        }
        qInstallMessageHandler(appDebugOutput);
        qCDebug(lcLauncher) << "<> Log initialized.";
    }

    {
        qCDebug(lcLauncher) << BuildConfig.LAUNCHER_DISPLAYNAME << ", (c) 2013-2021 "
                 << BuildConfig.LAUNCHER_COPYRIGHT;
        qCDebug(lcLauncher) << "Version                    : "
                 << BuildConfig.printableVersionString();
        qCDebug(lcLauncher) << "Git commit                 : " << BuildConfig.GIT_COMMIT;
        qCDebug(lcLauncher) << "Git refspec                : " << BuildConfig.GIT_REFSPEC;
        if (adjustedBy.size())
        {
            qCDebug(lcLauncher) << "Work dir before adjustment : " << origcwdPath;
            qCDebug(lcLauncher) << "Work dir after adjustment  : " << QDir::currentPath();
            qCDebug(lcLauncher) << "Adjusted by                : " << adjustedBy;
        }
        else
        {
            qCDebug(lcLauncher) << "Work dir                   : " << QDir::currentPath();
        }
        qCDebug(lcLauncher) << "Binary path                : " << binPath;
        qCDebug(lcLauncher) << "Application root path      : " << m_rootPath;
        if (!m_instanceIdToLaunch.isEmpty())
        {
            qCDebug(lcLauncher) << "ID of instance to launch   : " << m_instanceIdToLaunch;
        }
        if (!m_serverToJoin.isEmpty())
        {
            qCDebug(lcLauncher) << "Address of server to join  :" << m_serverToJoin;
        }
        qCDebug(lcLauncher) << "<> Paths set.";
    }

    // Initialize application settings
    {
        m_settings.reset(
            new INISettingsObject(BuildConfig.LAUNCHER_CONFIGFILE, this));
        // Updates
        // Multiple channels are separated by spaces
        m_settings->registerSetting(u"UpdateChannel"_s,
                                    BuildConfig.VERSION_CHANNEL);

        // Theming
        m_settings->registerSetting(u"IconTheme"_s, u"pe_colored"_s);
        m_settings->registerSetting(u"ApplicationTheme"_s, u"system"_s);

        // Remembered state
        m_settings->registerSetting(u"LastUsedGroupForNewInstance"_s, QString());

        m_settings->registerSetting(u"MenuBarInsteadOfToolBar"_s, false);

        QString defaultMonospace;
        int defaultSize = 11;
#ifdef Q_OS_WIN32
        defaultMonospace = u"Courier"_s;
        defaultSize = 10;
#elif defined(Q_OS_MACOS)
        defaultMonospace = u"Menlo"_s;
#else
        defaultMonospace = u"Monospace"_s;
#endif

        // resolve the font so the default actually matches
        QFont consoleFont;
        consoleFont.setFamily(defaultMonospace);
        consoleFont.setStyleHint(QFont::Monospace);
        consoleFont.setFixedPitch(true);
        QFontInfo consoleFontInfo(consoleFont);
        QString resolvedDefaultMonospace = consoleFontInfo.family();
        QFont resolvedFont(resolvedDefaultMonospace);
        qCDebug(lcLauncher) << "Detected default console font:" << resolvedDefaultMonospace
                 << ", substitutions:"
                 << resolvedFont.substitutions().join(u',');

        m_settings->registerSetting(u"ConsoleFont"_s, resolvedDefaultMonospace);
        m_settings->registerSetting(u"ConsoleFontSize"_s, defaultSize);
        m_settings->registerSetting(u"ConsoleMaxLines"_s, 100000);
        m_settings->registerSetting(u"ConsoleOverflowStop"_s, true);

        // Folders
        m_settings->registerSetting(u"InstanceDir"_s, u"instances"_s);
        m_settings->registerSetting({u"CentralModsDir"_s, u"ModsDir"_s}, u"mods"_s);
        m_settings->registerSetting(u"IconsDir"_s, u"icons"_s);

        // Editors
        m_settings->registerSetting(u"JsonEditor"_s, QString());

        // Language
        m_settings->registerSetting(u"Language"_s, QString());

        // Console
        m_settings->registerSetting(u"ShowConsole"_s, false);
        m_settings->registerSetting(u"AutoCloseConsole"_s, false);
        m_settings->registerSetting(u"ShowConsoleOnError"_s, true);
        m_settings->registerSetting(u"LogPrePostOutput"_s, true);

        // Window Size
        m_settings->registerSetting({u"LaunchMaximized"_s, u"MCWindowMaximize"_s},
                                    false);
        m_settings->registerSetting({u"MinecraftWinWidth"_s, u"MCWindowWidth"_s},
                                    854);
        m_settings->registerSetting({u"MinecraftWinHeight"_s, u"MCWindowHeight"_s},
                                    480);

        // Proxy Settings
        m_settings->registerSetting(u"ProxyType"_s, u"None"_s);
        m_settings->registerSetting({u"ProxyAddr"_s, u"ProxyHostName"_s},
                                    u"127.0.0.1"_s);
        m_settings->registerSetting(u"ProxyPort"_s, 8080);
        m_settings->registerSetting({u"ProxyUser"_s, u"ProxyUsername"_s}, u""_s);
        m_settings->registerSetting({u"ProxyPass"_s, u"ProxyPassword"_s}, u""_s);

        // Memory
        m_settings->registerSetting({u"MinMemAlloc"_s, u"MinMemoryAlloc"_s}, 512);
        m_settings->registerSetting({u"MaxMemAlloc"_s, u"MaxMemoryAlloc"_s}, 4096);
        m_settings->registerSetting(u"PermGen"_s, 128);

        // Java Settings
        m_settings->registerSetting(u"JavaPath"_s, u""_s);
        m_settings->registerSetting(u"JavaTimestamp"_s, 0);
        m_settings->registerSetting(u"JavaArchitecture"_s, u""_s);
        m_settings->registerSetting(u"JavaRealArchitecture"_s, u""_s);
        m_settings->registerSetting(u"JavaVersion"_s, u""_s);
        m_settings->registerSetting(u"JavaVendor"_s, u""_s);
        m_settings->registerSetting(u"LastHostname"_s, u""_s);
        m_settings->registerSetting(u"JvmArgs"_s, u""_s);
        m_settings->registerSetting(u"IgnoreJavaCompatibility"_s, false);
        m_settings->registerSetting(u"IgnoreJavaSecWarn"_s, false);
        m_settings->registerSetting(u"IgnoreJavaWizard"_s, false);
        m_settings->registerSetting(u"IgnoreJavaSymlinks"_s, false);
        // Launcher-managed Java: pick a fitting runtime per instance and
        // download it if missing
        m_settings->registerSetting(u"AutomaticJava"_s, true);
        m_settings->registerSetting(u"AutomaticJavaProvider"_s, u"mojang"_s);

        // Native library workarounds
        m_settings->registerSetting(u"UseNativeOpenAL"_s, false);
        m_settings->registerSetting(u"UseNativeGLFW"_s, false);

        // Peformance related options
        m_settings->registerSetting(u"EnableFeralGamemode"_s, false);
        m_settings->registerSetting(u"EnableMangoHud"_s, false);
        m_settings->registerSetting(u"UseDiscreteGpu"_s, false);

        // Game time
        m_settings->registerSetting(u"ShowGameTime"_s, true);
        m_settings->registerSetting(u"ShowGlobalGameTime"_s, true);
        m_settings->registerSetting(u"RecordGameTime"_s, true);

        // Alternative Yggdrasil agent
        m_settings->registerSetting(u"UseLoki"_s, false);

        // Minecraft launch method
        m_settings->registerSetting(u"MCLaunchMethod"_s, u"LauncherPart"_s);

        // Minecraft mods
        m_settings->registerSetting(u"ModMetadataDisabled"_s, false);
        m_settings->registerSetting(u"DefaultModPlatform"_s, u"modrinth"_s);
        m_settings->registerSetting(u"IgnoreNonModrinthDownloadsWarning"_s, false);
        // Modrinth-compatible sites next to official Modrinth, as JSON
        m_settings->registerSetting(u"ModrinthSources"_s, u"[]"_s);
        // Sent to official Modrinth's API, like the tokens of other sources
        m_settings->registerSetting(u"ModrinthToken"_s, u""_s);

        // Minecraft offline player name
        m_settings->registerSetting(u"LastOfflinePlayerName"_s, u""_s);

        // Wrapper command for launch
        m_settings->registerSetting(u"WrapperCommand"_s, u""_s);

        // Custom Commands
        m_settings->registerSetting({u"PreLaunchCommand"_s, u"PreLaunchCmd"_s}, u""_s);
        m_settings->registerSetting({u"PostExitCommand"_s, u"PostExitCmd"_s}, u""_s);

        // The cat
        m_settings->registerSetting(u"TheCat"_s, false);
        m_settings->registerSetting(u"ShowCatButton"_s, true);
        m_settings->registerSetting(u"CatStyle"_s, u"BackgroundCat"_s);
        m_settings->registerSetting(u"CatPosition"_s, u"top right"_s);

        m_settings->registerSetting(u"InstSortMode"_s, u"Name"_s);
        m_settings->registerSetting(u"SelectedInstance"_s, QString());

        // Window state and geometry
        m_settings->registerSetting(u"MainWindowState"_s, u""_s);
        m_settings->registerSetting(u"MainWindowGeometry"_s, u""_s);

        m_settings->registerSetting(u"ConsoleWindowState"_s, u""_s);
        m_settings->registerSetting(u"ConsoleWindowGeometry"_s, u""_s);

        m_settings->registerSetting(u"SettingsGeometry"_s, u""_s);

        m_settings->registerSetting(u"PagedGeometry"_s, u""_s);

        m_settings->registerSetting(u"NewInstanceGeometry"_s, u""_s);

        m_settings->registerSetting(u"ModDownloadGeometry"_s, u""_s);

        // HACK: This code feels so stupid is there a less stupid way of doing
        // this?
        {
            m_settings->registerSetting(u"PastebinURL"_s, u""_s);
            m_settings->registerSetting(u"PastebinType"_s,
                                        PasteUpload::PasteType::Mclogs);
            m_settings->registerSetting(u"PastebinCustomAPIBase"_s, u""_s);

            QString pastebinURL = m_settings->get(u"PastebinURL"_s).toString();

            bool userHadDefaultPastebin = pastebinURL == "https://0x0.st"_L1;
            if (!pastebinURL.isEmpty() && !userHadDefaultPastebin)
            {
                m_settings->set(u"PastebinType"_s,
                                PasteUpload::PasteType::NullPointer);
                m_settings->set(u"PastebinCustomAPIBase"_s, pastebinURL);
                m_settings->reset(u"PastebinURL"_s);
            }

            bool ok;
            int pasteType = m_settings->get(u"PastebinType"_s).toInt(&ok);
            // If PastebinType is invalid then reset the related settings.
            if (!ok || !(PasteUpload::PasteType::First <= pasteType &&
                         pasteType <= PasteUpload::PasteType::Last))
            {
                m_settings->reset(u"PastebinType"_s);
                m_settings->reset(u"PastebinCustomAPIBase"_s);
            }
        }
        // meta URL
        m_settings->registerSetting(u"MetaURLOverride"_s, u""_s);
        // assets server, named like Prism Launcher's setting
        m_settings->registerSetting(u"ResourceURLOverride"_s, u""_s);

        m_settings->registerSetting(u"CloseAfterLaunch"_s, false);
        m_settings->registerSetting(u"QuitAfterGameStop"_s, false);

        // Custom Microsoft Authentication Client ID
        m_settings->registerSetting(u"MSAClientIDOverride"_s, u""_s);

        // Custom Flame API Key
        {
            m_settings->registerSetting(u"CFKeyOverride"_s, u""_s);
            m_settings->registerSetting(u"FlameKeyOverride"_s, u""_s);

            QString flameKey = m_settings->get(u"CFKeyOverride"_s).toString();

            if (!flameKey.isEmpty())
            {
                m_settings->set(u"FlameKeyOverride"_s, flameKey);
            }
            m_settings->reset(u"CFKeyOverride"_s);
        }
        m_settings->registerSetting(u"FlameKeyShouldBeFetchedOnStartup"_s, true);
        m_settings->registerSetting(u"UserAgentOverride"_s, u""_s);

        // Init page provider
        {
            m_globalSettingsProvider =
                std::make_unique<GenericPageProvider>(tr("Settings"));
            m_globalSettingsProvider->addPage<LauncherPage>();
            m_globalSettingsProvider->addPage<MinecraftPage>();
            m_globalSettingsProvider->addPage<JavaPage>();
            m_globalSettingsProvider->addPage<LanguagePage>();
            m_globalSettingsProvider->addPage<CustomCommandsPage>();
            m_globalSettingsProvider->addPage<ProxyPage>();
            m_globalSettingsProvider->addPage<ExternalToolsPage>();
            m_globalSettingsProvider->addPage<AccountListPage>();
            m_globalSettingsProvider->addPage<APIPage>();
        }
        qCDebug(lcLauncher) << "<> Settings loaded.";
    }

#ifndef QT_NO_ACCESSIBILITY
    QAccessible::installFactory(groupViewAccessibleFactory);
#endif /* !QT_NO_ACCESSIBILITY */

    // initialize network access and proxy setup
    {
        m_network = std::make_unique<QNetworkAccessManager>();

        QString proxyTypeStr = settings()->get(u"ProxyType"_s).toString();
        QString addr = settings()->get(u"ProxyAddr"_s).toString();
        quint16 port = settings()->get(u"ProxyPort"_s).value<quint16>();
        QString user = settings()->get(u"ProxyUser"_s).toString();
        QString pass = settings()->get(u"ProxyPass"_s).toString();
        updateProxySettings(proxyTypeStr, addr, port, user, pass);
        qCDebug(lcLauncher) << "<> Network done.";
    }

    // load translations
    {
        m_translations.reset(new TranslationsModel(u"translations"_s));
        auto bcp47Name = m_settings->get(u"Language"_s).toString();
        m_translations->selectLanguage(bcp47Name, true);
        qCDebug(lcLauncher) << "Your language is" << bcp47Name;
        qCDebug(lcLauncher) << "<> Translations loaded.";
    }

    // initialize the updater
#ifdef Q_OS_MACOS
    if (BuildConfig.UPDATER_ENABLED)
    {
        m_updater = std::make_unique<MacSparkleUpdater>();
        qCDebug(lcLauncher) << "<> Updater started.";
    }
#endif

    // Instance icons
    {
        auto setting = APPLICATION->settings()->getSetting(u"IconsDir"_s);
        QStringList instFolders = {u":/icons/multimc/32x32/instances/"_s,
                                   u":/icons/multimc/50x50/instances/"_s,
                                   u":/icons/multimc/128x128/instances/"_s,
                                   u":/icons/multimc/scalable/instances/"_s};
        m_icons.reset(new IconList(instFolders, setting->get().toString()));
        connect(setting.get(), &Setting::SettingChanged, this,
                &Application::onIconsDirChanged);
        qCDebug(lcLauncher) << "<> Instance icons intialized.";
    }

    // Icon themes
    {
        // TODO: icon themes and instance icons do not mesh well together.
        // Rearrange and fix discrepancies! set icon theme search path!
        auto searchPaths = QIcon::themeSearchPaths();
        searchPaths.append(u"iconthemes"_s);
        QIcon::setThemeSearchPaths(searchPaths);
        qCDebug(lcLauncher) << "<> Icon themes initialized.";
    }

    // Initialize widget themes
    {
        auto darkTheme = new DarkTheme();
        insertTheme(new SystemTheme());
        insertTheme(darkTheme);
        insertTheme(new BrightTheme());
        insertTheme(new CustomTheme(darkTheme, u"custom"_s));
        qCDebug(lcLauncher) << "<> Widget themes initialized.";
    }

    // initialize and load all instances
    {
        auto InstDirSetting = m_settings->getSetting(u"InstanceDir"_s);
        // instance path: check for problems with '!' in instance path and warn
        // the user in the log and remember that we have to show him a dialog
        // when the gui starts (if it does so)
        QString instDir = InstDirSetting->get().toString();
        qCDebug(lcLauncher) << "Instance path              : " << instDir;
        if (FS::checkProblemticPathJava(QDir(instDir)))
        {
            qCWarning(lcLauncher) << "Your instance path contains \'!\' and this is known "
                          "to cause java problems!";
        }
        m_instances =
            std::make_unique<InstanceList>(m_settings, instDir, nullptr);
        connect(InstDirSetting.get(), &Setting::SettingChanged,
                m_instances.get(), &InstanceList::on_InstFolderChanged);
        qCDebug(lcLauncher) << "Loading Instances...";
        m_instances->loadList();
        qCDebug(lcLauncher) << "<> Instances loaded.";
    }

    // and accounts
    {
        m_accounts = std::make_unique<AccountList>(nullptr);
        qCDebug(lcLauncher) << "Loading accounts...";
        m_accounts->setListFilePath(u"accounts.json"_s, true);
        m_accounts->loadList();
        m_accounts->fillQueue();
        qCDebug(lcLauncher) << "<> Accounts loaded.";
    }

    // init the http meta cache
    {
        m_metacache.reset(new HttpMetaCache(u"metacache"_s));
        m_metacache->addBase(u"asset_indexes"_s,
                             QDir(u"assets/indexes"_s).absolutePath());
        m_metacache->addBase(u"asset_objects"_s,
                             QDir(u"assets/objects"_s).absolutePath());
        m_metacache->addBase(u"versions"_s, QDir(u"versions"_s).absolutePath());
        m_metacache->addBase(u"libraries"_s, QDir(u"libraries"_s).absolutePath());
        m_metacache->addBase(u"minecraftforge"_s,
                             QDir(u"mods/minecraftforge"_s).absolutePath());
        m_metacache->addBase(u"fmllibs"_s,
                             QDir(u"mods/minecraftforge/libs"_s).absolutePath());
        m_metacache->addBase(u"liteloader"_s,
                             QDir(u"mods/liteloader"_s).absolutePath());
        m_metacache->addBase(u"general"_s, QDir(u"cache"_s).absolutePath());
        m_metacache->addBase(u"ATLauncherPacks"_s,
                             QDir(u"cache/ATLauncherPacks"_s).absolutePath());
        m_metacache->addBase(u"FTBPacks"_s, QDir(u"cache/FTBPacks"_s).absolutePath());
        m_metacache->addBase(u"TechnicPacks"_s,
                             QDir(u"cache/TechnicPacks"_s).absolutePath());
        m_metacache->addBase(u"FlamePacks"_s,
                             QDir(u"cache/FlamePacks"_s).absolutePath());
        m_metacache->addBase(u"FlameMods"_s,
                             QDir(u"cache/FlameMods"_s).absolutePath());
        m_metacache->addBase(u"ModrinthPacks"_s,
                             QDir(u"cache/ModrinthPacks"_s).absolutePath());
        m_metacache->addBase(u"root"_s, QDir::currentPath());
        m_metacache->addBase(u"translations"_s,
                             QDir(u"translations"_s).absolutePath());
        m_metacache->addBase(u"icons"_s, QDir(u"cache/icons"_s).absolutePath());
        m_metacache->addBase(u"meta"_s, QDir(u"meta"_s).absolutePath());
        m_metacache->addBase(u"authlibinjector"_s,
                             QDir(u"cache/authlibinjector"_s).absolutePath());
        m_metacache->addBase(u"loki"_s, QDir(u"cache/loki"_s).absolutePath());
        m_metacache->addBase(u"images"_s, QDir(u"cache/images"_s).absolutePath());
        m_metacache->Load();
        qCDebug(lcLauncher) << "<> Cache initialized.";
    }

    // now we have network, download translation updates
    m_translations->downloadIndex();

    // FIXME: what to do with these?
    m_profilers.emplace(u"jprofiler"_s, std::make_unique<JProfilerFactory>());
    m_profilers.emplace(u"jvisualvm"_s, std::make_unique<JVisualVMFactory>());
    for (const auto& entry : m_profilers)
    {
        entry.second->registerSettings(m_settings);
    }

    // Create the MCEdit thing... why is this here?
    {
        m_mcedit.reset(new MCEditTool(m_settings));
    }

#ifdef Q_OS_MACOS
    connect(this, &Application::clickedOnDock, this,
            &Application::showMainWindow);
#endif

    connect(this, &Application::aboutToQuit, this, &Application::onAboutToQuit);

    {
        setIconTheme(settings()->get(u"IconTheme"_s).toString());
        qCDebug(lcLauncher) << "<> Icon theme set.";
        setApplicationTheme(settings()->get(u"ApplicationTheme"_s).toString(),
                            true);
        qCDebug(lcLauncher) << "<> Application theme set.";
    }

    updateCapabilities();

    if (createSetupWizard())
    {
        return;
    }

    performMainStartupAction();
}

void Application::onIconsDirChanged(const Setting&, const QVariant& value)
{
    m_icons->directoryChanged(value.toString());
}

void Application::insertTheme(ITheme* theme)
{
    m_themes.insert(
        std::make_pair(theme->id(), std::unique_ptr<ITheme>(theme)));
}

void Application::onAboutToQuit()
{
    // save any remaining instance state
    m_instances->saveNow();
    m_metacache->SaveNow();
    {
        QMutexLocker locker(&logMutex);
        logFile->flush();
        logFile->close();
    }
}

bool Application::isJavaSetupRequired()
{
    bool ignoreJavaWizard = m_settings->get(u"IgnoreJavaWizard"_s).toBool();
    if (ignoreJavaWizard)
    {
        return false;
    }
    // the launcher downloads Java on its own, nothing to set up
    if (m_settings->get(u"AutomaticJava"_s).toBool())
    {
        return false;
    }
    QString currentHostName = QHostInfo::localHostName();
    QString oldHostName = settings()->get(u"LastHostname"_s).toString();
    if (currentHostName != oldHostName)
    {
        settings()->set(u"LastHostname"_s, currentHostName);
        return true;
    }
    QString currentJavaPath = settings()->get(u"JavaPath"_s).toString();
    QString actualPath = FS::resolveExecutable(currentJavaPath);
    if (actualPath.isNull())
    {
        return true;
    }
    return false;
}

bool Application::isLanguageSetupRequired()
{
    if (settings()->get(u"Language"_s).toString().isEmpty())
    {
        return true;
    }
    return false;
}

bool Application::createSetupWizard()
{
    bool javaRequired = isJavaSetupRequired();
    bool languageRequired = isLanguageSetupRequired();
    bool pasteInterventionRequired = settings()->get(u"PastebinURL"_s) != ""_L1;
    bool wizardRequired =
        javaRequired || languageRequired || pasteInterventionRequired;

    if (wizardRequired)
    {
        m_setupWizard = new SetupWizard(nullptr);
        if (languageRequired)
        {
            m_setupWizard->addPage(new LanguageWizardPage(m_setupWizard));
        }

        if (javaRequired)
        {
            m_setupWizard->addPage(new JavaWizardPage(m_setupWizard));
        }

        if (pasteInterventionRequired)
        {
            m_setupWizard->addPage(new PasteWizardPage(m_setupWizard));
        }
        connect(m_setupWizard, &QDialog::finished, this,
                &Application::setupWizardFinished);
        m_setupWizard->show();
        return true;
    }
    return false;
}

bool Application::event(QEvent* event)
{
#ifdef Q_OS_MACOS
    if (event->type() == QEvent::ApplicationStateChange)
    {
        auto ev = static_cast<QApplicationStateChangeEvent*>(event);

        if (m_prevAppState == Qt::ApplicationActive &&
            ev->applicationState() == Qt::ApplicationActive)
        {
            Q_EMIT clickedOnDock();
        }
        m_prevAppState = ev->applicationState();
    }
#endif
    return QApplication::event(event);
}

#if defined(Q_OS_OPENBSD)
// OpenBSD in principle has no reason why it cannot work,
// however Qt bugs like these are why I do not want to
// maintain it. You are better off modifying and compiling
// your own Qt version and removing hacks like this. 
// This is not the only hack necessary, there are a few left
// required to have a good experience. December 26th, 2026
bool Application::notify(QObject* receiver, QEvent* event)
{
    const bool result = QApplication::notify(receiver, event);
    if (!event)
    {
        return result;
    }

    const QEvent::Type type = event->type();
    if (type != QEvent::Show && type != QEvent::LayoutRequest)
    {
        return result;
    }

    auto* box = qobject_cast<QMessageBox*>(receiver);
    if (!box || (box->maximumWidth() > 0 && box->width() > 0))
    {
        return result;
    }

    thread_local bool fixing = false;
    if (fixing)
    {
        return result;
    }
    fixing = true;

    // Work around Qt6 QMessageBoxPrivate::updateSize() clamping width to 0
    // when XCB reports an empty availableGeometry() on OpenBSD WMs, which sets
    // Qt::WA_OutsideWSRange and leaves QDialog::exec() deadlocked unmapped.
    const QRect screen_geom =
        box->screen() ? box->screen()->geometry() : QRect();
    const int fallback_w = screen_geom.width() > 0
                               ? std::clamp(screen_geom.width() / 2, 320, 500)
                               : 500;
    int fallback_h = box->height();
    if (QLayout* lay = box->layout())
    {
        lay->activate();
        fallback_h = lay->hasHeightForWidth()
                         ? lay->totalHeightForWidth(fallback_w)
                         : lay->totalMinimumSize().height();
    }
    if (fallback_h <= 0)
    {
        fallback_h = std::max(box->sizeHint().height(), 160);
    }

    if (type == QEvent::Show && screen_geom.isValid() &&
        box->pos() == QPoint(0, 0))
    {
        const QPoint center = screen_geom.center();
        box->move(std::max(screen_geom.x(), center.x() - fallback_w / 2),
                  std::max(screen_geom.y(), center.y() - fallback_h / 2));
    }
    box->setFixedSize(fallback_w, fallback_h);
    QCoreApplication::removePostedEvents(box, QEvent::LayoutRequest);

    fixing = false;
    return result;
}
#endif

void Application::setupWizardFinished(int status)
{
    qCDebug(lcLauncher) << "Wizard result =" << status;
    m_setupWizard->deleteLater();
    m_setupWizard = nullptr;
    performMainStartupAction();
}

void Application::performMainStartupAction()
{
    m_status = Application::Initialized;

    do
    {
        if (m_instanceIdToLaunch.isEmpty())
        {
            break;
        }
        auto inst = instances()->getInstanceById(m_instanceIdToLaunch);
        if (!inst)
        {
            break;
        }
        MinecraftServerTargetPtr serverToJoin = nullptr;
        MinecraftAccountPtr accountToUse = nullptr;

        qCDebug(lcLauncher) << "<> Instance" << m_instanceIdToLaunch << "launching";
        if (!m_serverToJoin.isEmpty())
        {
            // FIXME: validate the server string
            serverToJoin.reset(new MinecraftServerTarget(
                MinecraftServerTarget::parse(m_serverToJoin)));
            qCDebug(lcLauncher) << "   Launching with server" << m_serverToJoin;
        }

        if (!m_profileToUse.isEmpty())
        {
            accountToUse = accounts()->getAccountByProfileName(m_profileToUse);
            if (!accountToUse)
            {
                qCWarning(lcLauncher) << "   No account found for profile"
                           << m_profileToUse << ", not launching";
                break;
            }
            qCDebug(lcLauncher) << "   Launching with account" << m_profileToUse;
        }

        launch(inst, true, false, nullptr, serverToJoin, accountToUse);
        return;
    } while (0);

    do
    {
        bool shouldFetch =
            m_settings->get(u"FlameKeyShouldBeFetchedOnStartup"_s).toBool();
        if (BuildConfig.FLAME_API_KEY_API_URL.isEmpty() || !shouldFetch ||
            (capabilities() & Capability::SupportsFlame))
        {
            break;
        }
        auto response = QMessageBox::question(
            nullptr, tr("Curseforge Core API Key"),
            tr("Should PolyMC try to fetch the Official Curseforge "
               "Launcher's API Key? "
               "Using this key technically breaks Curseforge's Terms of "
               "Service, but this distribution of PolyMC "
               "does not come with a Curseforge API key by default, so "
               "without this key or another valid API key, "
               "which you can always change in the settings, you won't be "
               "able to download Curseforge modpacks."),
            QMessageBox::Yes | QMessageBox::No);
        if (response != QMessageBox::Yes)
        {
            break;
        }
        QString apiKey = GuiUtil::fetchFlameKey();
        if (apiKey.isEmpty())
        {
            break;
        }
        m_settings->set(u"FlameKeyOverride"_s, apiKey);
        updateCapabilities();
    } while (0);
    m_settings->set(u"FlameKeyShouldBeFetchedOnStartup"_s, false);

    if (!m_mainWindow)
    {
        // normal main window
        showMainWindow();
        qCDebug(lcLauncher) << "<> Main window shown.";
    }
    if (!m_zipToImport.isEmpty())
    {
        qCDebug(lcLauncher) << "<> Importing instance from zip:" << m_zipToImport;
        m_mainWindow->droppedURLs({m_zipToImport});
    }
}

void Application::showFatalErrorMessage(const QString& title,
                                        const QString& content)
{
    m_status = Application::Failed;
    auto dialog = CustomMessageBox::selectable(nullptr, title, content,
                                               QMessageBox::Critical);
    dialog->exec();
}

Application::~Application()
{
    delete m_mainWindow;
    m_mainWindow = nullptr;
    m_instanceExtras.clear();

    m_instances.reset();
    m_accounts.reset();
    m_metadataIndex.reset();
    m_javalist.reset();
    m_translations.reset();
    m_icons.reset();
    m_metacache.reset();
    m_globalSettingsProvider.reset();
    m_profilers.clear();
    m_themes.clear();
    m_updater.reset();
    m_mcedit.reset();
    m_network.reset();
    m_settings.reset();

    // Shut down logger by setting the logger function to nothing
    qInstallMessageHandler(nullptr);
    {
        QMutexLocker locker(&logMutex);
        logShutdown = true;
        if (logFile)
        {
            logFile->flush();
            logFile->close();
            logFile.reset();
        }
    }

#if defined Q_OS_WIN32
    // Detach from Windows console
    if (consoleAttached)
    {
        fclose(stdout);
        fclose(stdin);
        fclose(stderr);
        FreeConsole();
    }
#endif
}

void Application::messageReceived(const QByteArray& message)
{
    if (status() != Initialized)
    {
        qCDebug(lcLauncher) << "Received message" << message
                 << "while still initializing. It will be ignored.";
        return;
    }

    ApplicationMessage received;
    try
    {
        received.parse(message);
    }
    catch (const Exception& e)
    {
        qCWarning(lcLauncher) << "Received an invalid message:" << e.cause();
        return;
    }

    auto& command = received.command;

    if (command == "activate"_L1)
    {
        showMainWindow();
    }
    else if (command == "import"_L1)
    {
        QString path = received.args[u"path"_s];
        if (path.isEmpty())
        {
            qCWarning(lcLauncher) << "Received" << command
                       << "message without a zip path/URL.";
            return;
        }
        showMainWindow()->droppedURLs({QUrl(path)});
    }
    else if (command == "launch"_L1)
    {
        QString id = received.args[u"id"_s];
        QString server = received.args[u"server"_s];
        QString profile = received.args[u"profile"_s];

        InstancePtr instance;
        if (!id.isEmpty())
        {
            instance = instances()->getInstanceById(id);
            if (!instance)
            {
                qCWarning(lcLauncher) << "Launch command requires an valid instance ID. "
                           << id << "resolves to nothing.";
                return;
            }
        }
        else
        {
            qCWarning(lcLauncher) << "Launch command called without an instance ID...";
            return;
        }

        MinecraftServerTargetPtr serverObject = nullptr;
        if (!server.isEmpty())
        {
            serverObject = std::make_shared<MinecraftServerTarget>(
                MinecraftServerTarget::parse(server));
        }

        MinecraftAccountPtr accountObject;
        if (!profile.isEmpty())
        {
            accountObject = accounts()->getAccountByProfileName(profile);
            if (!accountObject)
            {
                qCWarning(lcLauncher) << "Launch command requires the specified profile "
                              "to be valid. "
                           << profile << "does not resolve to any account.";
                return;
            }
        }

        launch(instance, true, false, nullptr, serverObject, accountObject);
    }
    else
    {
        qCWarning(lcLauncher) << "Received invalid message" << message;
    }
}

TranslationsModel* Application::translations()
{
    return m_translations.get();
}

JavaInstallList* Application::javalist()
{
    if (!m_javalist)
    {
        m_javalist = std::make_unique<JavaInstallList>();
    }
    return m_javalist.get();
}

BaseProfilerFactory* Application::profiler(const QString& id) const
{
    auto it = m_profilers.find(id);
    return it != m_profilers.end() ? it->second.get() : nullptr;
}

std::vector<ITheme*> Application::getValidApplicationThemes()
{
    std::vector<ITheme*> ret;
    auto iter = m_themes.cbegin();
    while (iter != m_themes.cend())
    {
        ret.push_back((*iter).second.get());
        iter++;
    }
    return ret;
}

bool Application::isFlatpak()
{
#ifdef Q_OS_LINUX
    return QFile::exists(u"/.flatpak-info"_s);
#else
    return false;
#endif
}

void Application::setApplicationTheme(const QString& name, bool initial)
{
    auto themeIter = m_themes.find(name);
    if (themeIter != m_themes.end())
    {
        auto& theme = (*themeIter).second;
        theme->apply(initial);
#if defined(Q_OS_WIN) && QT_VERSION < QT_VERSION_CHECK(6, 8, 0)
        if (m_mainWindow)
        {
            WinDarkmode::setWindowDarkModeEnabled(
                (HWND)m_mainWindow->winId(),
                theme->themeColorScheme() == Qt::ColorScheme::Dark);
        }
#endif
    }
    else
    {
        qCWarning(lcLauncher) << "Tried to set invalid theme:" << name;
    }
}

void Application::setIconTheme(const QString& name)
{
    QIcon::setThemeName(name);
}

QIcon Application::getThemedIcon(const QString& name)
{
    if (name == "logo"_L1)
    {
        return QIcon(u":/org.polymc.PolyMC.svg"_s);
    }
    return QIcon::fromTheme(name);
}

bool Application::openJsonEditor(const QString& filename)
{
    const QString file = QDir::current().absoluteFilePath(filename);
    if (m_settings->get(u"JsonEditor"_s).toString().isEmpty())
    {
        return DesktopServices::openUrl(QUrl::fromLocalFile(file));
    }
    else
    {
        // return
        // DesktopServices::openFile(m_settings->get("JsonEditor").toString(),
        // file);
        return DesktopServices::run(m_settings->get(u"JsonEditor"_s).toString(),
                                    {file});
    }
}

bool Application::launch(InstancePtr instance, bool online, bool demo,
                         BaseProfilerFactory* profiler,
                         MinecraftServerTargetPtr serverToJoin,
                         MinecraftAccountPtr accountToUse)
{
    if (instance->canLaunch())
    {
        auto& extras = m_instanceExtras[instance->id()];
        if (extras.controller)
        {
            qCDebug(lcLauncher) << "Instance" << instance->id()
                     << "is already being launched";
            return false;
        }
        auto& window = extras.window;
        if (window)
        {
            if (!window->saveAll())
            {
                return false;
            }
        }
        auto& controller = extras.controller;
        controller.reset(new LaunchController());
        controller->setInstance(instance);
        controller->setOnline(online);
        controller->setDemo(demo);
        controller->setProfiler(profiler);
        controller->setServerToJoin(serverToJoin);
        controller->setAccountToUse(accountToUse);
        if (window)
        {
            controller->setParentWidget(window);
        }
        else if (m_mainWindow && m_mainWindow->isVisible())
        {
            controller->setParentWidget(m_mainWindow);
        }
        connect(controller.get(), &LaunchController::succeeded, this,
                &Application::controllerSucceeded);
        connect(controller.get(), &LaunchController::failed, this,
                &Application::controllerFailed);
        connect(controller.get(), &LaunchController::aborted, this,
                &Application::controllerAborted);
        addRunningInstance();
        controller->start();
        return true;
    }
    else if (instance->isRunning())
    {
        showInstanceWindow(instance, u"console"_s);
        return true;
    }
    else if (instance->canEdit())
    {
        showInstanceWindow(instance);
        return true;
    }
    return false;
}

Application::InstanceXtras::InstanceXtras() = default;
Application::InstanceXtras::~InstanceXtras() = default;
Application::InstanceXtras::InstanceXtras(InstanceXtras&&) noexcept = default;
Application::InstanceXtras& Application::InstanceXtras::operator=(
    InstanceXtras&&) noexcept = default;

bool Application::kill(InstancePtr instance)
{
    if (!instance->isRunning())
    {
        qCWarning(lcLauncher) << "Attempted to kill instance" << instance->id()
                   << ", which isn't running.";
        return false;
    }
    auto& extras = m_instanceExtras[instance->id()];
    if (auto* controller = extras.controller.get())
    {
        return controller->abort();
    }
    return true;
}

void Application::closeCurrentWindow()
{
    if (focusWindow())
    {
        focusWindow()->close();
    }
}

void Application::addRunningInstance()
{
    m_runningInstances++;
    if (m_runningInstances == 1)
    {
        Q_EMIT updateAllowedChanged(false);
    }
}

void Application::subRunningInstance()
{
    if (m_runningInstances == 0)
    {
        qCCritical(lcLauncher) << "Something went really wrong and we now have less than "
                       "0 running instances... WTF";
        return;
    }
    m_runningInstances--;
    if (m_runningInstances == 0)
    {
        Q_EMIT updateAllowedChanged(true);
    }
}

bool Application::shouldExitNow() const
{
    return m_runningInstances == 0 && m_openWindows == 0;
}

bool Application::updatesAreAllowed()
{
    return m_runningInstances == 0;
}

void Application::controllerSucceeded()
{
    auto controller = qobject_cast<LaunchController*>(QObject::sender());
    if (!controller)
    {
        return;
    }
    auto id = controller->id();
    auto& extras = m_instanceExtras[id];

    // on success, do...
    if (controller->instance()->settings()->get(u"AutoCloseConsole"_s).toBool())
    {
        if (extras.window)
        {
            extras.window->close();
        }
    }
    if (extras.controller.get() == controller)
    {
        extras.controller.reset();
        subRunningInstance();
    }

    // quit when there are no more windows.
    if (shouldExitNow())
    {
        m_status = Status::Succeeded;
        exit(0);
    }
}

void Application::controllerAborted()
{
    controllerFailed(tr("Aborted"));
}

void Application::controllerFailed(const QString& /*error*/)
{
    auto controller = qobject_cast<LaunchController*>(QObject::sender());
    if (!controller)
    {
        return;
    }
    auto id = controller->id();
    auto& extras = m_instanceExtras[id];

    // on failure, do... nothing
    if (extras.controller.get() == controller)
    {
        extras.controller.reset();
        subRunningInstance();
    }

    // quit when there are no more windows.
    if (shouldExitNow())
    {
        m_status = Status::Failed;
        exit(1);
    }
}

void Application::ShowGlobalSettings(class QWidget* parent, QString open_page)
{
    Q_EMIT globalSettingsAboutToOpen();
    {
        SettingsObject::Lock lock(APPLICATION->settings());
        PageDialog dlg(m_globalSettingsProvider.get(), open_page, parent);
        dlg.exec();
    }
    Q_EMIT globalSettingsClosed();
}

MainWindow* Application::showMainWindow()
{
    if (m_mainWindow && m_mainWindow->isVisible())
    {
        m_mainWindow->setWindowState(m_mainWindow->windowState() &
                                     ~Qt::WindowMinimized);
        m_mainWindow->raise();
        m_mainWindow->activateWindow();
    }
    else if (m_mainWindow)
    {
        m_mainWindow->setWindowState(m_mainWindow->windowState() &
                                     ~Qt::WindowMinimized);
        m_mainWindow->show();
        m_mainWindow->raise();
        m_mainWindow->activateWindow();
        m_openWindows++;
    }
    else
    {
        m_mainWindow = new MainWindow();
        m_mainWindow->restoreState(QByteArray::fromBase64(
            APPLICATION->settings()->get(u"MainWindowState"_s).toByteArray()));
        m_mainWindow->restoreGeometry(QByteArray::fromBase64(
            APPLICATION->settings()->get(u"MainWindowGeometry"_s).toByteArray()));
#if defined(Q_OS_WIN) && QT_VERSION < QT_VERSION_CHECK(6, 8, 0)
        auto theme_iter =
            m_themes.find(settings()->get("ApplicationTheme").toString());
        const bool dark =
            theme_iter != m_themes.end() &&
            theme_iter->second->themeColorScheme() == Qt::ColorScheme::Dark;
        WinDarkmode::setWindowDarkModeEnabled((HWND)m_mainWindow->winId(),
                                              dark);
#endif
        m_mainWindow->show();

        m_mainWindow->checkInstancePathForProblems();
        connect(this, &Application::updateAllowedChanged, m_mainWindow,
                &MainWindow::updatesAllowedChanged);
        connect(m_mainWindow, &MainWindow::isClosing, this,
                &Application::on_windowClose);
        m_openWindows++;
    }
    return m_mainWindow;
}

InstanceWindow* Application::showInstanceWindow(InstancePtr instance,
                                                QString page)
{
    if (!instance)
    {
        return nullptr;
    }
    auto id = instance->id();
    auto& extras = m_instanceExtras[id];
    auto& window = extras.window;

    if (window)
    {
        window->raise();
        window->activateWindow();
    }
    else
    {
        window = new InstanceWindow(instance);
        m_openWindows++;
        connect(window, &InstanceWindow::isClosing, this,
                &Application::on_windowClose);
    }
    if (!page.isEmpty())
    {
        window->selectPage(page);
    }
    if (extras.controller)
    {
        extras.controller->setParentWidget(window);
    }
    return window;
}

void Application::on_windowClose()
{
    m_openWindows--;
    auto instWindow = qobject_cast<InstanceWindow*>(QObject::sender());
    if (instWindow)
    {
        auto& extras = m_instanceExtras[instWindow->instanceId()];
        extras.window = nullptr;
        if (extras.controller)
        {
            extras.controller->setParentWidget(
                (m_mainWindow && m_mainWindow->isVisible()) ? m_mainWindow
                                                            : nullptr);
        }
    }
    // quit when there are no more windows.
    if (shouldExitNow())
    {
        exit(0);
    }
}

void Application::updateProxySettings(QString proxyTypeStr, QString addr,
                                      int port, QString user, QString password)
{
    if (addr.startsWith(u'[') && addr.endsWith(u']'))
    {
        addr = addr.mid(1, addr.size() - 2);
    }

    const auto proxyPort = static_cast<quint16>(qBound(0, port, 65535));

    // Set the application proxy settings.
    if (proxyTypeStr == "SOCKS5"_L1)
    {
        QNetworkProxy::setApplicationProxy(QNetworkProxy(
            QNetworkProxy::Socks5Proxy, addr, proxyPort, user, password));
    }
    else if (proxyTypeStr == "HTTP"_L1)
    {
        QNetworkProxy::setApplicationProxy(QNetworkProxy(
            QNetworkProxy::HttpProxy, addr, proxyPort, user, password));
    }
    else if (proxyTypeStr == "None"_L1)
    {
        // If we have no proxy set, set no proxy and return.
        QNetworkProxy::setApplicationProxy(
            QNetworkProxy(QNetworkProxy::NoProxy));
    }
    else
    {
        // If we have "Default" selected, set Qt to use the system proxy
        // settings.
        QNetworkProxyFactory::setUseSystemConfiguration(true);
    }

    qCDebug(lcLauncher) << "Detecting proxy settings...";
    QNetworkProxy proxy = QNetworkProxy::applicationProxy();
    m_network->setProxy(proxy);

    QString proxyDesc;
    if (proxy.type() == QNetworkProxy::NoProxy)
    {
        qCDebug(lcLauncher) << "Using no proxy is an option!";
        return;
    }
    switch (proxy.type())
    {
        case QNetworkProxy::DefaultProxy:
            proxyDesc = u"Default proxy: "_s;
            break;
        case QNetworkProxy::Socks5Proxy:
            proxyDesc = u"Socks5 proxy: "_s;
            break;
        case QNetworkProxy::HttpProxy:
            proxyDesc = u"HTTP proxy: "_s;
            break;
        case QNetworkProxy::HttpCachingProxy:
            proxyDesc = u"HTTP caching: "_s;
            break;
        case QNetworkProxy::FtpCachingProxy:
            proxyDesc = u"FTP caching: "_s;
            break;
        default:
            proxyDesc = u"DERP proxy: "_s;
            break;
    }
    QString proxyHost = proxy.hostName();
    if (proxyHost.contains(u':'))
    {
        proxyHost = u'[' + proxyHost + u']';
    }
    proxyDesc += u"%1:%2"_s.arg(proxyHost).arg(proxy.port());
    qCDebug(lcLauncher) << proxyDesc;
}

HttpMetaCache* Application::metacache()
{
    return m_metacache.get();
}

QNetworkAccessManager* Application::network()
{
    return m_network.get();
}

Meta::Index* Application::metadataIndex()
{
    if (!m_metadataIndex)
    {
        m_metadataIndex = std::make_unique<Meta::Index>();
    }
    return m_metadataIndex.get();
}

void Application::updateCapabilities()
{
    m_capabilities = None;
    if (!getMSAClientID().isEmpty())
    {
        m_capabilities |= SupportsMSA;
    }
    if (!getFlameAPIKey().isEmpty())
    {
        m_capabilities |= SupportsFlame;
    }

#ifdef Q_OS_LINUX
    if (gamemode_query_status() >= 0)
        m_capabilities |= SupportsGameMode;

    {
        /*
         * Yes, we have other DLLS such as `libMangoHud_opengl.so` and
         * `libMangoHud.so`. However, you're supposed to use the shim.
         *
         * As a fallback, we'll also look for `libMangoHud_dlsym.so`.
         */
        static const std::vector<QString> MangoHudDLLs = {
            u"libMangoHud_shim.so"_s, u"libMangoHud_dlsym.so"_s};

        for (const auto& DLL : MangoHudDLLs)
        {
            void* dummy = dlopen(DLL.toStdString().c_str(), RTLD_LAZY);

            if (dummy != NULL)
            {
                dlclose(dummy);
                m_capabilities |= SupportsMangoHud;
                m_chosenmango = DLL;
                break;
            }
        }
    }
#endif
}

QString Application::getJarPath(QString jarFile)
{
    QStringList potentialPaths = {
#if defined(Q_OS_LINUX) || defined(Q_OS_FREEBSD) || defined(Q_OS_OPENBSD)
        FS::pathCombine(m_rootPath, u"share/jars"_s),
#elif defined(Q_OS_MACOS)
        FS::pathCombine(m_rootPath, u"Contents/Resources/jars"_s),
#endif
        FS::pathCombine(m_rootPath, u"jars"_s),
        FS::pathCombine(applicationDirPath(), u"jars"_s)};
    for (const QString& p : potentialPaths)
    {
        QString jarPath = FS::pathCombine(p, jarFile);
        if (QFileInfo(jarPath).isFile())
        {
            return jarPath;
        }
    }
    return {};
}

QString Application::getPropertiesPath(QString propFile)
{
    QStringList potentialPaths = {
#if defined(Q_OS_LINUX) || defined(Q_OS_FREEBSD) || defined(Q_OS_OPENBSD)
        FS::pathCombine(m_rootPath, u"share/polymc"_s),
#endif
        FS::pathCombine(m_rootPath, u"Contents/Resources"_s),
        applicationDirPath()};
    for (const QString& p : potentialPaths)
    {
        QString propPath = FS::pathCombine(p, propFile);
        if (QFileInfo(propPath).isFile())
        {
            return propPath;
        }
    }
    return {};
}

QString Application::getMSAClientID()
{
    QString clientIDOverride =
        m_settings->get(u"MSAClientIDOverride"_s).toString();
    if (!clientIDOverride.isEmpty())
    {
        return clientIDOverride;
    }

    return BuildConfig.MSA_CLIENT_ID;
}

QString Application::getFlameAPIKey()
{
    QString keyOverride = m_settings->get(u"FlameKeyOverride"_s).toString();
    if (!keyOverride.isEmpty())
    {
        return keyOverride;
    }

    return BuildConfig.FLAME_API_KEY;
}

QString Application::getUserAgent()
{
    QString uaOverride = m_settings->get(u"UserAgentOverride"_s).toString();
    if (!uaOverride.isEmpty())
    {
        return uaOverride.replace(u"$LAUNCHER_VER"_s,
                                  BuildConfig.printableVersionString());
    }

    return BuildConfig.USER_AGENT;
}

QString Application::getUserAgentUncached()
{
    QString uaOverride = m_settings->get(u"UserAgentOverride"_s).toString();
    if (!uaOverride.isEmpty())
    {
        uaOverride += u" (Uncached)"_s;
        return uaOverride.replace(u"$LAUNCHER_VER"_s,
                                  BuildConfig.printableVersionString());
    }

    return BuildConfig.USER_AGENT_UNCACHED;
}

#include "moc_Application.cpp"
