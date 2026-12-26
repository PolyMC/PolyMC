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

#include <QApplication>
#include <memory>
#include <map>
#include <vector>
#include <QFlag>
#include <QIcon>
#include <QDateTime>
#include <QElapsedTimer>
#include <QUrl>
#include <QMap>
#include <QSet>
#include <QString>
#include <QVariant>

#include <BaseInstance.h>
#include <tools/BaseProfiler.h>

#include "QObjectPtr.h"
#include "minecraft/auth/MinecraftAccount.h"
#include "minecraft/launch/MinecraftServerTarget.h"

class LaunchController;
class LocalPeer;
class InstanceWindow;
class MainWindow;
class SetupWizard;
class GenericPageProvider;
class QFile;
class HttpMetaCache;
class SettingsObject;
class InstanceList;
class AccountList;
class IconList;
class QNetworkAccessManager;
class JavaInstallList;
class ExternalUpdater;
class TranslationsModel;
class ITheme;
class MCEditTool;
class Setting;

namespace Meta
{
class Index;
}

#if defined(APPLICATION)
#undef APPLICATION
#endif
#define APPLICATION (static_cast<Application*>(QCoreApplication::instance()))

class Application : public QApplication
{
    // friends for the purpose of limiting access to deprecated stuff
    Q_OBJECT
public:
    enum Status
    {
        StartingUp,
        Failed,
        Succeeded,
        Initialized
    };

    enum Capability
    {
        None = 0,

        SupportsMSA = 1 << 0,
        SupportsFlame = 1 << 1,
        SupportsGameMode = 1 << 2,
        SupportsMangoHud = 1 << 3,
    };
    Q_DECLARE_FLAGS(Capabilities, Capability)

public:
    Application(int& argc, char** argv);
    virtual ~Application();

    bool event(QEvent* event) override;
#if defined(Q_OS_OPENBSD)
    bool notify(QObject* receiver, QEvent* event) override;
#endif

    std::shared_ptr<SettingsObject> settings() const
    {
        return m_settings;
    }

    qint64 timeSinceStart() const
    {
        return startTime.isValid() ? startTime.elapsed() : 0;
    }

    QIcon getThemedIcon(const QString& name);

    bool isFlatpak();

    void setIconTheme(const QString& name);

    std::vector<ITheme*> getValidApplicationThemes();

    void setApplicationTheme(const QString& name, bool initial);

    ExternalUpdater* updater() const
    {
        return m_updater.get();
    }

    TranslationsModel* translations();

    JavaInstallList* javalist();

    InstanceList* instances() const
    {
        return m_instances.get();
    }

    IconList* icons() const
    {
        return m_icons.get();
    }

    MCEditTool* mcedit() const
    {
        return m_mcedit.get();
    }

    AccountList* accounts() const
    {
        return m_accounts.get();
    }

    Status status() const
    {
        return m_status;
    }

    const std::map<QString, std::unique_ptr<BaseProfilerFactory>>& profilers()
        const
    {
        return m_profilers;
    }

    BaseProfilerFactory* profiler(const QString& id) const;

    void updateProxySettings(const QString& type, QString addr, int port,
                             const QString& user, const QString& password);

    QNetworkAccessManager* network();

    HttpMetaCache* metacache();

    Meta::Index* metadataIndex();

    void updateCapabilities();

    /*!
     * Finds and returns the full path to a jar file.
     * Returns a null-string if it could not be found.
     */
    QString getJarPath(const QString& jar);

    QString getPropertiesPath(const QString& file);

    QString getMSAClientID();
    QString getFlameAPIKey();
    QString getUserAgent();
    QString getUserAgentUncached();

    const Capabilities capabilities()
    {
        return m_capabilities;
    }

    const QString& chosenmango()
    {
        return m_chosenmango;
    }

    /*!
     * Opens a json file using either a system default editor, or, if not empty,
     * the editor specified in the settings
     */
    bool openJsonEditor(const QString& filename);

