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

#include "cli/ExitCode.h"

#include <QApplication>
#include <QFlag>
#include <QIcon>
#include <QString>

#include <map>
#include <memory>
#include <vector>

class AccountList;
struct ApplicationMessage;
struct ApplicationMessageReply;
struct ApplicationPrivate;
class BaseProfilerFactory;
class ExternalUpdater;
class HttpMetaCache;
class IconList;
class InstanceList;
class InstanceWindow;
class Theme;
class JavaInstallList;
enum class LocalPeerRequestStatus;
class MainWindow;
class MCEditTool;
class MinecraftAccount;
class MinecraftInstance;
struct MinecraftServerTarget;
class QNetworkAccessManager;
class QVariant;
class QWidget;
class Setting;
class SettingsObject;
class TranslationsModel;

namespace Cli
{
class Command;
struct ParseResult;
struct ParsedCommandArgs;
class Registry;
}  // namespace Cli

namespace Meta
{
class Index;
}

using InstancePtr = std::shared_ptr<MinecraftInstance>;
using MinecraftAccountPtr = std::shared_ptr<MinecraftAccount>;
using MinecraftServerTargetPtr = std::shared_ptr<MinecraftServerTarget>;

#if defined(APPLICATION)
#undef APPLICATION
#endif
#define APPLICATION (static_cast<Application*>(QCoreApplication::instance()))

class Application : public QApplication
{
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
    Application(int& argc, char** argv,
                std::unique_ptr<Cli::Registry> cli_registry);
    virtual ~Application();

    bool event(QEvent* event) override;

    std::shared_ptr<SettingsObject> settings() const;

    qint64 timeSinceStart() const;

    QIcon getThemedIcon(const QString& name);

    bool isFlatpak();

    void setIconTheme(const QString& name);

    std::vector<const Theme*> getValidApplicationThemes() const;

    void setApplicationTheme(const QString& name, bool initial);
    void reapplyApplicationTheme();
    void notifyCatThemeChanged();
    void notifyDynamicAccentChanged();
    [[nodiscard]] bool isDynamicAccentEnabled() const;
    [[nodiscard]] QColor activeWindowBorderColor() const;

    ExternalUpdater* updater() const;

    TranslationsModel* translations();

    JavaInstallList* javalist();

    InstanceList* instances() const;

    IconList* icons() const;

    MCEditTool* mcedit() const;

    AccountList* accounts() const;

    Status status() const;

    [[nodiscard]] int exitCode() const noexcept;
    [[nodiscard]] bool isHeadless() const noexcept;
    [[nodiscard]] bool holdsDataDirLock() const noexcept;
    [[nodiscard]] QString customDataDir() const;

    const std::map<QString, std::unique_ptr<BaseProfilerFactory>>& profilers()
        const;

    BaseProfilerFactory* profiler(const QString& id) const;

    void updateProxySettings(const QString& type, QString addr, int port,
                             const QString& user, const QString& password);

    QNetworkAccessManager* network();

    HttpMetaCache* metacache();

    Meta::Index* metadataIndex();

    void invalidateMetaCache();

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

    Capabilities capabilities() const;

    const QString& chosenmango() const;
    const QString& detectedGLFWPath();
    const QString& detectedOpenALPath();
    const QString& detectedSDLPath();

    /*!
     * Opens a json file using either a system default editor, or, if not empty,
     * the editor specified in the settings
     */
    bool openJsonEditor(const QString& filename);

    InstanceWindow* showInstanceWindow(InstancePtr instance,
                                       QString page = QString());
    MainWindow* showMainWindow();

    bool updatesAreAllowed();

    void ShowGlobalSettings(QWidget* parent, const QString& page = QString());

    [[nodiscard]] LocalPeerRequestStatus sendPeerRequest(
        const ApplicationMessage& message, ApplicationMessageReply& reply,
        int timeout_ms = 2000) const;
    [[nodiscard]] bool killNow(InstancePtr instance);

Q_SIGNALS:
    void updateAllowedChanged(bool status);
    void globalSettingsAboutToOpen();
    void globalSettingsClosed();
    void iconThemeChanged();
    void applicationThemeChanged();
    void catThemeChanged();
    void dynamicAccentChanged();

#ifdef Q_OS_MACOS
    void clickedOnDock();
#endif

public Q_SLOTS:
    void start();
    bool launch(InstancePtr instance, bool online = true, bool demo = false,
                BaseProfilerFactory* profiler = nullptr,
                MinecraftServerTargetPtr target = nullptr,
                MinecraftAccountPtr account = nullptr);
    bool kill(InstancePtr instance);
    void closeCurrentWindow();

private Q_SLOTS:
    void onInstanceWindowClosed();
    void peerRequestReceived(const QByteArray& message, QByteArray* reply);
    void processPendingMessages();
    void processDeferredPeerActions();
    void controllerSucceeded();
    void controllerFailed(const QString& error);
    void setupWizardFinished(int status);
    void onSystemColorSchemeChanged(Qt::ColorScheme scheme);
#if QT_VERSION >= QT_VERSION_CHECK(6, 10, 0)
    void onContrastPreferenceChanged(Qt::ContrastPreference preference);
#endif
    void onSystemThemeChanged();
    void onFocusWindowChanged(QWindow* window);
    void startDeferredAccountRefresh();
    void startCliCommand();
    void onCliCommandFinished(Cli::ExitCode code);

private:
    struct QtArgvSetup;
    explicit Application(QtArgvSetup setup);

    bool launchConfigured(InstancePtr instance, bool online, bool demo,
                          BaseProfilerFactory* profiler,
                          MinecraftServerTargetPtr target,
                          MinecraftAccountPtr account,
                          const QString& offline_player_name,
                          bool noninteractive);
    ApplicationMessageReply handlePeerMessage(const QByteArray& raw_message);
    ApplicationMessageReply handlePeerLaunch(
        const QMap<QString, QString>& args);
    ApplicationMessageReply handlePeerKill(const QMap<QString, QString>& args);
    ApplicationMessageReply handlePeerPause(const QMap<QString, QString>& args);
    ApplicationMessageReply handlePeerResume(
        const QMap<QString, QString>& args);
    QString resolveDataPath(const QString& dirparam, QString& adjustedby) const;
    void initHeadlessCommand(Cli::ParseResult& parsed, const QString& datapath,
                             const QString& originalcwd);
    bool setupHeadlessPeer(Cli::Command* command, const QString& datadir,
                           const QString& originalcwd,
                           const Cli::ParsedCommandArgs& args);
    void initCoreSubsystems(bool readonly, bool headless);
    void initGuiSubsystems();
    void applyActiveThemeWindowChrome(QWindow* window) const;
    void ensureCustomThemeLoaded() const;
    void onSettingChanged(const QString& id, const QVariant& value);
    void onIconAssetUpdated(const QString& key);
    void insertTheme(Theme theme);
    void detectLibraries();
    void onAboutToQuit();
    void cleanupUiAndModels();
    void controllerAborted();
    bool isJavaSetupRequired();
    bool isLanguageSetupRequired();
    bool createSetupWizard();
    void performMainStartupAction();

    // sets the fatal error message and m_status to Failed.
    void showFatalErrorMessage(const QString& title, const QString& content);

    void addRunningInstance();
    void subRunningInstance();
    bool hasVisibleWindows() const;

private:
    std::unique_ptr<ApplicationPrivate> m_d;
};