    InstanceWindow* showInstanceWindow(InstancePtr instance,
                                       QString page = QString());
    MainWindow* showMainWindow();

    bool updatesAreAllowed();

    void ShowGlobalSettings(class QWidget* parent,
                            const QString& page = QString());

Q_SIGNALS:
    void updateAllowedChanged(bool status);
    void globalSettingsAboutToOpen();
    void globalSettingsClosed();

#ifdef Q_OS_MACOS
    void clickedOnDock();
#endif

public Q_SLOTS:
    bool launch(InstancePtr instance, bool online = true, bool demo = false,
                BaseProfilerFactory* profiler = nullptr,
                MinecraftServerTargetPtr target = nullptr,
                MinecraftAccountPtr account = nullptr);
    bool kill(InstancePtr instance);
    void closeCurrentWindow();

private Q_SLOTS:
    void on_windowClose();
    void messageReceived(const QByteArray& message);
    void controllerSucceeded();
    void controllerFailed(const QString& error);
    void setupWizardFinished(int status);

private:
    void onIconsDirChanged(const Setting&, const QVariant& value);
    void insertTheme(ITheme* theme);
    void onAboutToQuit();
    void controllerAborted();
    bool isJavaSetupRequired();
    bool isLanguageSetupRequired();
    bool createSetupWizard();
    void performMainStartupAction();

    // sets the fatal error message and m_status to Failed.
    void showFatalErrorMessage(const QString& title, const QString& content);

private:
    void addRunningInstance();
    void subRunningInstance();
    bool shouldExitNow() const;

private:
    QElapsedTimer startTime;

    std::unique_ptr<QNetworkAccessManager> m_network;

    std::unique_ptr<ExternalUpdater> m_updater;
    std::unique_ptr<AccountList> m_accounts;

    std::unique_ptr<HttpMetaCache> m_metacache;
    std::unique_ptr<Meta::Index> m_metadataIndex;

    std::shared_ptr<SettingsObject> m_settings;
    std::unique_ptr<InstanceList> m_instances;
    std::unique_ptr<IconList> m_icons;
    std::unique_ptr<JavaInstallList> m_javalist;
    std::unique_ptr<TranslationsModel> m_translations;
    std::unique_ptr<GenericPageProvider> m_globalSettingsProvider;
    std::map<QString, std::unique_ptr<ITheme>> m_themes;
    std::unique_ptr<MCEditTool> m_mcedit;
    QSet<QString> m_features;

    std::map<QString, std::unique_ptr<BaseProfilerFactory>> m_profilers;

    QString m_rootPath;
    QString m_chosenmango;
    Status m_status = Application::StartingUp;
    Capabilities m_capabilities;

#ifdef Q_OS_MACOS
    Qt::ApplicationState m_prevAppState = Qt::ApplicationInactive;
#endif

#if defined Q_OS_WIN32
    // used on Windows to attach the standard IO streams
    bool consoleAttached = false;
#endif

    // FIXME: attach to instances instead.
    struct InstanceXtras
    {
        InstanceXtras();
        ~InstanceXtras();
        InstanceXtras(InstanceXtras&&) noexcept;
        InstanceXtras& operator=(InstanceXtras&&) noexcept;

        InstanceWindow* window = nullptr;
        unique_qobject_ptr<LaunchController> controller;
    };
    std::map<QString, InstanceXtras> m_instanceExtras;

    // main state variables
    size_t m_openWindows = 0;
    size_t m_runningInstances = 0;

    // main window, if any
    MainWindow* m_mainWindow = nullptr;

    // peer launcher instance connector - used to implement single instance
    // launcher and signalling
    LocalPeer* m_peerInstance = nullptr;

    SetupWizard* m_setupWizard = nullptr;

public:
    QString m_instanceIdToLaunch;
    QString m_serverToJoin;
    QString m_profileToUse;
    QUrl m_zipToImport;
    std::unique_ptr<QFile> logFile;
};
