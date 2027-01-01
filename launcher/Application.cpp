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

#include "ui/themes/AssetColorSampler.h"
#include "ui/themes/Theme.h"
#include "ui/themes/ThemeUtils.h"

#if defined(Q_OS_WIN) && QT_VERSION < QT_VERSION_CHECK(6, 8, 0)
#include "ui/WinDarkmode.h"
#endif

#include "ui/setupwizard/SetupWizard.h"
#include "ui/setupwizard/LanguageWizardPage.h"
#include "ui/setupwizard/JavaWizardPage.h"
#include "ui/setupwizard/LoginWizardPage.h"
#include "ui/setupwizard/PasteWizardPage.h"

#include "ui/pagedialog/PageDialog.h"

#include "ApplicationMessage.h"
#include "cli/Command.h"
#include "cli/Output.h"
#include "cli/Parser.h"
#include "cli/Registry.h"

#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <iostream>
#include <string>
#include <thread>
#include <utility>

#include <QAccessible>
#include <QByteArray>
#include <QDialog>
#include <QDir>
#include <QElapsedTimer>
#include <QEvent>
#include <QEventLoopLocker>
#include <QFile>
#include <QFileInfo>
#include <QFont>
#include <QFontInfo>
#include <QHostInfo>
#include <QJsonObject>
#include <QLatin1String>
#include <QMessageBox>
#include <QNetworkAccessManager>
#include <QNetworkProxy>
#include <QPointer>
#include <QStandardPaths>
#include <QStatusBar>
#include <QStringList>
#include <QDebug>
#include <QMutex>
#include <QStyleHints>
#include <QTimer>
#include <QUrl>
#include <QVariant>
#include <QWindow>
#include <QIcon>
#include <QPixmapCache>
#include <QWidget>
#if QT_VERSION >= QT_VERSION_CHECK(6, 10, 0)
#include <QAccessibilityHints>
#endif

#include "InstanceList.h"
#include "LaunchController.h"
#include "QObjectPtr.h"
#include "launch/LaunchTask.h"
#include "minecraft/MinecraftInstance.h"

#include <minecraft/auth/AccountList.h>
#include "minecraft/auth/MinecraftAccount.h"
#include "minecraft/launch/MinecraftServerTarget.h"
#include "icons/IconList.h"
#include "icons/ThemedIconEngine.h"
#include "net/HttpMetaCache.h"

#include "ui/GuiUtil.h"

#include "java/JavaInstallList.h"

#include "updater/ExternalUpdater.h"
#ifdef Q_OS_MACOS
#include "updater/MacSparkleUpdater.h"
#endif

#include "tools/BaseProfiler.h"
#include "tools/MCEditTool.h"

#include "settings/SettingsObject.h"

#include "translations/TranslationsModel.h"
#include "meta/Index.h"

#include <FileSystem.h>
#include <DesktopServices.h>
#include <LibraryUtils.h>
#include <LocalPeer.h>

using namespace Qt::StringLiterals;

#ifdef Q_OS_LINUX
#include <dlfcn.h>
#include "gamemode_client.h"
#endif

#ifdef Q_OS_MACOS
#include <QApplicationStateChangeEvent>
#endif

#if defined Q_OS_WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <shellapi.h>
#include <stdio.h>
#endif

namespace
{
#if defined Q_OS_WIN32
bool isWinStdHandleRedirected(DWORD std_handle_id) noexcept
{
    const HANDLE handle = GetStdHandle(std_handle_id);
    if (handle == nullptr || handle == INVALID_HANDLE_VALUE)
    {
        return false;
    }
    const DWORD file_type = GetFileType(handle);
    if (file_type == FILE_TYPE_DISK || file_type == FILE_TYPE_PIPE)
    {
        return true;
    }
    if (file_type == FILE_TYPE_CHAR)
    {
        DWORD console_mode = 0;
        return GetConsoleMode(handle, &console_mode) == 0;
    }
    return false;
}
#endif

QMutex g_log_mutex;
bool g_log_shutdown = false;
bool g_cli_quiet = false;
bool g_cli_allow_debug = false;
std::unique_ptr<QFile> g_log_file;
QElapsedTimer g_start_time;
#if defined Q_OS_WIN32
bool g_write_stderr = false;
#endif

QString canonicalDataDirPath(const QString& path)
{
    const QFileInfo info(path);
    if (info.exists())
    {
        const QString canonical = info.canonicalFilePath();
        if (!canonical.isEmpty())
        {
            return canonical;
        }
    }
    return QDir(path).absolutePath();
}

void cliDebugOutput(QtMsgType type, const QMessageLogContext& context,
                    const QString& msg)
{
    thread_local bool logging = false;
    if (logging)
    {
        return;
    }

    QMutexLocker locker(&g_log_mutex);
    if (g_log_shutdown)
    {
        return;
    }

    if (g_cli_quiet && type != QtCriticalMsg && type != QtFatalMsg)
    {
        return;
    }
    if (!g_cli_allow_debug && type == QtDebugMsg)
    {
        return;
    }

    QString out;
    if (context.category && strcmp(context.category, "default") != 0)
    {
        out = u"[%1] %2\n"_s.arg(QString::fromLatin1(context.category), msg);
    }
    else
    {
        out = msg + u'\n';
    }

    logging = true;
    const QByteArray bytes = out.toUtf8();
#if defined Q_OS_WIN32
    if (g_write_stderr)
#endif
    {
        std::fwrite(bytes.constData(), 1, static_cast<size_t>(bytes.size()),
                    stderr);
        std::fflush(stderr);
    }
    logging = false;
}

void appDebugOutput(QtMsgType type, const QMessageLogContext& context,
                    const QString& msg)
{
    thread_local bool logging = false;
    if (logging)
    {
        return;
    }

    QMutexLocker locker(&g_log_mutex);
    if (g_log_shutdown)
    {
        return;
    }

    const char* levels = "DWCFIS";

    auto* app = APPLICATION;
    qint64 msecstotal = app ? app->timeSinceStart() : 0;
    qint64 seconds = msecstotal / 1000;
    qint64 msecs = msecstotal % 1000;
    char buf[1025] = {0};
    std::snprintf(buf, 1024, "%5lld.%03lld", seconds, msecs);

    QString out;
    if (context.category && strcmp(context.category, "default") != 0)
    {
        out =
            QStringLiteral("%1 %2 [%3] %4\n")
                .arg(QString::fromLatin1(buf), QChar::fromLatin1(levels[type]),
                     QString::fromLatin1(context.category), msg);
    }
    else
    {
        out = QStringLiteral("%1 %2 %3\n")
                  .arg(QString::fromLatin1(buf),
                       QChar::fromLatin1(levels[type]), msg);
    }

    const QByteArray utf8 = out.toUtf8();
    const bool flush_now =
        type == QtWarningMsg || type == QtCriticalMsg || type == QtFatalMsg;

    logging = true;
    if (g_log_file && g_log_file->isOpen())
    {
        g_log_file->write(utf8);
        if (flush_now)
        {
            g_log_file->flush();
        }
    }
    const bool emit_stderr =
        !g_cli_quiet || type == QtCriticalMsg || type == QtFatalMsg;
#if defined Q_OS_WIN32
    if (g_write_stderr && emit_stderr)
#else
    if (emit_stderr)
#endif
    {
        std::fwrite(utf8.constData(), 1, static_cast<size_t>(utf8.size()),
                    stderr);
        if (flush_now)
        {
            std::fflush(stderr);
        }
    }
    logging = false;
}

struct SanitizedQtArgv
{
    int m_argc = 1;
    std::string m_argv0;
    char* m_argv[2] = {nullptr, nullptr};
};

SanitizedQtArgv g_sanitized_qt_argv;

QStringList rawArgumentsFromArgv(int argc, char** argv)
{
#if defined(Q_OS_WIN32)
    if (argv && argc == __argc && argv == __argv)
    {
        int wargc = 0;
        if (wchar_t** wargv = CommandLineToArgvW(GetCommandLineW(), &wargc))
        {
            QStringList args;
            args.reserve(wargc);
            for (int i = 0; i < wargc; ++i)
            {
                args.append(QString::fromWCharArray(wargv[i]));
            }
            LocalFree(wargv);
            return args;
        }
    }
#endif
    QStringList args;
    if (argc <= 0 || !argv)
    {
        return args;
    }
    args.reserve(argc);
    for (int i = 0; i < argc; ++i)
    {
        if (argv[i])
        {
            args.append(QString::fromLocal8Bit(argv[i]));
        }
    }
    return args;
}

}  // namespace

struct ApplicationPrivate
{
    struct InstanceXtras
    {
        InstanceXtras() = default;
        ~InstanceXtras() = default;
        InstanceXtras(InstanceXtras&&) noexcept = default;
        InstanceXtras& operator=(InstanceXtras&&) noexcept = default;

        QPointer<InstanceWindow> m_window;
        unique_qobject_ptr<LaunchController> m_controller;
    };

    // Core services (destroyed last, in reverse declaration order).
    std::shared_ptr<SettingsObject> m_settings;
    std::unique_ptr<QNetworkAccessManager> m_network;
    std::unique_ptr<MCEditTool> m_mcedit;
    std::unique_ptr<ExternalUpdater> m_updater;
    std::map<QString, Theme> m_themes;
    std::map<QString, std::unique_ptr<BaseProfilerFactory>> m_profilers;
    std::unique_ptr<GenericPageProvider> m_global_settings_provider;
    std::unique_ptr<HttpMetaCache> m_metacache;

    // High-level models (torn down in onAboutToQuit() before execCleanup()).
    std::unique_ptr<IconList> m_icons;
    std::unique_ptr<TranslationsModel> m_translations;
    std::unique_ptr<JavaInstallList> m_javalist;
    std::unique_ptr<Meta::Index> m_metadata_index;
    std::unique_ptr<AccountList> m_accounts;
    std::unique_ptr<InstanceList> m_instances;

    // UI windows and active launch controllers (destroyed first).
    std::map<QString, InstanceXtras> m_instance_extras;
    std::unique_ptr<MainWindow> m_main_window;
    std::unique_ptr<SetupWizard> m_setup_wizard;

    // peer launcher instance connector - parented to Application
    LocalPeer* m_peer_instance = nullptr;

    QString m_root_path;
    QString m_custom_data_dir;
    QString m_chosen_mango;
    QString m_detected_glfw_path;
    QString m_detected_openal_path;
    QString m_detected_sdl_path;
    bool m_libraries_detected = false;
    Application::Status m_status = Application::StartingUp;
    Application::Capabilities m_capabilities;

#ifdef Q_OS_MACOS
    Qt::ApplicationState m_prev_app_state = Qt::ApplicationInactive;
#endif

#if defined Q_OS_WIN32
    // used on Windows to attach the standard IO streams
    bool m_console_attached = false;
    bool m_reopened_stdout = false;
    bool m_reopened_stderr = false;
    bool m_reopened_stdin = false;
#endif

    // main state variables
    size_t m_running_instances = 0;

    QString m_instance_id_to_launch;
    QString m_server_to_join;
    QString m_profile_to_use;
    QUrl m_zip_to_import;

    QString m_active_theme_id;
    QString m_active_icon_theme;
    QString m_system_icon_theme;
    bool m_custom_theme_loaded = false;
    bool m_account_refresh_started = false;
    bool m_applying_theme = false;
    bool m_system_theme_refresh_pending = false;

    Cli::ExitCode m_exit_code = Cli::ExitCode::Success;
    bool m_headless = false;
    bool m_read_only = false;
    bool m_json_output = false;
    bool m_quiet_output = false;
    struct DeferredPeerAction
    {
        enum class Kind
        {
            Import,
            Launch,
        };

        Kind m_kind = Kind::Import;
        QUrl m_import_url;
        InstancePtr m_instance;
        bool m_online = true;
        bool m_demo = false;
        MinecraftServerTargetPtr m_server_target;
        MinecraftAccountPtr m_account;
    };

    QList<QByteArray> m_pending_messages;
    QList<DeferredPeerAction> m_deferred_peer_actions;
    LaunchController* m_starting_controller = nullptr;
    bool m_starting_controller_failed = false;
    QString m_starting_controller_error;
    LaunchController::FailureKind m_starting_controller_failure_kind =
        LaunchController::FailureKind::None;
    std::unique_ptr<QEventLoopLocker> m_cli_event_loop_locker;
    std::unique_ptr<Cli::Output> m_cli_output;
    std::unique_ptr<Cli::Registry> m_cli_registry;
    Cli::Command* m_cli_command = nullptr;
    Cli::Context m_cli_context;
};

struct Application::QtArgvSetup
{
    int* m_qt_argc = nullptr;
    char** m_qt_argv = nullptr;
    QStringList m_raw_args;
    bool m_sanitized = false;
    std::unique_ptr<Cli::Registry> m_registry;

    static QtArgvSetup prepare(int& argc, char** argv,
                               std::unique_ptr<Cli::Registry> cli_registry)
    {
        QtArgvSetup setup;
        if (cli_registry)
        {
            setup.m_registry = std::move(cli_registry);
        }
        else
        {
            setup.m_registry = std::make_unique<Cli::Registry>();
            Cli::registerBuiltinCommands(*setup.m_registry);
        }
        setup.m_raw_args = rawArgumentsFromArgv(argc, argv);
        if (Cli::wantsOffscreenPlatform(setup.m_raw_args, *setup.m_registry))
        {
            g_sanitized_qt_argv.m_argv0 =
                (argc > 0 && argv && argv[0]) ? std::string(argv[0])
                                              : std::string("polymc");
            g_sanitized_qt_argv.m_argc = 1;
            g_sanitized_qt_argv.m_argv[0] = g_sanitized_qt_argv.m_argv0.data();
            g_sanitized_qt_argv.m_argv[1] = nullptr;
            setup.m_qt_argc = &g_sanitized_qt_argv.m_argc;
            setup.m_qt_argv = g_sanitized_qt_argv.m_argv;
            setup.m_sanitized = true;
        }
        else
        {
            setup.m_qt_argc = &argc;
            setup.m_qt_argv = argv;
            setup.m_sanitized = false;
        }
        return setup;
    }
};

Application::Application(int& argc, char** argv)
    : Application(argc, argv, nullptr)
{
}

Application::Application(int& argc, char** argv,
                         std::unique_ptr<Cli::Registry> cli_registry)
    : Application(QtArgvSetup::prepare(argc, argv, std::move(cli_registry)))
{
}

Application::Application(QtArgvSetup setup)
    : QApplication(*setup.m_qt_argc, setup.m_qt_argv),
      m_d(std::make_unique<ApplicationPrivate>())
{
    g_start_time.start();

#if defined Q_OS_WIN32
    // Check each standard handle before AttachConsole so we preserve pipes,
    // file redirections, and NUL redirections (e.g. `polymc --json ... | tool`).
    const bool stdout_redirected = isWinStdHandleRedirected(STD_OUTPUT_HANDLE);
    const bool stderr_redirected = isWinStdHandleRedirected(STD_ERROR_HANDLE);
    const bool stdin_redirected = isWinStdHandleRedirected(STD_INPUT_HANDLE);

    if ((!stdout_redirected || !stderr_redirected || !stdin_redirected) &&
        AttachConsole(ATTACH_PARENT_PROCESS))
    {
        // Only reopen streams that are not already redirected.
        FILE* reopened = nullptr;
        if (!stdout_redirected &&
            freopen_s(&reopened, "CONOUT$", "w", stdout) == 0)
        {
            std::cout.sync_with_stdio();
            m_d->m_reopened_stdout = true;
        }
        if (!stderr_redirected &&
            freopen_s(&reopened, "CONOUT$", "w", stderr) == 0)
        {
            std::cerr.sync_with_stdio();
            m_d->m_reopened_stderr = true;
        }
        if (!stdin_redirected &&
            freopen_s(&reopened, "CONIN$", "r", stdin) == 0)
        {
            std::cin.sync_with_stdio();
            m_d->m_reopened_stdin = true;
        }
        if (m_d->m_reopened_stdout)
        {
            const HANDLE out = GetStdHandle(STD_OUTPUT_HANDLE);
            if (out != nullptr && out != INVALID_HANDLE_VALUE)
            {
                DWORD written = 0;
                const char endline[] = "\n";
                WriteConsoleA(out, endline, 1U, &written, nullptr);
            }
        }
        m_d->m_console_attached = true;
    }
    {
        const HANDLE err_handle = GetStdHandle(STD_ERROR_HANDLE);
        g_write_stderr = err_handle != nullptr &&
                         err_handle != INVALID_HANDLE_VALUE &&
                         _fileno(stderr) >= 0;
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

    m_d->m_cli_registry = std::move(setup.m_registry);
    const QStringList parse_args =
        setup.m_sanitized ? setup.m_raw_args : arguments();
    Cli::ParseResult parsed =
        Cli::Parser::parse(parse_args, *m_d->m_cli_registry);

    m_d->m_json_output = parsed.m_json;
    m_d->m_quiet_output = parsed.m_quiet;
    {
        QMutexLocker locker(&g_log_mutex);
        g_cli_quiet = parsed.m_quiet;
    }

    if (parsed.m_mode == Cli::ParseMode::Help ||
        parsed.m_mode == Cli::ParseMode::Version)
    {
        Cli::Output output(parsed.m_json, false);
        if (parsed.m_json)
        {
            QJsonObject obj;
            if (parsed.m_mode == Cli::ParseMode::Version)
            {
                obj.insert(u"version"_s, parsed.m_message);
            }
            else
            {
                obj.insert(u"help"_s, parsed.m_message);
            }
            output.writeJson(obj);
        }
        else
        {
            output.writeHelp(parsed.m_message);
        }
        m_d->m_exit_code = Cli::ExitCode::Success;
        m_d->m_status = Application::Succeeded;
        return;
    }

    if (parsed.m_mode == Cli::ParseMode::UsageError)
    {
        Cli::Output output(parsed.m_json, parsed.m_quiet);
        output.writeError(Cli::ExitCode::UsageError, parsed.m_message);
        m_d->m_exit_code = Cli::ExitCode::UsageError;
        m_d->m_status = Application::Failed;
        return;
    }

    const QString original_cwd = QDir::currentPath();
    const QString app_bin_path = applicationDirPath();

    {
        // Root path is used for updates and portable data
#if defined(Q_OS_LINUX) || defined(Q_OS_FREEBSD) || defined(Q_OS_OPENBSD)
        QDir foo(FS::pathCombine(app_bin_path,
                                 u".."_s));  // typically portable-root or /usr
        m_d->m_root_path = foo.absolutePath();
#elif defined(Q_OS_WIN32)
        m_d->m_root_path = app_bin_path;
#elif defined(Q_OS_MACOS)
        QDir foo(FS::pathCombine(app_bin_path, u"../.."_s));
        m_d->m_root_path = foo.absolutePath();
        if (parsed.m_mode != Cli::ParseMode::Command)
        {
            // on macOS, touch the root to force Finder to reload the .app
            // metadata (and fix any icon change issues)
            FS::updateTimestamp(m_d->m_root_path);
        }
#endif
    }

    QString adjusted_by;
    const QString data_path = resolveDataPath(parsed.m_dir, adjusted_by);

    if (parsed.m_mode == Cli::ParseMode::Command)
    {
        initHeadlessCommand(parsed, data_path, original_cwd);
        return;
    }

    m_d->m_instance_id_to_launch = parsed.m_launch_instance;
    m_d->m_server_to_join = parsed.m_server;
    m_d->m_profile_to_use = parsed.m_profile;
    if (!parsed.m_import_path.isEmpty())
    {
        m_d->m_zip_to_import = QUrl::fromUserInput(
            parsed.m_import_path, original_cwd, QUrl::AssumeLocalFile);
    }

    if (!FS::ensureFolderPathExists(data_path))
    {
        showFatalErrorMessage(
            u"The launcher data folder could not be created."_s,
            u"The launcher data folder could not be created.\n"
            "\n"
            "Make sure you have the right permissions to the launcher "
            "data folder and any folder needed to access it.\n"
            "(%1)\n"
            "\n"
            "The launcher cannot continue until you fix this problem."_s.arg(
                data_path));
        return;
    }
    if (!QDir::setCurrent(data_path))
    {
        showFatalErrorMessage(
            u"The launcher data folder could not be opened."_s,
            u"The launcher data folder could not be opened.\n"
            "\n"
            "Make sure you have the right permissions to the launcher "
            "data folder.\n"
            "(%1)\n"
            "\n"
            "The launcher cannot continue until you fix this problem."_s.arg(
                data_path));
        return;
    }
    if (!parsed.m_dir.isEmpty())
    {
        m_d->m_custom_data_dir = QDir::currentPath();
    }

    /*
     * Establish the mechanism for communication with an already running PolyMC
     * that uses the same data path. If there is one, tell it what the user
     * actually wanted to do and exit. We want to initialize this before logging
     * to avoid messing with the log of a potential already running copy.
     */
    {
        auto app_id =
            ApplicationId::fromPath(canonicalDataDirPath(QDir::currentPath()));

        m_d->m_peer_instance = new LocalPeer(this, app_id);
        connect(m_d->m_peer_instance, &LocalPeer::requestReceived, this,
                &Application::peerRequestReceived);
        if (m_d->m_peer_instance->isClient())
        {
            constexpr int k_peer_timeout_ms = 2000;
            constexpr int k_lock_retry_attempts = 4;
            constexpr int k_lock_retry_delay_ms = 150;

            QList<QByteArray> messages;
            ApplicationMessage primary_msg;
            const bool is_launch_forward =
                !m_d->m_instance_id_to_launch.isEmpty();
            if (!is_launch_forward)
            {
                primary_msg.command = u"activate"_s;
                messages.append(primary_msg.serialize());
                if (!m_d->m_zip_to_import.isEmpty())
                {
                    ApplicationMessage import;
                    import.command = u"import"_s;
                    import.args.insert(u"path"_s,
                                       m_d->m_zip_to_import.toString());
                    messages.append(import.serialize());
                }
            }
            else
            {
                primary_msg.command = u"launch"_s;
                primary_msg.args[u"id"_s] = m_d->m_instance_id_to_launch;
                if (!m_d->m_server_to_join.isEmpty())
                {
                    primary_msg.args[u"server"_s] = m_d->m_server_to_join;
                }
                if (!m_d->m_profile_to_use.isEmpty())
                {
                    primary_msg.args[u"profile"_s] = m_d->m_profile_to_use;
                }
                messages.append(primary_msg.serialize());
            }

            bool acquired_lock = false;
            bool connected_to_peer = false;
            qsizetype msg_index = 0;
            int attempt = 0;
            while (msg_index < messages.size() &&
                   attempt < k_lock_retry_attempts)
            {
                if (is_launch_forward)
                {
                    ApplicationMessageReply reply;
                    const auto status = sendPeerRequest(primary_msg, reply,
                                                        k_peer_timeout_ms);
                    if (status == LocalPeerRequestStatus::Ok)
                    {
                        if (!reply.ok)
                        {
                            const Cli::ExitCode code = reply.cliExitCode();
                            Cli::Output output(m_d->m_json_output,
                                               m_d->m_quiet_output);
                            output.writeError(
                                code,
                                reply.message.isEmpty()
                                    ? u"Failed to launch instance '%1'."_s.arg(
                                          m_d->m_instance_id_to_launch)
                                    : reply.message);
                            m_d->m_exit_code = code;
                            m_d->m_status = Application::Failed;
                            return;
                        }
                        connected_to_peer = true;
                        break;
                    }
                    if (status == LocalPeerRequestStatus::TimedOut &&
                        !m_d->m_peer_instance->isClient())
                    {
                        acquired_lock = true;
                        break;
                    }
                    if (status == LocalPeerRequestStatus::TimedOut)
                    {
                        // Running peer accepted the message and was slow to
                        // reply; treat as forwarded without re-sending.
                        connected_to_peer = true;
                        break;
                    }
                    if (status == LocalPeerRequestStatus::Failed)
                    {
                        Cli::Output output(m_d->m_json_output,
                                           m_d->m_quiet_output);
                        output.writeError(
                            Cli::ExitCode::GeneralFailure,
                            u"Failed to receive reply from running PolyMC "
                            "instance; the request may still have been "
                            "carried out."_s);
                        m_d->m_exit_code = Cli::ExitCode::GeneralFailure;
                        m_d->m_status = Application::Failed;
                        return;
                    }
                }
                else
                {
                    const LocalPeer::SendStatus send_status =
                        m_d->m_peer_instance->sendMessageWithStatus(
                            messages.at(msg_index), k_peer_timeout_ms);
                    if (send_status == LocalPeer::SendStatus::TimedOut &&
                        !m_d->m_peer_instance->isClient())
                    {
                        acquired_lock = true;
                        break;
                    }
                    if (send_status == LocalPeer::SendStatus::Delivered ||
                        send_status == LocalPeer::SendStatus::TimedOut)
                    {
                        ++msg_index;
                        attempt = 0;
                        if (msg_index == messages.size())
                        {
                            connected_to_peer = true;
                            break;
                        }
                        continue;
                    }
                }

                // No socket accepted the connection, or the peer closed it
                // without answering. Re-check the lock in case the previous
                // process (or a quick CLI command) just exited.
                if (!m_d->m_peer_instance->isClient())
                {
                    acquired_lock = true;
                    break;
                }

                ++attempt;
                if (attempt < k_lock_retry_attempts)
                {
                    std::this_thread::sleep_for(
                        std::chrono::milliseconds(k_lock_retry_delay_ms));
                    if (!m_d->m_peer_instance->isClient())
                    {
                        acquired_lock = true;
                        break;
                    }
                }
            }

            if (connected_to_peer)
            {
                m_d->m_status = Application::Succeeded;
                return;
            }
            if (!acquired_lock)
            {
                m_d->m_exit_code = Cli::ExitCode::AlreadyRunning;
                showFatalErrorMessage(
                    u"Another PolyMC process is already using this data folder."_s,
                    u"Another PolyMC process (such as a CLI command) is "
                    "currently using this data folder and cannot accept "
                    "launcher requests.\n"
                    "\n"
                    "Wait for it to finish and try again."_s);
                return;
            }
        }
    }

    // TODO sjljeh: reorder startup phases for efficiency?

    // init the logger
    {
        static const QString log_base =
            BuildConfig.LAUNCHER_NAME + u"-%0.log"_s;
        FS::replaceFile(log_base.arg(3), log_base.arg(4));
        FS::replaceFile(log_base.arg(2), log_base.arg(3));
        FS::replaceFile(log_base.arg(1), log_base.arg(2));
        FS::replaceFile(log_base.arg(0), log_base.arg(1));

        g_log_file = std::make_unique<QFile>(log_base.arg(0));
        if (!g_log_file->open(QIODevice::WriteOnly | QIODevice::Text |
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
                    .arg(data_path));
            return;
        }
        {
            QMutexLocker locker(&g_log_mutex);
            g_log_shutdown = false;
        }
        qInstallMessageHandler(appDebugOutput);
        qCDebug(lcLauncher) << "<> Log initialized.";
    }

    {
        qCDebug(lcLauncher)
            << BuildConfig.LAUNCHER_DISPLAYNAME << ", (c) "
            << BuildConfig.LAUNCHER_COPYRIGHT;
        qCDebug(lcLauncher) << "Version                    : "
                            << BuildConfig.printableVersionString();
        qCDebug(lcLauncher)
            << "Git commit                 : " << BuildConfig.GIT_COMMIT;
        qCDebug(lcLauncher)
            << "Git refspec                : " << BuildConfig.GIT_REFSPEC;
        if (adjusted_by.size())
        {
            qCDebug(lcLauncher)
                << "Work dir before adjustment : " << original_cwd;
            qCDebug(lcLauncher)
                << "Work dir after adjustment  : " << QDir::currentPath();
            qCDebug(lcLauncher)
                << "Adjusted by                : " << adjusted_by;
        }
        else
        {
            qCDebug(lcLauncher)
                << "Work dir                   : " << QDir::currentPath();
        }
        qCDebug(lcLauncher) << "Binary path                : " << app_bin_path;
        qCDebug(lcLauncher)
            << "Application root path      : " << m_d->m_root_path;
        if (!m_d->m_instance_id_to_launch.isEmpty())
        {
            qCDebug(lcLauncher) << "ID of instance to launch   : "
                                << m_d->m_instance_id_to_launch;
        }
        if (!m_d->m_server_to_join.isEmpty())
        {
            qCDebug(lcLauncher)
                << "Address of server to join  :" << m_d->m_server_to_join;
        }
        qCDebug(lcLauncher) << "<> Paths set.";
    }

    initCoreSubsystems(false, false);
    initGuiSubsystems();

    connect(this, &Application::aboutToQuit, this, &Application::onAboutToQuit);

    updateCapabilities();

    if (!m_d->m_instance_id_to_launch.isEmpty() &&
        !m_d->m_instances->getInstanceById(m_d->m_instance_id_to_launch))
    {
        Cli::Output output(m_d->m_json_output, m_d->m_quiet_output);
        output.writeError(
            Cli::ExitCode::NotFound,
            u"Instance '%1' not found."_s.arg(m_d->m_instance_id_to_launch));
        m_d->m_exit_code = Cli::ExitCode::NotFound;
        m_d->m_status = Application::Failed;
        return;
    }
}

QString Application::resolveDataPath(const QString& dirparam,
                                     QString& adjustedby) const
{
    if (!dirparam.isEmpty())
    {
        // the dir param. it makes multimc data path point to whatever the user
        // specified on command line
        adjustedby = u"Command line"_s;
        return dirparam;
    }

    QDir foo(FS::pathCombine(
        QStandardPaths::writableLocation(QStandardPaths::AppDataLocation),
        u".."_s));
    QString data_path = foo.absolutePath();
    adjustedby = u"Persistent data path"_s;

#ifdef Q_OS_LINUX
    // TODO: this should be removed in a future version
    // TODO: provide a migration path similar to macOS migration
    QDir bar(FS::pathCombine(QStandardPaths::writableLocation(
                                 QStandardPaths::GenericDataLocation),
                             u"polymc"_s));
    if (bar.exists())
    {
        data_path = bar.absolutePath();
        adjustedby = u"Legacy data path"_s;
    }
#endif

#ifndef Q_OS_MACOS
    if (QFile::exists(FS::pathCombine(m_d->m_root_path, u"portable.txt"_s)))
    {
        data_path = m_d->m_root_path;
        adjustedby = u"Portable data path"_s;
    }
#endif

    return data_path;
}

void Application::initHeadlessCommand(Cli::ParseResult& parsed,
                                      const QString& datapath,
                                      const QString& originalcwd)
{
    m_d->m_headless = true;
    Cli::Command* command = parsed.m_command;
    const bool changes_data = command->changesData(parsed.m_command_args);
    m_d->m_read_only = !changes_data;
    m_d->m_cli_output =
        std::make_unique<Cli::Output>(parsed.m_json, parsed.m_quiet);

    {
        QMutexLocker locker(&g_log_mutex);
        g_log_shutdown = false;
        g_cli_quiet = parsed.m_quiet;
        g_cli_allow_debug = !qEnvironmentVariableIsEmpty("QT_LOGGING_RULES");
    }
    qInstallMessageHandler(cliDebugOutput);

    QString resolved_data_dir;
    if (changes_data)
    {
        if (!FS::ensureFolderPathExists(datapath))
        {
            showFatalErrorMessage(
                u"The launcher data folder could not be created."_s, datapath);
            return;
        }
        if (!QDir::setCurrent(datapath))
        {
            showFatalErrorMessage(
                u"The launcher data folder could not be opened."_s, datapath);
            return;
        }
        resolved_data_dir = canonicalDataDirPath(QDir::currentPath());
    }
    else if (command->needsLauncherSubsystems())
    {
        if (!QFileInfo(datapath).isDir())
        {
            m_d->m_cli_output->writeError(
                Cli::ExitCode::NotFound,
                u"Launcher data folder not found: %1"_s.arg(datapath));
            m_d->m_exit_code = Cli::ExitCode::NotFound;
            m_d->m_status = Application::Failed;
            return;
        }
        if (!QDir::setCurrent(datapath))
        {
            showFatalErrorMessage(
                u"The launcher data folder could not be opened."_s, datapath);
            return;
        }
        resolved_data_dir = canonicalDataDirPath(QDir::currentPath());
    }
    else
    {
        resolved_data_dir = canonicalDataDirPath(datapath);
    }
    if (!parsed.m_dir.isEmpty())
    {
        m_d->m_custom_data_dir = resolved_data_dir;
    }

    if (!setupHeadlessPeer(command, resolved_data_dir, originalcwd,
                           parsed.m_command_args))
    {
        return;
    }

    if (command->needsLauncherSubsystems())
    {
        initCoreSubsystems(!changes_data, true);
        updateCapabilities();
    }
    connect(this, &Application::aboutToQuit, this, &Application::onAboutToQuit);

    m_d->m_cli_command = command;
    m_d->m_cli_context.m_app = this;
    m_d->m_cli_context.m_output = m_d->m_cli_output.get();
    m_d->m_cli_context.m_data_dir = resolved_data_dir;
    m_d->m_cli_context.m_original_cwd = originalcwd;
    m_d->m_cli_context.m_args = std::move(parsed.m_command_args);

    m_d->m_status = Application::Initialized;
}

bool Application::setupHeadlessPeer(Cli::Command* command,
                                    const QString& datadir,
                                    const QString& originalcwd,
                                    const Cli::ParsedCommandArgs& args)
{
    const auto app_id = ApplicationId::fromPath(datadir);
    m_d->m_peer_instance = new LocalPeer(this, app_id);

    if (!command->changesData(args))
    {
        m_d->m_cli_context.m_other_instance_running =
            m_d->m_peer_instance->isOtherInstanceRunning();
        return true;
    }

    const LocalPeer::LockStatus lock_status =
        m_d->m_peer_instance->tryAcquireLockWithStatus();
    if (lock_status == LocalPeer::LockStatus::Acquired)
    {
        m_d->m_cli_context.m_other_instance_running = false;
        return true;
    }
    if (lock_status == LocalPeer::LockStatus::Error)
    {
        m_d->m_cli_output->writeError(
            Cli::ExitCode::GeneralFailure,
            u"Failed to acquire the single-instance lock for this data "
            "folder."_s);
        m_d->m_exit_code = Cli::ExitCode::GeneralFailure;
        m_d->m_status = Application::Failed;
        return false;
    }

    if (!command->supportsForwarding())
    {
        m_d->m_cli_output->writeError(
            Cli::ExitCode::AlreadyRunning,
            u"Another PolyMC instance is already running on this data "
            "folder."_s);
        m_d->m_exit_code = Cli::ExitCode::AlreadyRunning;
        m_d->m_status = Application::Failed;
        return false;
    }

    m_d->m_read_only = true;
    if (command->needsLauncherSubsystems())
    {
        initCoreSubsystems(true, true);
        updateCapabilities();
    }

    Cli::Context forward_ctx;
    forward_ctx.m_app = this;
    forward_ctx.m_output = m_d->m_cli_output.get();
    forward_ctx.m_data_dir = datadir;
    forward_ctx.m_original_cwd = originalcwd;
    forward_ctx.m_other_instance_running = true;
    forward_ctx.m_args = args;

    const auto forward_msg = command->buildForwardMessage(forward_ctx);
    if (forward_msg.has_value())
    {
        constexpr int k_forward_timeout_ms = 2000;
        const LocalPeer::SendStatus send_status =
            m_d->m_peer_instance->sendMessageWithStatus(
                forward_msg->serialize(), k_forward_timeout_ms);
        if (send_status == LocalPeer::SendStatus::Delivered)
        {
            command->onForwarded(forward_ctx, *forward_msg);
            m_d->m_exit_code = Cli::ExitCode::Success;
            m_d->m_status = Application::Succeeded;
            return false;
        }
        Cli::ExitCode err_code = Cli::ExitCode::AlreadyRunning;
        QString err_message =
            u"Another PolyMC process is already using this data folder and "
            "cannot accept forwarded commands."_s;
        if (send_status == LocalPeer::SendStatus::TimedOut)
        {
            err_code = Cli::ExitCode::GeneralFailure;
            err_message =
                u"PolyMC did not answer in time; the request may still be "
                "carried out."_s;
        }
        else if (send_status == LocalPeer::SendStatus::PeerClosed)
        {
            err_code = Cli::ExitCode::GeneralFailure;
            err_message =
                u"PolyMC closed the connection without answering; the request "
                "may or may not have been carried out."_s;
        }
        m_d->m_cli_output->writeError(err_code, err_message);
        m_d->m_exit_code = err_code;
        m_d->m_status = Application::Failed;
        return false;
    }

    if (const auto err_code = m_d->m_cli_output->lastErrorCode();
        err_code.has_value())
    {
        m_d->m_exit_code = *err_code;
        m_d->m_status = Application::Failed;
        return false;
    }

    m_d->m_cli_output->writeError(
        Cli::ExitCode::AlreadyRunning,
        u"Another PolyMC instance is already running on this data folder."_s);
    m_d->m_exit_code = Cli::ExitCode::AlreadyRunning;
    m_d->m_status = Application::Failed;
    return false;
}

void Application::startCliCommand()
{
    if (!m_d->m_cli_command)
    {
        if (m_d->m_cli_output && !m_d->m_cli_output->lastErrorCode().has_value())
        {
            m_d->m_cli_output->writeError(Cli::ExitCode::GeneralFailure,
                                          u"No CLI command selected."_s);
        }
        onCliCommandFinished(Cli::ExitCode::GeneralFailure);
        return;
    }
    m_d->m_cli_event_loop_locker = std::make_unique<QEventLoopLocker>();
    connect(m_d->m_cli_command, &Cli::Command::finished, this,
            &Application::onCliCommandFinished, Qt::QueuedConnection);
    m_d->m_cli_command->start(m_d->m_cli_context);
}

void Application::onCliCommandFinished(Cli::ExitCode code)
{
    if (code != Cli::ExitCode::Success && m_d->m_cli_output &&
        m_d->m_cli_output->isJson() && !m_d->m_cli_output->hasJsonOutput())
    {
        m_d->m_cli_output->writeError(
            code, u"Command failed (%1)."_s.arg(Cli::exitCodeName(code)));
    }
    m_d->m_exit_code = code;
    m_d->m_status = (code == Cli::ExitCode::Success) ? Application::Succeeded
                                                     : Application::Failed;
    exit(Cli::toInt(code));
}

void Application::initCoreSubsystems(bool readonly, bool headless)
{
    m_d->m_read_only = readonly;

    // Initialize application settings
    {
        m_d->m_settings =
            std::make_shared<SettingsObject>(BuildConfig.LAUNCHER_CONFIGFILE);
        m_d->m_settings->setReadOnly(readonly);
        auto& settings_obj = m_d->m_settings;
        // Updates
        // Multiple channels are separated by spaces
        settings_obj->registerSetting(u"UpdateChannel"_s,
                                      BuildConfig.VERSION_CHANNEL);

        // Theming
        settings_obj->registerSetting(u"IconTheme"_s, u"pe_colored"_s);
        settings_obj->registerSetting(u"ApplicationTheme"_s, u"system"_s);
        settings_obj->registerSetting(u"UseSystemAccent"_s, false);
        settings_obj->registerSetting(u"DynamicAccentTinting"_s, false);

        // Remembered state
        settings_obj->registerSetting(u"LastUsedGroupForNewInstance"_s,
                                      QString());

        settings_obj->registerSetting(u"MenuBarInsteadOfToolBar"_s, false);

        QString monospace_default;
        int default_size = 11;
#ifdef Q_OS_WIN32
        monospace_default = u"Courier"_s;
        default_size = 10;
#elif defined(Q_OS_MACOS)
        monospace_default = u"Menlo"_s;
#else
        monospace_default = u"Monospace"_s;
#endif

        QString monospace_default_resolved = monospace_default;
        if (!headless)
        {
            // resolve the font so the default actually matches
            QFont console_font;
            console_font.setFamily(monospace_default);
            console_font.setStyleHint(QFont::Monospace);
            console_font.setFixedPitch(true);

            QFontInfo console_font_info(console_font);
            monospace_default_resolved = console_font_info.family();

            qCDebug(lcLauncher) << "Detected default console font:"
                                << monospace_default_resolved;
        }

        settings_obj->registerSetting(u"ConsoleFont"_s,
                                      monospace_default_resolved);
        settings_obj->registerSetting(u"ConsoleFontSize"_s, default_size);
        settings_obj->registerSetting(u"ConsoleMaxLines"_s, 100000);
        settings_obj->registerSetting(u"ConsoleOverflowStop"_s, true);

        // Folders
        settings_obj->registerSetting(u"InstanceDir"_s, u"instances"_s);
        settings_obj->registerSetting({u"CentralModsDir"_s, u"ModsDir"_s},
                                      u"mods"_s);
        settings_obj->registerSetting(u"IconsDir"_s, u"icons"_s);

        // Editors
        settings_obj->registerSetting(u"JsonEditor"_s, QString());

        // Language
        settings_obj->registerSetting(u"Language"_s, QString());

        // Console
        settings_obj->registerSetting(u"ShowConsole"_s, false);
        settings_obj->registerSetting(u"AutoCloseConsole"_s, false);
        settings_obj->registerSetting(u"ShowConsoleOnError"_s, true);
        settings_obj->registerSetting(u"LogPrePostOutput"_s, true);

        // Window Size
        settings_obj->registerSetting(
            {u"LaunchMaximized"_s, u"MCWindowMaximize"_s}, false);
        settings_obj->registerSetting(
            {u"MinecraftWinWidth"_s, u"MCWindowWidth"_s}, 854);
        settings_obj->registerSetting(
            {u"MinecraftWinHeight"_s, u"MCWindowHeight"_s}, 480);

        // Proxy Settings
        settings_obj->registerSetting(u"ProxyType"_s, u"None"_s);
        settings_obj->registerSetting({u"ProxyAddr"_s, u"ProxyHostName"_s},
                                      u"127.0.0.1"_s);
        settings_obj->registerSetting(u"ProxyPort"_s, 8080);
        settings_obj->registerSetting({u"ProxyUser"_s, u"ProxyUsername"_s},
                                      u""_s);
        settings_obj->registerSetting({u"ProxyPass"_s, u"ProxyPassword"_s},
                                      u""_s);

        // Memory
        settings_obj->registerSetting({u"MinMemAlloc"_s, u"MinMemoryAlloc"_s},
                                      512);
        settings_obj->registerSetting({u"MaxMemAlloc"_s, u"MaxMemoryAlloc"_s},
                                      4096);
        settings_obj->registerSetting(u"PermGen"_s, 128);

        // Java Settings
        settings_obj->registerSetting(u"JavaPath"_s, u""_s);
        settings_obj->registerSetting(u"JavaTimestamp"_s, 0);
        settings_obj->registerSetting(u"JavaArchitecture"_s, u""_s);
        settings_obj->registerSetting(u"JavaRealArchitecture"_s, u""_s);
        settings_obj->registerSetting(u"JavaVersion"_s, u""_s);
        settings_obj->registerSetting(u"JavaVendor"_s, u""_s);
        settings_obj->registerSetting(u"LastHostname"_s, u""_s);
        settings_obj->registerSetting(u"JvmArgs"_s, u""_s);
        settings_obj->registerSetting(u"IgnoreJavaCompatibility"_s, false);
        settings_obj->registerSetting(u"IgnoreJavaSecWarn"_s, false);
        settings_obj->registerSetting(u"IgnoreJavaWizard"_s, false);
        settings_obj->registerSetting(u"IgnoreJavaSymlinks"_s, false);
        // Launcher-managed Java: pick a fitting runtime per instance and
        // download it if missing
        settings_obj->registerSetting(u"AutomaticJava"_s, true);
        settings_obj->registerSetting(u"AutomaticJavaProvider"_s, u"mojang"_s);

        // Native library workarounds
        settings_obj->registerSetting(u"UseNativeOpenAL"_s, false);
        settings_obj->registerSetting(u"CustomOpenALPath"_s, u""_s);
        settings_obj->registerSetting(u"UseNativeGLFW"_s, false);
        settings_obj->registerSetting(u"CustomGLFWPath"_s, u""_s);
        settings_obj->registerSetting(u"UseNativeSDL"_s, false);
        settings_obj->registerSetting(u"CustomSDLPath"_s, u""_s);

        // Performance related options
        settings_obj->registerSetting(u"EnableFeralGamemode"_s, false);
        settings_obj->registerSetting(u"EnableMangoHud"_s, false);
        settings_obj->registerSetting(u"UseDiscreteGpu"_s, false);
        settings_obj->registerSetting(u"UseZink"_s, false);

        // Game time
        settings_obj->registerSetting(u"ShowGameTime"_s, true);
        settings_obj->registerSetting(u"ShowGlobalGameTime"_s, true);
        settings_obj->registerSetting(u"RecordGameTime"_s, true);

        // Alternative Yggdrasil agent
        settings_obj->registerSetting(u"UseLoki"_s, false);

        // Minecraft launch method
        settings_obj->registerSetting(u"MCLaunchMethod"_s, u"LauncherPart"_s);

        // Minecraft mods
        settings_obj->registerSetting(u"ModMetadataDisabled"_s, false);
        settings_obj->registerSetting(u"DefaultModPlatform"_s, u"modrinth"_s);
        settings_obj->registerSetting(u"IgnoreNonModrinthDownloadsWarning"_s,
                                      false);
        // Modrinth-compatible sites next to official Modrinth, as JSON
        settings_obj->registerSetting(u"ModrinthSources"_s, u"[]"_s);
        // Sent to official Modrinth's API, like the tokens of other sources
        settings_obj->registerSetting(u"ModrinthToken"_s, u""_s);

        // Minecraft offline player name
        settings_obj->registerSetting(u"LastOfflinePlayerName"_s, u""_s);

        // Wrapper command for launch
        settings_obj->registerSetting(u"WrapperCommand"_s, u""_s);

        // Custom Commands
        settings_obj->registerSetting(
            {u"PreLaunchCommand"_s, u"PreLaunchCmd"_s}, u""_s);
        settings_obj->registerSetting({u"PostExitCommand"_s, u"PostExitCmd"_s},
                                      u""_s);

        // The cat
        settings_obj->registerSetting(u"TheCat"_s, false);
        settings_obj->registerSetting(u"ShowCatButton"_s, true);
        settings_obj->registerSetting(u"CatStyle"_s, u"BackgroundCat"_s);
        settings_obj->registerSetting(u"CatPosition"_s, u"top right"_s);

        settings_obj->registerSetting(u"InstSortMode"_s, u"Name"_s);
        settings_obj->registerSetting(u"SelectedInstance"_s, QString());

        // Window state and geometry
        settings_obj->registerSetting(u"MainWindowState"_s, u""_s);
        settings_obj->registerSetting(u"MainWindowGeometry"_s, u""_s);

        settings_obj->registerSetting(u"ConsoleWindowState"_s, u""_s);
        settings_obj->registerSetting(u"ConsoleWindowGeometry"_s, u""_s);

        settings_obj->registerSetting(u"SettingsGeometry"_s, u""_s);

        settings_obj->registerSetting(u"PagedGeometry"_s, u""_s);

        settings_obj->registerSetting(u"NewInstanceGeometry"_s, u""_s);

        settings_obj->registerSetting(u"ModDownloadGeometry"_s, u""_s);

        // HACK: This code feels so stupid is there a less stupid way of doing
        // this?
        {
            settings_obj->registerSetting(u"PastebinURL"_s, u""_s);
            settings_obj->registerSetting(u"PastebinType"_s,
                                          PasteUpload::PasteType::Mclogs);
            settings_obj->registerSetting(u"PastebinCustomAPIBase"_s, u""_s);

            if (!readonly)
            {
                QString pastebin_url =
                    settings_obj->get(u"PastebinURL"_s).toString();

                bool is_default_pastebin = pastebin_url == "https://0x0.st"_L1;
                if (!pastebin_url.isEmpty() && !is_default_pastebin)
                {
                    settings_obj->set(u"PastebinType"_s,
                                      PasteUpload::PasteType::NullPointer);
                    settings_obj->set(u"PastebinCustomAPIBase"_s, pastebin_url);
                    settings_obj->reset(u"PastebinURL"_s);
                }

                bool ok;
                int pastebin_type =
                    settings_obj->get(u"PastebinType"_s).toInt(&ok);
                // If PastebinType is invalid then reset the related settings.
                if (!ok || !(PasteUpload::PasteType::First <= pastebin_type &&
                             pastebin_type <= PasteUpload::PasteType::Last))
                {
                    settings_obj->reset(u"PastebinType"_s);
                    settings_obj->reset(u"PastebinCustomAPIBase"_s);
                }
            }
        }
        // meta URL
        settings_obj->registerSetting(u"MetaURLOverride"_s, u""_s);
        // assets server, named like Prism Launcher's setting
        settings_obj->registerSetting(u"ResourceURLOverride"_s, u""_s);

        settings_obj->registerSetting(u"CloseAfterLaunch"_s, false);
        settings_obj->registerSetting(u"QuitAfterGameStop"_s, false);

        // Custom Microsoft Authentication Client ID
        settings_obj->registerSetting(u"MSAClientIDOverride"_s, u""_s);

        // Custom Flame API Key
        settings_obj->registerSetting(
            {u"FlameKeyOverride"_s, u"CFKeyOverride"_s}, u""_s);
        settings_obj->registerSetting(u"FlameKeyShouldBeFetchedOnStartup"_s,
                                      true);
        settings_obj->registerSetting(u"UserAgentOverride"_s, u""_s);
        qCDebug(lcLauncher) << "<> Settings loaded.";
    }

    // initialize network access and proxy setup
    {
        m_d->m_network = std::make_unique<QNetworkAccessManager>();

        QString proxy_type = settings()->get(u"ProxyType"_s).toString();
        QString proxy_addr = settings()->get(u"ProxyAddr"_s).toString();
        quint16 proxy_port = settings()->get(u"ProxyPort"_s).value<quint16>();
        QString proxy_user = settings()->get(u"ProxyUser"_s).toString();
        QString proxy_pass = settings()->get(u"ProxyPass"_s).toString();
        updateProxySettings(proxy_type, proxy_addr, proxy_port, proxy_user,
                            proxy_pass);
        qCDebug(lcLauncher) << "<> Network done.";
    }

    // Instance icons
    {
        const QStringList folders = {u":/icons/multimc/32x32/instances/"_s,
                                     u":/icons/multimc/50x50/instances/"_s,
                                     u":/icons/multimc/128x128/instances/"_s,
                                     u":/icons/multimc/scalable/instances/"_s};
        m_d->m_icons = std::make_unique<IconList>(
            folders, m_d->m_settings->get(u"IconsDir"_s).toString(), nullptr,
            readonly);
        connect(m_d->m_settings.get(), &SettingsObject::settingChanged, this,
                &Application::onSettingChanged);
        connect(m_d->m_icons.get(), &IconList::iconUpdated, this,
                &Application::onIconAssetUpdated);
        qCDebug(lcLauncher) << "<> Instance icons intialized.";
    }

    // initialize and load all instances
    {
        QString instance_dir =
            m_d->m_settings->get(u"InstanceDir"_s).toString();
        qCDebug(lcLauncher) << "Instance path              : " << instance_dir;
        if (FS::checkProblemticPathJava(QDir(instance_dir)))
        {
            qCWarning(lcLauncher)
                << "Your instance path contains \'!\' and this is known "
                   "to cause java problems!";
        }
        m_d->m_instances = std::make_unique<InstanceList>(
            m_d->m_settings, instance_dir, nullptr, readonly);
        connect(m_d->m_settings.get(), &SettingsObject::settingChanged,
                m_d->m_instances.get(), &InstanceList::onSettingChanged);
        qCDebug(lcLauncher) << "Loading Instances...";
        m_d->m_instances->loadList();
        qCDebug(lcLauncher) << "<> Instances loaded.";
    }

    // and accounts
    {
        m_d->m_accounts = std::make_unique<AccountList>(nullptr);
        qCDebug(lcLauncher) << "Loading accounts...";
        m_d->m_accounts->setReadOnly(readonly);
        m_d->m_accounts->setListFilePath(u"accounts.json"_s, !readonly);
        m_d->m_accounts->loadList();
        qCDebug(lcLauncher) << "<> Accounts loaded.";
    }

    // Initialize the HTTP meta cache
    m_d->m_metacache = std::make_unique<HttpMetaCache>(u"metacache"_s);
    m_d->m_metacache->setReadOnly(readonly);
    m_d->m_metacache->addBase(u"asset_indexes"_s,
                              QDir(u"assets/indexes"_s).absolutePath());
    m_d->m_metacache->addBase(u"asset_objects"_s,
                              QDir(u"assets/objects"_s).absolutePath());
    m_d->m_metacache->addBase(u"versions"_s,
                              QDir(u"versions"_s).absolutePath());
    m_d->m_metacache->addBase(u"libraries"_s,
                              QDir(u"libraries"_s).absolutePath());
    m_d->m_metacache->addBase(u"minecraftforge"_s,
                              QDir(u"mods/minecraftforge"_s).absolutePath());
    m_d->m_metacache->addBase(
        u"fmllibs"_s, QDir(u"mods/minecraftforge/libs"_s).absolutePath());
    m_d->m_metacache->addBase(u"liteloader"_s,
                              QDir(u"mods/liteloader"_s).absolutePath());
    m_d->m_metacache->addBase(u"general"_s, QDir(u"cache"_s).absolutePath());
    m_d->m_metacache->addBase(u"ATLauncherPacks"_s,
                              QDir(u"cache/ATLauncherPacks"_s).absolutePath());
    m_d->m_metacache->addBase(u"FTBPacks"_s,
                              QDir(u"cache/FTBPacks"_s).absolutePath());
    m_d->m_metacache->addBase(u"TechnicPacks"_s,
                              QDir(u"cache/TechnicPacks"_s).absolutePath());
    m_d->m_metacache->addBase(u"FlamePacks"_s,
                              QDir(u"cache/FlamePacks"_s).absolutePath());
    m_d->m_metacache->addBase(u"FlameMods"_s,
                              QDir(u"cache/FlameMods"_s).absolutePath());
    m_d->m_metacache->addBase(u"ModrinthPacks"_s,
                              QDir(u"cache/ModrinthPacks"_s).absolutePath());
    m_d->m_metacache->addBase(u"root"_s, QDir::currentPath());
    m_d->m_metacache->addBase(u"translations"_s,
                              QDir(u"translations"_s).absolutePath());
    m_d->m_metacache->addBase(u"icons"_s,
                              QDir(u"cache/icons"_s).absolutePath());
    m_d->m_metacache->addBase(u"meta"_s, QDir(u"meta"_s).absolutePath());
    m_d->m_metacache->addBase(u"authlibinjector"_s,
                              QDir(u"cache/authlibinjector"_s).absolutePath());
    m_d->m_metacache->addBase(u"loki"_s, QDir(u"cache/loki"_s).absolutePath());
    m_d->m_metacache->addBase(u"images"_s,
                              QDir(u"cache/images"_s).absolutePath());
    m_d->m_metacache->addBase(u"feed"_s, QDir(u"cache/feed"_s).absolutePath());
    m_d->m_metacache->Load();
    qCDebug(lcLauncher) << "<> Cache initialized.";

    // FIXME: what to do with these?
    m_d->m_profilers.emplace(u"jprofiler"_s,
                             std::make_unique<JProfilerFactory>());
    m_d->m_profilers.emplace(u"jvisualvm"_s,
                             std::make_unique<JVisualVMFactory>());
    for (const auto& entry : m_d->m_profilers)
    {
        entry.second->registerSettings(m_d->m_settings);
    }

    // Create the MCEdit thing... why is this here?
    {
        m_d->m_mcedit = std::make_unique<MCEditTool>(m_d->m_settings);
    }
}

void Application::initGuiSubsystems()
{
    // Cap the global pixmap cache (Qt defaults to 10 MB) so transient dialog
    // and SVG icon renders do not hoard memory indefinitely.
    QPixmapCache::setCacheLimit(2048);

    // load translations
    {
        m_d->m_translations =
            std::make_unique<TranslationsModel>(u"translations"_s);
        auto language_name_bcp47 =
            m_d->m_settings->get(u"Language"_s).toString();
        m_d->m_translations->selectLanguage(language_name_bcp47, true);
        qCDebug(lcLauncher) << "Your language is" << language_name_bcp47;
        qCDebug(lcLauncher) << "<> Translations loaded.";
    }

    // Init page provider
    {
        m_d->m_global_settings_provider = std::make_unique<GenericPageProvider>(
            "Application", QT_TRANSLATE_NOOP("Application", "Settings"));
        m_d->m_global_settings_provider->addPage<LauncherPage>();
        m_d->m_global_settings_provider->addPage<MinecraftPage>();
        m_d->m_global_settings_provider->addPage<JavaPage>();
        m_d->m_global_settings_provider->addPage<LanguagePage>();
        m_d->m_global_settings_provider->addPage<CustomCommandsPage>();
        m_d->m_global_settings_provider->addPage<ProxyPage>();
        m_d->m_global_settings_provider->addPage<ExternalToolsPage>();
        m_d->m_global_settings_provider->addPage<AccountListPage>();
        m_d->m_global_settings_provider->addPage<APIPage>();
    }

#ifndef QT_NO_ACCESSIBILITY
    QAccessible::installFactory(groupViewAccessibleFactory);
#endif /* !QT_NO_ACCESSIBILITY */

    // initialize the updater
#ifdef Q_OS_MACOS
    if (BuildConfig.UPDATER_ENABLED)
    {
        m_d->m_updater = std::make_unique<MacSparkleUpdater>();
        qCDebug(lcLauncher) << "<> Updater started.";
    }
#endif

    // Icon themes
    {
        // TODO: icon themes and instance icons do not mesh well together.
        // Rearrange and fix discrepancies! set icon theme search path!
        m_d->m_system_icon_theme = QIcon::themeName();
        auto search_paths = QIcon::themeSearchPaths();
        search_paths.append(u"iconthemes"_s);
        QIcon::setThemeSearchPaths(search_paths);
        qCDebug(lcLauncher) << "<> Icon themes initialized.";
    }

    // Initialize widget themes
    {
        insertTheme(Theme::system());
        insertTheme(Theme::bright());
        insertTheme(Theme::dark());
        insertTheme(Theme::oled(Theme::OledVariant::Native));
        if (Theme::hasNativeWin11Style())
        {
            insertTheme(Theme::oled(Theme::OledVariant::Fusion));
        }
        qCDebug(lcLauncher) << "<> Widget themes initialized.";
    }

    // now we have network, download translation updates when needed
    if (m_d->m_translations->needsStartupIndexDownload())
    {
        m_d->m_translations->downloadIndex();
    }

#ifdef Q_OS_MACOS
    connect(this, &Application::clickedOnDock, this,
            &Application::showMainWindow);
#endif

    {
        setIconTheme(settings()->get(u"IconTheme"_s).toString());
        qCDebug(lcLauncher) << "<> Icon theme set.";
        setApplicationTheme(settings()->get(u"ApplicationTheme"_s).toString(),
                            true);
        qCDebug(lcLauncher) << "<> Application theme set.";
    }

    if (const QStyleHints* hints = QGuiApplication::styleHints())
    {
        connect(hints, &QStyleHints::colorSchemeChanged, this,
                &Application::onSystemColorSchemeChanged);
#if QT_VERSION >= QT_VERSION_CHECK(6, 10, 0)
        if (const QAccessibilityHints* accessibility = hints->accessibility())
        {
            connect(accessibility,
                    &QAccessibilityHints::contrastPreferenceChanged, this,
                    &Application::onContrastPreferenceChanged);
        }
#endif
    }
    connect(this, &QGuiApplication::focusWindowChanged, this,
            &Application::onFocusWindowChanged);
}

void Application::start()
{
    if (m_d->m_headless)
    {
        startCliCommand();
        return;
    }

    QEventLoopLocker startup_lock;
    if (createSetupWizard())
    {
        return;
    }

    performMainStartupAction();
}

void Application::onSettingChanged(const QString& id, const QVariant& value)
{
    if (id == "IconsDir"_L1 && m_d->m_icons)
    {
        AssetColorSampler::clearCache();
        m_d->m_icons->directoryChanged(value.toString());
    }
}

void Application::onIconAssetUpdated(const QString& key)
{
    AssetColorSampler::invalidate(u"instance:"_s + key);
}

void Application::insertTheme(Theme theme)
{
    const QString id = theme.id();
    m_d->m_themes.insert_or_assign(id, std::move(theme));
}

void Application::onAboutToQuit()
{
    if (!m_d->m_read_only)
    {
        // Save any remaining instance and cache state while everything is intact.
        if (m_d->m_instances)
        {
            m_d->m_instances->saveNow();
        }
        if (m_d->m_metacache)
        {
            m_d->m_metacache->SaveNow();
        }
    }

    // Tear down windows and high-level models before QCoreApplication::exec()
    // runs execCleanup(), so Qt flushes any remaining deleteLater() tasks
    // while metacache, network, and settings are still alive.
    cleanupUiAndModels();

    {
        QMutexLocker locker(&g_log_mutex);
        if (g_log_file && g_log_file->isOpen())
        {
            g_log_file->flush();
        }
    }
}

void Application::cleanupUiAndModels()
{
    m_d->m_pending_messages.clear();
    m_d->m_deferred_peer_actions.clear();
    m_d->m_cli_command = nullptr;
    m_d->m_cli_registry.reset();
    m_d->m_cli_output.reset();
    m_d->m_cli_event_loop_locker.reset();

    m_d->m_setup_wizard.reset();
    m_d->m_main_window.reset();

    auto extras = std::move(m_d->m_instance_extras);
    for (auto& entry : extras)
    {
        delete entry.second.m_window.data();
    }
    extras.clear();

    m_d->m_instances.reset();
    m_d->m_accounts.reset();
    m_d->m_metadata_index.reset();
    m_d->m_javalist.reset();
    m_d->m_translations.reset();
    m_d->m_icons.reset();
}

bool Application::isJavaSetupRequired()
{
    bool ignore_java_wizard =
        m_d->m_settings->get(u"IgnoreJavaWizard"_s).toBool();
    if (ignore_java_wizard)
    {
        return false;
    }
    // the launcher downloads Java on its own, nothing to set up
    if (m_d->m_settings->get(u"AutomaticJava"_s).toBool())
    {
        return false;
    }
    QString curr_hostname = QHostInfo::localHostName();
    QString prev_hostname = settings()->get(u"LastHostname"_s).toString();
    if (curr_hostname != prev_hostname)
    {
        settings()->set(u"LastHostname"_s, curr_hostname);
        return true;
    }
    QString current_java_path = settings()->get(u"JavaPath"_s).toString();
    QString canonical_java_path = FS::resolveExecutable(current_java_path);
    if (canonical_java_path.isNull())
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
    bool java_setup_required = isJavaSetupRequired();
    bool language_setup_required = isLanguageSetupRequired();
    bool pastebin_setup_required = settings()->get(u"PastebinURL"_s) != ""_L1;

    if (java_setup_required || language_setup_required ||
        pastebin_setup_required)
    {
        m_d->m_setup_wizard = std::make_unique<SetupWizard>(nullptr);
        if (language_setup_required)
        {
            m_d->m_setup_wizard->addPage(
                new LanguageWizardPage(m_d->m_setup_wizard.get()));
        }

        if (java_setup_required)
        {
            m_d->m_setup_wizard->addPage(
                new JavaWizardPage(m_d->m_setup_wizard.get()));
        }

        if (language_setup_required && m_d->m_accounts->count() == 0 &&
            (m_d->m_capabilities & Application::SupportsMSA))
        {
            m_d->m_setup_wizard->addPage(
                new LoginWizardPage(m_d->m_setup_wizard.get()));
        }

        if (pastebin_setup_required)
        {
            m_d->m_setup_wizard->addPage(
                new PasteWizardPage(m_d->m_setup_wizard.get()));
        }
        connect(m_d->m_setup_wizard.get(), &QDialog::finished, this,
                &Application::setupWizardFinished);
        m_d->m_setup_wizard->show();
        return true;
    }
    return false;
}

bool Application::event(QEvent* event)
{
    if (event->type() == QEvent::Quit && m_d && m_d->m_setup_wizard)
    {
        m_d->m_setup_wizard->disconnect(this);
    }
    if (event->type() == QEvent::ThemeChange && m_d && !m_d->m_headless &&
        !m_d->m_applying_theme && !m_d->m_system_theme_refresh_pending)
    {
        m_d->m_system_theme_refresh_pending = true;
        QTimer::singleShot(0, this, &Application::onSystemThemeChanged);
    }
#ifdef Q_OS_MACOS
    if (event->type() == QEvent::ApplicationStateChange)
    {
        auto ev = static_cast<QApplicationStateChangeEvent*>(event);

        if (m_d->m_prev_app_state == Qt::ApplicationActive &&
            ev->applicationState() == Qt::ApplicationActive)
        {
            Q_EMIT clickedOnDock();
        }
        m_d->m_prev_app_state = ev->applicationState();
    }
#endif
    return QApplication::event(event);
}

void Application::setupWizardFinished(int status)
{
    qCDebug(lcLauncher) << "Wizard result =" << status;
    if (m_d->m_setup_wizard)
    {
        m_d->m_setup_wizard.release()->deleteLater();
    }
    performMainStartupAction();
}

void Application::performMainStartupAction()
{
    m_d->m_status = Application::Initialized;

    do
    {
        if (m_d->m_instance_id_to_launch.isEmpty())
        {
            break;
        }
        auto inst = instances()->getInstanceById(m_d->m_instance_id_to_launch);
        if (!inst)
        {
            break;
        }
        MinecraftServerTargetPtr target_server = nullptr;
        MinecraftAccountPtr minecraft_account = nullptr;

        qCDebug(lcLauncher)
            << "<> Instance" << m_d->m_instance_id_to_launch << "launching";
        if (!m_d->m_server_to_join.isEmpty())
        {
            const auto server_res =
                MinecraftServerTarget::parseStrict(m_d->m_server_to_join);
            if (!server_res)
            {
                qCWarning(lcLauncher)
                    << "Ignoring invalid server address:"
                    << m_d->m_server_to_join << server_res.error();
            }
            else
            {
                target_server =
                    std::make_shared<MinecraftServerTarget>(server_res.value());
                qCDebug(lcLauncher) << "   Launching with server"
                                    << m_d->m_server_to_join;
            }
        }

        if (!m_d->m_profile_to_use.isEmpty())
        {
            const auto account_res = LaunchController::resolveAccount(
                *accounts(), m_d->m_profile_to_use);
            if (!account_res)
            {
                const auto code = account_res.error().kind ==
                                          LaunchController::AccountLookupError::
                                              Ambiguous
                                      ? Cli::ExitCode::UsageError
                                      : Cli::ExitCode::NotFound;
                Cli::Output output(m_d->m_json_output, m_d->m_quiet_output);
                output.writeError(code, account_res.error().message);
                m_d->m_exit_code = code;
                m_d->m_status = Application::Failed;
                exit(Cli::toInt(code));
                return;
            }
            minecraft_account = account_res.value();
            qCDebug(lcLauncher) << "   Launching with account"
                                << m_d->m_profile_to_use;
        }

        QMetaObject::invokeMethod(this,
                                  &Application::startDeferredAccountRefresh,
                                  Qt::QueuedConnection);
        launch(inst, true, false, nullptr, target_server, minecraft_account);
        if (!m_d->m_pending_messages.isEmpty())
        {
            QTimer::singleShot(0, this, &Application::processPendingMessages);
        }
        return;
    } while (0);

    const bool prefer_startup_flame_fetch =
        m_d->m_settings->get(u"FlameKeyShouldBeFetchedOnStartup"_s).toBool();
    do
    {
        if (BuildConfig.FLAME_API_KEY_API_URL.isEmpty() ||
            !prefer_startup_flame_fetch ||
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
        QString flame_api_key = GuiUtil::fetchFlameKey();
        if (flame_api_key.isEmpty())
        {
            break;
        }
        m_d->m_settings->set(u"FlameKeyOverride"_s, flame_api_key);
        updateCapabilities();
    } while (0);
    if (prefer_startup_flame_fetch)
    {
        m_d->m_settings->set(u"FlameKeyShouldBeFetchedOnStartup"_s, false);
    }

    if (!m_d->m_main_window)
    {
        // normal main window
        showMainWindow();
        qCDebug(lcLauncher) << "<> Main window shown.";
    }
    if (!m_d->m_zip_to_import.isEmpty())
    {
        qCDebug(lcLauncher)
            << "<> Importing instance from zip:" << m_d->m_zip_to_import;
        m_d->m_main_window->droppedURLs({m_d->m_zip_to_import});
    }
    if (!m_d->m_pending_messages.isEmpty())
    {
        QTimer::singleShot(0, this, &Application::processPendingMessages);
    }
    {
        QMutexLocker locker(&g_log_mutex);
        if (g_log_file && g_log_file->isOpen())
        {
            g_log_file->flush();
        }
    }
}

void Application::showFatalErrorMessage(const QString& title,
                                        const QString& content)
{
    m_d->m_status = Application::Failed;
    if (m_d->m_exit_code == Cli::ExitCode::Success)
    {
        m_d->m_exit_code = Cli::ExitCode::GeneralFailure;
    }
    if (m_d->m_headless || m_d->m_json_output ||
        QGuiApplication::platformName() == "offscreen"_L1)
    {
        const QString message =
            title.isEmpty() ? content : (title + u"\n"_s + content);
        if (m_d->m_cli_output)
        {
            m_d->m_cli_output->writeError(m_d->m_exit_code, message);
        }
        else
        {
            Cli::Output output(m_d->m_json_output, m_d->m_quiet_output);
            output.writeError(m_d->m_exit_code, message);
        }
        return;
    }
    QMessageBox dialog(QMessageBox::Critical, title, content, QMessageBox::Ok);
    dialog.setTextInteractionFlags(Qt::TextBrowserInteraction);
    dialog.exec();
}

Application::~Application()
{
#if defined Q_OS_WIN32
    const bool detach_console = m_d && m_d->m_console_attached;
    const bool close_stdout = m_d && m_d->m_reopened_stdout;
    const bool close_stdin = m_d && m_d->m_reopened_stdin;
    const bool close_stderr = m_d && m_d->m_reopened_stderr;
#endif
    cleanupUiAndModels();
    m_d.reset();

    // Shut down logger by setting the logger function to nothing
    qInstallMessageHandler(nullptr);
    {
        QMutexLocker locker(&g_log_mutex);
        g_log_shutdown = true;
        if (g_log_file)
        {
            g_log_file->flush();
            g_log_file->close();
            g_log_file.reset();
        }
    }

#if defined Q_OS_WIN32
    // Detach from Windows console, closing only streams we reopened.
    if (detach_console)
    {
        std::fflush(stdout);
        std::fflush(stderr);
        if (close_stdout)
        {
            std::fclose(stdout);
        }
        if (close_stdin)
        {
            std::fclose(stdin);
        }
        if (close_stderr)
        {
            std::fclose(stderr);
        }
        FreeConsole();
    }
#endif
}

namespace ApplicationPeerDetail
{
ApplicationMessageReply makeReply(bool ok, Cli::ExitCode code, QString message)
{
    return ApplicationMessageReply{ok, Cli::toInt(code), std::move(message)};
}

bool hasUnexpectedKeys(const QMap<QString, QString>& args,
                       std::initializer_list<QLatin1StringView> allowed,
                       QString& bad_key)
{
    for (auto it = args.constBegin(); it != args.constEnd(); ++it)
    {
        bool ok = false;
        for (const auto key : allowed)
        {
            if (it.key() == key)
            {
                ok = true;
                break;
            }
        }
        if (!ok)
        {
            bad_key = it.key();
            return true;
        }
    }
    return false;
}

bool resolveRunningPeerInstance(InstanceList& instances,
                                const QMap<QString, QString>& args,
                                QLatin1StringView cmd_name,
                                InstancePtr& out_instance, QString& out_id,
                                ApplicationMessageReply& out_error)
{
    QString bad_key;
    if (hasUnexpectedKeys(args, {"id"_L1}, bad_key))
    {
        out_error = makeReply(
            false, Cli::ExitCode::UsageError,
            u"Unexpected argument '%1' for '%2'."_s.arg(bad_key, cmd_name));
        return false;
    }
    out_id = args.value(u"id"_s);
    if (out_id.isEmpty())
    {
        out_error = makeReply(
            false, Cli::ExitCode::UsageError,
            u"Command '%1' requires an instance ID."_s.arg(cmd_name));
        return false;
    }
    out_instance = instances.getInstanceById(out_id);
    if (!out_instance)
    {
        out_error = makeReply(false, Cli::ExitCode::NotFound,
                              u"Instance '%1' not found."_s.arg(out_id));
        return false;
    }
    if (!out_instance->isRunning())
    {
        out_error = makeReply(false, Cli::ExitCode::GeneralFailure,
                              u"Instance '%1' is not running."_s.arg(out_id));
        return false;
    }
    return true;
}

Cli::ExitCode exitCodeFromFailureKind(
    LaunchController::FailureKind kind) noexcept
{
    switch (kind)
    {
        case LaunchController::FailureKind::None:
        case LaunchController::FailureKind::Launch:
            return Cli::ExitCode::LaunchFailure;
        case LaunchController::FailureKind::Authentication:
            return Cli::ExitCode::AuthFailure;
        case LaunchController::FailureKind::Network:
            return Cli::ExitCode::NetworkFailure;
        case LaunchController::FailureKind::UserActionNeeded:
            return Cli::ExitCode::UserActionNeeded;
    }
    return Cli::ExitCode::LaunchFailure;
}
}  // namespace ApplicationPeerDetail

LocalPeerRequestStatus Application::sendPeerRequest(
    const ApplicationMessage& message, ApplicationMessageReply& reply,
    int timeout_ms) const
{
    if (!m_d || !m_d->m_peer_instance)
    {
        return LocalPeerRequestStatus::NotConnected;
    }
    QByteArray raw_reply;
    const auto status = m_d->m_peer_instance->sendRequestToExisting(
        message.serialize(), raw_reply, timeout_ms);
    if (status != LocalPeerRequestStatus::Ok)
    {
        return status;
    }
    if (const auto parsed = reply.parse(raw_reply); !parsed)
    {
        qCWarning(lcLauncher)
            << "Received malformed reply from running PolyMC:"
            << parsed.error();
        return LocalPeerRequestStatus::Failed;
    }
    return LocalPeerRequestStatus::Ok;
}

void Application::peerRequestReceived(const QByteArray& message,
                                      QByteArray* reply)
{
    const ApplicationMessageReply response = handlePeerMessage(message);
    if (reply)
    {
        *reply = response.serialize();
    }
}

ApplicationMessageReply Application::handlePeerMessage(
    const QByteArray& raw_message)
{
    using namespace ApplicationPeerDetail;

    ApplicationMessage received;
    if (const auto res = received.parse(raw_message); !res)
    {
        qCWarning(lcLauncher) << "Received an invalid message:" << res.error();
        return makeReply(false, Cli::ExitCode::UsageError,
                         u"Invalid message: %1"_s.arg(res.error()));
    }

    const QString& command = received.command;
    if (status() != Initialized)
    {
        if (command == "activate"_L1)
        {
            QString bad_key;
            if (hasUnexpectedKeys(received.args, {}, bad_key))
            {
                return makeReply(
                    false, Cli::ExitCode::UsageError,
                    u"Unexpected argument '%1' for 'activate'."_s.arg(bad_key));
            }
        }
        else if (command == "import"_L1)
        {
            QString bad_key;
            if (hasUnexpectedKeys(received.args, {"path"_L1}, bad_key))
            {
                return makeReply(
                    false, Cli::ExitCode::UsageError,
                    u"Unexpected argument '%1' for 'import'."_s.arg(bad_key));
            }
            if (received.args.value(u"path"_s).isEmpty())
            {
                return makeReply(
                    false, Cli::ExitCode::UsageError,
                    u"Import command requires a non-empty 'path' argument."_s);
            }
        }
        else if (command == "launch"_L1)
        {
            QString bad_key;
            if (hasUnexpectedKeys(received.args,
                                  {"id"_L1, "server"_L1, "profile"_L1,
                                   "mode"_L1, "offlineName"_L1,
                                   "noninteractive"_L1},
                                  bad_key))
            {
                return makeReply(
                    false, Cli::ExitCode::UsageError,
                    u"Unexpected argument '%1' for 'launch'."_s.arg(bad_key));
            }
            if (received.args.value(u"id"_s).isEmpty())
            {
                return makeReply(false, Cli::ExitCode::UsageError,
                                 u"Launch command requires an instance ID."_s);
            }
            const QString mode = received.args.value(u"mode"_s, u"online"_s);
            if (mode != "online"_L1 && mode != "offline"_L1 &&
                mode != "demo"_L1)
            {
                return makeReply(false, Cli::ExitCode::UsageError,
                                 u"Invalid launch mode '%1'."_s.arg(mode));
            }
            bool noninteractive = false;
            if (received.args.contains(u"noninteractive"_s))
            {
                const QString raw_ni = received.args.value(u"noninteractive"_s);
                if (raw_ni == "true"_L1)
                {
                    noninteractive = true;
                }
                else if (raw_ni != "false"_L1)
                {
                    return makeReply(
                        false, Cli::ExitCode::UsageError,
                        u"Invalid 'noninteractive' value '%1' (expected "
                        "'true' or 'false')."_s.arg(raw_ni));
                }
            }
            if (received.args.contains(u"offlineName"_s))
            {
                if (mode == "online"_L1)
                {
                    return makeReply(false, Cli::ExitCode::UsageError,
                                     u"offlineName can only be used in offline "
                                     "or demo mode."_s);
                }
                if (!noninteractive)
                {
                    return makeReply(
                        false, Cli::ExitCode::UsageError,
                        u"offlineName requires noninteractive=true."_s);
                }
                if (const auto res =
                        LaunchController::validateOfflinePlayerName(
                            received.args.value(u"offlineName"_s));
                    !res)
                {
                    return makeReply(false, Cli::ExitCode::UsageError,
                                     res.error());
                }
            }
            const QString server = received.args.value(u"server"_s);
            if (!server.isEmpty())
            {
                if (const auto server_res =
                        MinecraftServerTarget::parseStrict(server);
                    !server_res)
                {
                    return makeReply(
                        false, Cli::ExitCode::UsageError,
                        u"Invalid server address: %1"_s.arg(
                            server_res.error()));
                }
            }
            if (noninteractive)
            {
                qCDebug(lcLauncher)
                    << "Received peer command" << command
                    << "while still initializing; rejecting.";
                return makeReply(false, Cli::ExitCode::AlreadyRunning,
                                 u"PolyMC is still initializing."_s);
            }
        }
        else if (command == "kill"_L1 || command == "pause"_L1 ||
                 command == "resume"_L1)
        {
            QString bad_key;
            if (hasUnexpectedKeys(received.args, {"id"_L1}, bad_key))
            {
                return makeReply(
                    false, Cli::ExitCode::UsageError,
                    u"Unexpected argument '%1' for '%2'."_s.arg(bad_key,
                                                                command));
            }
            if (received.args.value(u"id"_s).isEmpty())
            {
                return makeReply(
                    false, Cli::ExitCode::UsageError,
                    u"Command '%1' requires an instance ID."_s.arg(command));
            }
            qCDebug(lcLauncher)
                << "Received peer command" << command
                << "while still initializing; rejecting.";
            return makeReply(false, Cli::ExitCode::AlreadyRunning,
                             u"PolyMC is still initializing."_s);
        }
        else
        {
            qCWarning(lcLauncher) << "Received invalid message" << raw_message;
            return makeReply(false, Cli::ExitCode::UsageError,
                             u"Unknown peer command '%1'."_s.arg(command));
        }
        qCDebug(lcLauncher) << "Received message" << raw_message
                            << "while still initializing; queuing until "
                               "startup finishes.";
        m_d->m_pending_messages.append(raw_message);
        return makeReply(true, Cli::ExitCode::Success,
                         u"Queued until PolyMC finishes initializing."_s);
    }
    if (command == "activate"_L1)
    {
        QString bad_key;
        if (hasUnexpectedKeys(received.args, {}, bad_key))
        {
            return makeReply(
                false, Cli::ExitCode::UsageError,
                u"Unexpected argument '%1' for 'activate'."_s.arg(bad_key));
        }
        showMainWindow();
        return makeReply(true, Cli::ExitCode::Success,
                         u"Activated PolyMC window."_s);
    }
    if (command == "import"_L1)
    {
        QString bad_key;
        if (hasUnexpectedKeys(received.args, {"path"_L1}, bad_key))
        {
            return makeReply(
                false, Cli::ExitCode::UsageError,
                u"Unexpected argument '%1' for 'import'."_s.arg(bad_key));
        }
        const QString path = received.args.value(u"path"_s);
        if (path.isEmpty())
        {
            qCWarning(lcLauncher) << "Received" << command
                                  << "message without a zip path/URL.";
            return makeReply(
                false, Cli::ExitCode::UsageError,
                u"Import command requires a non-empty 'path' argument."_s);
        }
        ApplicationPrivate::DeferredPeerAction action;
        action.m_kind = ApplicationPrivate::DeferredPeerAction::Kind::Import;
        action.m_import_url = QUrl(path);
        m_d->m_deferred_peer_actions.append(std::move(action));
        QMetaObject::invokeMethod(this, &Application::processDeferredPeerActions,
                                  Qt::QueuedConnection);
        return makeReply(true, Cli::ExitCode::Success,
                         u"Started import for '%1'."_s.arg(path));
    }
    if (command == "launch"_L1)
    {
        return handlePeerLaunch(received.args);
    }
    if (command == "kill"_L1)
    {
        return handlePeerKill(received.args);
    }
    if (command == "pause"_L1)
    {
        return handlePeerPause(received.args);
    }
    if (command == "resume"_L1)
    {
        return handlePeerResume(received.args);
    }

    qCWarning(lcLauncher) << "Received invalid message" << raw_message;
    return makeReply(false, Cli::ExitCode::UsageError,
                     u"Unknown peer command '%1'."_s.arg(command));
}

ApplicationMessageReply Application::handlePeerLaunch(
    const QMap<QString, QString>& args)
{
    using namespace ApplicationPeerDetail;

    QString bad_key;
    if (hasUnexpectedKeys(args,
                          {"id"_L1, "server"_L1, "profile"_L1, "mode"_L1,
                           "offlineName"_L1, "noninteractive"_L1},
                          bad_key))
    {
        return makeReply(
            false, Cli::ExitCode::UsageError,
            u"Unexpected argument '%1' for 'launch'."_s.arg(bad_key));
    }

    const QString id = args.value(u"id"_s);
    if (id.isEmpty())
    {
        qCWarning(lcLauncher)
            << "Launch command called without an instance ID...";
        return makeReply(false, Cli::ExitCode::UsageError,
                         u"Launch command requires an instance ID."_s);
    }

    const InstancePtr instance = instances()->getInstanceById(id);
    if (!instance)
    {
        qCWarning(lcLauncher) << "Launch command requires a valid instance ID."
                              << id << "resolves to nothing.";
        return makeReply(false, Cli::ExitCode::NotFound,
                         u"Instance '%1' not found."_s.arg(id));
    }

    const QString mode = args.value(u"mode"_s, u"online"_s);
    if (mode != "online"_L1 && mode != "offline"_L1 && mode != "demo"_L1)
    {
        return makeReply(false, Cli::ExitCode::UsageError,
                         u"Invalid launch mode '%1'."_s.arg(mode));
    }
    const bool online = (mode == "online"_L1);
    const bool demo = (mode == "demo"_L1);

    bool noninteractive = false;
    if (args.contains(u"noninteractive"_s))
    {
        const QString raw_ni = args.value(u"noninteractive"_s);
        if (raw_ni == "true"_L1)
        {
            noninteractive = true;
        }
        else if (raw_ni != "false"_L1)
        {
            return makeReply(
                false, Cli::ExitCode::UsageError,
                u"Invalid 'noninteractive' value '%1' (expected 'true' or "
                "'false')."_s.arg(raw_ni));
        }
    }

    const QString offline_name = args.value(u"offlineName"_s);
    if (args.contains(u"offlineName"_s))
    {
        if (online)
        {
            return makeReply(
                false, Cli::ExitCode::UsageError,
                u"offlineName can only be used in offline or demo mode."_s);
        }
        if (!noninteractive)
        {
            return makeReply(
                false, Cli::ExitCode::UsageError,
                u"offlineName requires noninteractive=true."_s);
        }
        if (const auto res =
                LaunchController::validateOfflinePlayerName(offline_name);
            !res)
        {
            return makeReply(false, Cli::ExitCode::UsageError, res.error());
        }
    }

    MinecraftServerTargetPtr server_target = nullptr;
    const QString server = args.value(u"server"_s);
    if (!server.isEmpty())
    {
        const auto server_res = MinecraftServerTarget::parseStrict(server);
        if (!server_res)
        {
            return makeReply(
                false, Cli::ExitCode::UsageError,
                u"Invalid server address: %1"_s.arg(server_res.error()));
        }
        server_target =
            std::make_shared<MinecraftServerTarget>(server_res.value());
    }

    MinecraftAccountPtr target_account;
    const QString profile = args.value(u"profile"_s);
    if (!profile.isEmpty())
    {
        const auto acc_res =
            LaunchController::resolveAccount(*accounts(), profile);
        if (!acc_res)
        {
            const auto code =
                acc_res.error().kind ==
                        LaunchController::AccountLookupError::Ambiguous
                    ? Cli::ExitCode::UsageError
                    : Cli::ExitCode::NotFound;
            qCWarning(lcLauncher) << acc_res.error().message;
            return makeReply(false, code, acc_res.error().message);
        }
        target_account = acc_res.value();
    }

    if (noninteractive)
    {
        const auto preflight = LaunchController::validateNonInteractiveLaunch(
            *instance, accounts(), target_account, online, demo, offline_name);
        if (!preflight)
        {
            const auto code =
                preflight.error().already_running
                    ? Cli::ExitCode::AlreadyRunning
                    : exitCodeFromFailureKind(preflight.error().failure_kind);
            return makeReply(false, code, preflight.error().message);
        }
        target_account = preflight.value();
    }

    if (!noninteractive)
    {
        if (!instance->canLaunch() && !instance->isRunning() &&
            !instance->canEdit())
        {
            return makeReply(
                false, Cli::ExitCode::LaunchFailure,
                u"Failed to start launch for instance '%1'."_s.arg(id));
        }
        if (instance->canLaunch())
        {
            const auto extras_it = m_d->m_instance_extras.find(instance->id());
            if (extras_it != m_d->m_instance_extras.end() &&
                extras_it->second.m_controller)
            {
                return makeReply(
                    false, Cli::ExitCode::LaunchFailure,
                    u"Failed to start launch for instance '%1'."_s.arg(id));
            }
        }
        ApplicationPrivate::DeferredPeerAction action;
        action.m_kind = ApplicationPrivate::DeferredPeerAction::Kind::Launch;
        action.m_instance = instance;
        action.m_online = online;
        action.m_demo = demo;
        action.m_server_target = server_target;
        action.m_account = target_account;
        m_d->m_deferred_peer_actions.append(std::move(action));
        QMetaObject::invokeMethod(this, &Application::processDeferredPeerActions,
                                  Qt::QueuedConnection);
        return makeReply(true, Cli::ExitCode::Success,
                         u"Launched instance '%1'."_s.arg(id));
    }

    {
        const auto extras_it = m_d->m_instance_extras.find(instance->id());
        if (extras_it != m_d->m_instance_extras.end() &&
            extras_it->second.m_controller)
        {
            return makeReply(
                false, Cli::ExitCode::AlreadyRunning,
                u"Instance '%1' is already launching."_s.arg(id));
        }
    }

    m_d->m_starting_controller_error.clear();
    m_d->m_starting_controller_failure_kind =
        LaunchController::FailureKind::None;
    if (!launchConfigured(instance, online, demo, nullptr, server_target,
                          target_account, offline_name, noninteractive))
    {
        if (!m_d->m_starting_controller_error.isEmpty())
        {
            const auto code =
                exitCodeFromFailureKind(m_d->m_starting_controller_failure_kind);
            return makeReply(false, code, m_d->m_starting_controller_error);
        }
        return makeReply(
            false, Cli::ExitCode::LaunchFailure,
            u"Failed to start launch for instance '%1'."_s.arg(id));
    }
    return makeReply(true, Cli::ExitCode::Success,
                     u"Launched instance '%1'."_s.arg(id));
}

void Application::processDeferredPeerActions()
{
    if (!m_d || status() != Initialized ||
        m_d->m_deferred_peer_actions.isEmpty())
    {
        return;
    }
    const ApplicationPrivate::DeferredPeerAction action =
        m_d->m_deferred_peer_actions.takeFirst();
    if (action.m_kind == ApplicationPrivate::DeferredPeerAction::Kind::Import)
    {
        showMainWindow()->droppedURLs({action.m_import_url});
    }
    else
    {
        launchConfigured(action.m_instance, action.m_online, action.m_demo,
                         nullptr, action.m_server_target, action.m_account,
                         QString(), false);
    }
}

ApplicationMessageReply Application::handlePeerKill(
    const QMap<QString, QString>& args)
{
    using namespace ApplicationPeerDetail;

    InstancePtr instance;
    QString id;
    ApplicationMessageReply err;
    if (!resolveRunningPeerInstance(*instances(), args, "kill"_L1, instance, id,
                                    err))
    {
        return err;
    }
    if (!killNow(instance))
    {
        return makeReply(false, Cli::ExitCode::LaunchFailure,
                         u"Failed to kill instance '%1'."_s.arg(id));
    }
    return makeReply(true, Cli::ExitCode::Success,
                     u"Killed instance '%1'."_s.arg(id));
}

ApplicationMessageReply Application::handlePeerPause(
    const QMap<QString, QString>& args)
{
    using namespace ApplicationPeerDetail;

    InstancePtr instance;
    QString id;
    ApplicationMessageReply err;
    if (!resolveRunningPeerInstance(*instances(), args, "pause"_L1, instance,
                                    id, err))
    {
        return err;
    }
    if (instance->isSuspended())
    {
        return makeReply(false, Cli::ExitCode::GeneralFailure,
                         u"Instance '%1' is already paused."_s.arg(id));
    }
    auto* launch_task = instance->getLaunchTask();
    if (!launch_task || !launch_task->canSuspend())
    {
        return makeReply(
            false, Cli::ExitCode::GeneralFailure,
            u"Instance '%1' cannot be paused right now."_s.arg(id));
    }
    if (!launch_task->suspend())
    {
        return makeReply(false, Cli::ExitCode::LaunchFailure,
                         u"Failed to pause instance '%1'."_s.arg(id));
    }
    return makeReply(true, Cli::ExitCode::Success,
                     u"Paused instance '%1'."_s.arg(id));
}

ApplicationMessageReply Application::handlePeerResume(
    const QMap<QString, QString>& args)
{
    using namespace ApplicationPeerDetail;

    InstancePtr instance;
    QString id;
    ApplicationMessageReply err;
    if (!resolveRunningPeerInstance(*instances(), args, "resume"_L1, instance,
                                    id, err))
    {
        return err;
    }
    if (!instance->isSuspended())
    {
        return makeReply(false, Cli::ExitCode::GeneralFailure,
                         u"Instance '%1' is not paused."_s.arg(id));
    }
    auto* launch_task = instance->getLaunchTask();
    if (!launch_task || !launch_task->resume())
    {
        return makeReply(false, Cli::ExitCode::LaunchFailure,
                         u"Failed to resume instance '%1'."_s.arg(id));
    }
    return makeReply(true, Cli::ExitCode::Success,
                     u"Resumed instance '%1'."_s.arg(id));
}

void Application::processPendingMessages()
{
    if (status() != Initialized || m_d->m_pending_messages.isEmpty())
    {
        return;
    }
    const QList<QByteArray> queued = std::move(m_d->m_pending_messages);
    m_d->m_pending_messages.clear();
    for (const QByteArray& msg : queued)
    {
        static_cast<void>(handlePeerMessage(msg));
    }
}

std::shared_ptr<SettingsObject> Application::settings() const
{
    return m_d->m_settings;
}

qint64 Application::timeSinceStart() const
{
    return g_start_time.isValid() ? g_start_time.elapsed() : 0;
}

ExternalUpdater* Application::updater() const
{
    return m_d->m_updater.get();
}

TranslationsModel* Application::translations()
{
    return m_d->m_translations.get();
}

JavaInstallList* Application::javalist()
{
    if (!m_d->m_javalist)
    {
        m_d->m_javalist = std::make_unique<JavaInstallList>();
    }
    return m_d->m_javalist.get();
}

InstanceList* Application::instances() const
{
    return m_d->m_instances.get();
}

IconList* Application::icons() const
{
    return m_d->m_icons.get();
}

MCEditTool* Application::mcedit() const
{
    return m_d->m_mcedit.get();
}

AccountList* Application::accounts() const
{
    return m_d->m_accounts.get();
}

Application::Status Application::status() const
{
    return m_d->m_status;
}

int Application::exitCode() const noexcept
{
    if (m_d->m_status == Application::Failed &&
        m_d->m_exit_code == Cli::ExitCode::Success)
    {
        return Cli::toInt(Cli::ExitCode::GeneralFailure);
    }
    return Cli::toInt(m_d->m_exit_code);
}

bool Application::isHeadless() const noexcept
{
    return m_d->m_headless;
}

QString Application::customDataDir() const
{
    return m_d->m_custom_data_dir;
}

const std::map<QString, std::unique_ptr<BaseProfilerFactory>>&
Application::profilers() const
{
    return m_d->m_profilers;
}

Application::Capabilities Application::capabilities() const
{
    return m_d->m_capabilities;
}

const QString& Application::chosenmango() const
{
    return m_d->m_chosen_mango;
}

void Application::detectLibraries()
{
    if (m_d->m_libraries_detected)
    {
        return;
    }
    m_d->m_libraries_detected = true;
#if defined(Q_OS_UNIX) && !defined(Q_OS_MACOS)
    m_d->m_detected_glfw_path =
        LibraryUtils::find(BuildConfig.GLFW_LIBRARY_NAME);
    m_d->m_detected_openal_path =
        LibraryUtils::find(BuildConfig.OPENAL_LIBRARY_NAME);
    m_d->m_detected_sdl_path = LibraryUtils::find(BuildConfig.SDL_LIBRARY_NAME);
    qCDebug(lcLauncher) << "Detected native libraries:"
                        << m_d->m_detected_glfw_path
                        << m_d->m_detected_openal_path
                        << m_d->m_detected_sdl_path;
#endif
}

const QString& Application::detectedGLFWPath()
{
    detectLibraries();
    return m_d->m_detected_glfw_path;
}

const QString& Application::detectedOpenALPath()
{
    detectLibraries();
    return m_d->m_detected_openal_path;
}

const QString& Application::detectedSDLPath()
{
    detectLibraries();
    return m_d->m_detected_sdl_path;
}

BaseProfilerFactory* Application::profiler(const QString& id) const
{
    auto it = m_d->m_profilers.find(id);
    return it != m_d->m_profilers.end() ? it->second.get() : nullptr;
}

void Application::ensureCustomThemeLoaded() const
{
    if (m_d->m_custom_theme_loaded)
    {
        return;
    }
    m_d->m_custom_theme_loaded = true;
    const auto dark_it = m_d->m_themes.find(u"dark"_s);
    Theme custom = Theme::loadCustom(
        dark_it != m_d->m_themes.end() ? dark_it->second : Theme::dark(),
        u"custom"_s);
    const QString id = custom.id();
    m_d->m_themes.insert_or_assign(id, std::move(custom));
}

std::vector<const Theme*> Application::getValidApplicationThemes() const
{
    ensureCustomThemeLoaded();
    std::vector<const Theme*> ret;
    ret.reserve(m_d->m_themes.size());
    for (const auto& [id, theme] : m_d->m_themes)
    {
        Q_UNUSED(id);
        ret.push_back(&theme);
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
    if (name == "custom"_L1)
    {
        ensureCustomThemeLoaded();
    }
    auto theme_it = m_d->m_themes.find(name);
    if (theme_it != m_d->m_themes.end())
    {
        const auto& theme = theme_it->second;
        m_d->m_active_theme_id = name;
        m_d->m_applying_theme = true;
        theme.apply(initial);
#if defined(Q_OS_WIN) && QT_VERSION < QT_VERSION_CHECK(6, 8, 0)
        if (m_d->m_main_window)
        {
            const Qt::ColorScheme scheme = theme.themeColorScheme();
            const bool dark = scheme == Qt::ColorScheme::Dark ||
                              (scheme == Qt::ColorScheme::Unknown &&
                               QGuiApplication::styleHints()->colorScheme() ==
                                   Qt::ColorScheme::Dark);
            WinDarkmode::setWindowDarkModeEnabled(
                m_d->m_main_window->winId(), dark);
        }
#endif
        m_d->m_applying_theme = false;
        if (!initial)
        {
            Q_EMIT applicationThemeChanged();
        }
    }
    else
    {
        qCWarning(lcLauncher) << "Tried to set invalid theme:" << name;
    }
}

void Application::reapplyApplicationTheme()
{
    if (!m_d || !m_d->m_settings)
    {
        return;
    }
    const QString theme_id =
        m_d->m_settings->get(u"ApplicationTheme"_s).toString();
    setApplicationTheme(theme_id, false);
}

void Application::onSystemColorSchemeChanged(Qt::ColorScheme /*scheme*/)
{
    if (!m_d || m_d->m_applying_theme || m_d->m_system_theme_refresh_pending)
    {
        return;
    }
    m_d->m_system_theme_refresh_pending = true;
    QTimer::singleShot(0, this, &Application::onSystemThemeChanged);
}

#if QT_VERSION >= QT_VERSION_CHECK(6, 10, 0)
void Application::onContrastPreferenceChanged(
    Qt::ContrastPreference /*preference*/)
{
    if (!m_d || m_d->m_applying_theme || m_d->m_system_theme_refresh_pending)
    {
        return;
    }
    m_d->m_system_theme_refresh_pending = true;
    QTimer::singleShot(0, this, &Application::onSystemThemeChanged);
}
#endif

void Application::onSystemThemeChanged()
{
    if (!m_d)
    {
        return;
    }
    m_d->m_system_theme_refresh_pending = false;
    if (m_d->m_applying_theme || !m_d->m_settings)
    {
        return;
    }

    const auto theme_it = m_d->m_themes.find(m_d->m_active_theme_id);
    if (theme_it == m_d->m_themes.end())
    {
        Q_EMIT applicationThemeChanged();
        return;
    }

    const auto& theme = theme_it->second;
    if (!theme.hasColorScheme())
    {
#if defined(Q_OS_WIN) && QT_VERSION < QT_VERSION_CHECK(6, 8, 0)
        if (m_d->m_main_window)
        {
            const bool dark = QGuiApplication::styleHints()->colorScheme() ==
                              Qt::ColorScheme::Dark;
            WinDarkmode::setWindowDarkModeEnabled(
                m_d->m_main_window->winId(), dark);
        }
#endif
        Q_EMIT applicationThemeChanged();
        return;
    }

#if QT_VERSION >= QT_VERSION_CHECK(6, 6, 0)
    if (m_d->m_settings->get(u"UseSystemAccent"_s).toBool())
    {
        reapplyApplicationTheme();
        return;
    }
#endif

    Q_EMIT applicationThemeChanged();
}

void Application::setIconTheme(const QString& name)
{
    if (m_d->m_active_icon_theme == name)
    {
        return;
    }
    m_d->m_active_icon_theme = name;
    ThemedIconEngine::setActiveTheme(name);

    if (name == "pe_adaptive"_L1)
    {
        QIcon::setThemeName(u"pe_dark"_s);
    }
    else if (name == "system"_L1)
    {
#if QT_VERSION >= QT_VERSION_CHECK(6, 7, 0)
        QIcon::setThemeName(m_d->m_system_icon_theme);
        QIcon::setFallbackThemeName(u"multimc"_s);
#else
        QIcon::setThemeName(u"pe_dark"_s);
#endif
    }
    else
    {
        QIcon::setThemeName(name);
    }

    QPixmapCache::clear();
    Q_EMIT iconThemeChanged();
    const auto windows = topLevelWidgets();
    for (auto* window : windows)
    {
        const auto children = window->findChildren<QWidget*>();
        for (auto* child : children)
        {
            child->update();
        }
        window->update();
    }
}

void Application::notifyCatThemeChanged()
{
    Q_EMIT catThemeChanged();
}

void Application::notifyDynamicAccentChanged()
{
    Q_EMIT dynamicAccentChanged();
}

bool Application::isDynamicAccentEnabled() const
{
    return m_d && m_d->m_settings &&
           m_d->m_settings->get(u"DynamicAccentTinting"_s).toBool() &&
           !ThemeUtils::isHighContrast();
}

QColor Application::activeWindowBorderColor() const
{
    if (!m_d)
    {
        return {};
    }
    const auto theme_it = m_d->m_themes.find(m_d->m_active_theme_id);
    if (theme_it == m_d->m_themes.end())
    {
        return {};
    }
    return theme_it->second.windowBorderColor();
}

void Application::applyActiveThemeWindowChrome(QWindow* window) const
{
    if (!m_d || !window)
    {
        return;
    }
    const auto theme_it = m_d->m_themes.find(m_d->m_active_theme_id);
    if (theme_it == m_d->m_themes.end())
    {
        ThemeUtils::applyWin11WindowChrome(window, QColor(), QColor(),
                                           QColor());
        return;
    }
    const Theme& theme = theme_it->second;
    ThemeUtils::applyWin11WindowChrome(window, theme.windowCaptionColor(),
                                       theme.windowBorderColor(),
                                       theme.windowTitleTextColor());
}

void Application::onFocusWindowChanged(QWindow* window)
{
    applyActiveThemeWindowChrome(window);
}

void Application::startDeferredAccountRefresh()
{
    if (m_d->m_account_refresh_started || !m_d->m_accounts)
    {
        return;
    }
    m_d->m_account_refresh_started = true;
    m_d->m_accounts->fillQueue();
}

QIcon Application::getThemedIcon(const QString& name)
{
    if (name == "logo"_L1)
    {
        return QIcon(u":/org.polymc.PolyMC.svg"_s);
    }
    return ThemedIconEngine::createIcon(name);
}

bool Application::openJsonEditor(const QString& filename)
{
    const QString file = QDir::current().absoluteFilePath(filename);
    if (m_d->m_settings->get(u"JsonEditor"_s).toString().isEmpty())
    {
        return DesktopServices::openUrl(QUrl::fromLocalFile(file));
    }
    else
    {
        // return
        // DesktopServices::openFile(m_settings->get("JsonEditor").toString(),
        // file);
        return DesktopServices::run(
            m_d->m_settings->get(u"JsonEditor"_s).toString(), {file});
    }
}

bool Application::launch(InstancePtr instance, bool online, bool demo,
                         BaseProfilerFactory* profiler,
                         MinecraftServerTargetPtr target,
                         MinecraftAccountPtr account)
{
    return launchConfigured(std::move(instance), online, demo, profiler,
                            std::move(target), std::move(account), QString(),
                            false);
}

bool Application::launchConfigured(InstancePtr instance, bool online, bool demo,
                                   BaseProfilerFactory* profiler,
                                   MinecraftServerTargetPtr target,
                                   MinecraftAccountPtr account,
                                   const QString& offline_player_name,
                                   bool noninteractive)
{
    if (instance->canLaunch())
    {
        auto& extras = m_d->m_instance_extras[instance->id()];
        if (extras.m_controller)
        {
            qCDebug(lcLauncher)
                << "Instance" << instance->id() << "is already being launched";
            return false;
        }
        auto& window = extras.m_window;
        if (window)
        {
            if (!window->saveAll())
            {
                return false;
            }
        }
        auto& controller = extras.m_controller;
        controller.reset(new LaunchController());
        controller->setInstance(instance);
        controller->setOnline(online);
        controller->setDemo(demo);
        controller->setNonInteractive(noninteractive);
        if (!offline_player_name.isEmpty())
        {
            controller->setOfflinePlayerName(offline_player_name);
        }
        controller->setProfiler(profiler);
        controller->setServerToJoin(target);
        controller->setAccountToUse(account);
        if (window)
        {
            controller->setParentWidget(window);
        }
        else if (m_d->m_main_window && m_d->m_main_window->isVisible())
        {
            controller->setParentWidget(m_d->m_main_window.get());
        }
        connect(controller.get(), &LaunchController::succeeded, this,
                &Application::controllerSucceeded);
        connect(controller.get(), &LaunchController::failed, this,
                &Application::controllerFailed);
        connect(controller.get(), &LaunchController::aborted, this,
                &Application::controllerAborted);
        LaunchController* const prev_controller = m_d->m_starting_controller;
        const bool prev_failed = m_d->m_starting_controller_failed;
        m_d->m_starting_controller = controller.get();
        m_d->m_starting_controller_failed = false;
        m_d->m_starting_controller_error.clear();
        m_d->m_starting_controller_failure_kind =
            LaunchController::FailureKind::None;
        addRunningInstance();
        controller->start();
        const bool sync_failed = m_d->m_starting_controller_failed;
        m_d->m_starting_controller = prev_controller;
        m_d->m_starting_controller_failed = prev_failed;
        return !sync_failed;
    }
    else if (!noninteractive && instance->isRunning())
    {
        showInstanceWindow(instance, u"console"_s);
        return true;
    }
    else if (!noninteractive && instance->canEdit())
    {
        showInstanceWindow(instance);
        return true;
    }
    return false;
}

bool Application::killNow(InstancePtr instance)
{
    if (!instance || !instance->isRunning())
    {
        return false;
    }
    const auto extras_it = m_d->m_instance_extras.find(instance->id());
    if (extras_it != m_d->m_instance_extras.end())
    {
        if (auto* controller = extras_it->second.m_controller.get())
        {
            return controller->abortNow();
        }
    }
    if (auto* task = instance->getLaunchTask())
    {
        return task->abort();
    }
    return false;
}

bool Application::kill(InstancePtr instance)
{
    if (!instance->isRunning())
    {
        qCWarning(lcLauncher) << "Attempted to kill instance" << instance->id()
                              << ", which isn't running.";
        return false;
    }
    const auto extras_it = m_d->m_instance_extras.find(instance->id());
    if (extras_it != m_d->m_instance_extras.end())
    {
        if (auto* controller = extras_it->second.m_controller.get())
        {
            return controller->abort();
        }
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
    m_d->m_running_instances++;
    if (m_d->m_running_instances == 1)
    {
        Q_EMIT updateAllowedChanged(false);
    }
}

void Application::subRunningInstance()
{
    if (m_d->m_running_instances == 0)
    {
        qCCritical(lcLauncher)
            << "Something went really wrong and we now have less than "
               "0 running instances... WTF";
        return;
    }
    m_d->m_running_instances--;
    if (m_d->m_running_instances == 0)
    {
        Q_EMIT updateAllowedChanged(true);
    }
}

bool Application::hasVisibleWindows() const
{
    for (const QWidget* widget : topLevelWidgets())
    {
        if (widget->isVisible() && widget->windowType() != Qt::Popup &&
            widget->windowType() != Qt::ToolTip &&
            !widget->testAttribute(Qt::WA_DontShowOnScreen))
        {
            return true;
        }
    }
    return false;
}

bool Application::updatesAreAllowed()
{
    return m_d->m_running_instances == 0;
}

void Application::controllerSucceeded()
{
    auto controller = qobject_cast<LaunchController*>(QObject::sender());
    if (!controller)
    {
        return;
    }
    auto id = controller->id();
    auto instance = controller->instance();
    auto& extras = m_d->m_instance_extras[id];

    // on success, do...
    if (instance && instance->settings()->get(u"AutoCloseConsole"_s).toBool())
    {
        if (extras.m_window)
        {
            extras.m_window->close();
        }
    }
    if (!extras.m_window && instance)
    {
        instance->clearLaunchTask();
    }
    if (extras.m_controller.get() == controller)
    {
        extras.m_controller.reset();
        subRunningInstance();
    }
    if (!extras.m_window && !extras.m_controller)
    {
        m_d->m_instance_extras.erase(id);
    }
}

void Application::controllerAborted()
{
    controllerFailed({});
}

void Application::controllerFailed(const QString& error)
{
    auto controller = qobject_cast<LaunchController*>(QObject::sender());
    if (!controller)
    {
        return;
    }
    if (m_d->m_starting_controller == controller)
    {
        m_d->m_starting_controller_failed = true;
        m_d->m_starting_controller_error = error;
        m_d->m_starting_controller_failure_kind = controller->failureKind();
    }
    auto id = controller->id();
    auto& extras = m_d->m_instance_extras[id];
    const bool notify_noninteractive =
        controller->isNonInteractive() && !controller->isHeadless() &&
        !error.isEmpty();

    if (extras.m_controller.get() == controller)
    {
        extras.m_controller.reset();
        subRunningInstance();
        if (!hasVisibleWindows() && m_d->m_running_instances == 0)
        {
            m_d->m_exit_code = Cli::ExitCode::GeneralFailure;
        }
    }
    if (notify_noninteractive && m_d->m_main_window &&
        m_d->m_main_window->statusBar())
    {
        m_d->m_main_window->statusBar()->showMessage(error, 10000);
    }

    if (!extras.m_window && !extras.m_controller)
    {
        m_d->m_instance_extras.erase(id);
    }
}

void Application::ShowGlobalSettings(QWidget* parent, const QString& page)
{
    Q_EMIT globalSettingsAboutToOpen();
    {
        SettingsObject::Lock lock(APPLICATION->settings());
        PageDialog dlg(m_d->m_global_settings_provider.get(), page, parent);
        dlg.exec();
    }
    Q_EMIT globalSettingsClosed();
}

MainWindow* Application::showMainWindow()
{
    m_d->m_exit_code = Cli::ExitCode::Success;
    if (m_d->m_main_window && m_d->m_main_window->isVisible())
    {
        m_d->m_main_window->setWindowState(m_d->m_main_window->windowState() &
                                           ~Qt::WindowMinimized);
        m_d->m_main_window->raise();
        m_d->m_main_window->activateWindow();
    }
    else if (m_d->m_main_window)
    {
        m_d->m_main_window->setWindowState(m_d->m_main_window->windowState() &
                                           ~Qt::WindowMinimized);
        m_d->m_main_window->show();
        applyActiveThemeWindowChrome(m_d->m_main_window->windowHandle());
        m_d->m_main_window->raise();
        m_d->m_main_window->activateWindow();
    }
    else
    {
        m_d->m_main_window = std::make_unique<MainWindow>();
        m_d->m_main_window->restoreState(QByteArray::fromBase64(
            APPLICATION->settings()->get(u"MainWindowState"_s).toByteArray()));
        m_d->m_main_window->restoreGeometry(
            QByteArray::fromBase64(APPLICATION->settings()
                                       ->get(u"MainWindowGeometry"_s)
                                       .toByteArray()));
#if defined(Q_OS_WIN) && QT_VERSION < QT_VERSION_CHECK(6, 8, 0)
        auto theme_iter = m_d->m_themes.find(
            settings()->get(u"ApplicationTheme"_s).toString());
        const Qt::ColorScheme scheme =
            theme_iter != m_d->m_themes.end()
                ? theme_iter->second.themeColorScheme()
                : Qt::ColorScheme::Unknown;
        const bool dark = scheme == Qt::ColorScheme::Dark ||
                          (scheme == Qt::ColorScheme::Unknown &&
                           QGuiApplication::styleHints()->colorScheme() ==
                               Qt::ColorScheme::Dark);
        WinDarkmode::setWindowDarkModeEnabled(m_d->m_main_window->winId(),
                                              dark);
#endif
        connect(m_d->m_main_window.get(), &MainWindow::firstPaintDone, this,
                &Application::startDeferredAccountRefresh,
                Qt::QueuedConnection);
        m_d->m_main_window->show();
        applyActiveThemeWindowChrome(m_d->m_main_window->windowHandle());

        m_d->m_main_window->checkInstancePathForProblems();
        m_d->m_main_window->checkAccountLoadProblems();
        connect(this, &Application::updateAllowedChanged,
                m_d->m_main_window.get(), &MainWindow::updatesAllowedChanged);
    }
    return m_d->m_main_window.get();
}

InstanceWindow* Application::showInstanceWindow(InstancePtr instance,
                                                QString page)
{
    if (!instance)
    {
        return nullptr;
    }
    auto id = instance->id();
    auto& extras = m_d->m_instance_extras[id];
    auto& window = extras.m_window;

    if (window)
    {
        window->raise();
        window->activateWindow();
    }
    else
    {
        window = new InstanceWindow(instance);
        connect(window.data(), &InstanceWindow::isClosing, this,
                &Application::onInstanceWindowClosed);
    }
    if (!page.isEmpty())
    {
        window->selectPage(page);
    }
    if (extras.m_controller)
    {
        extras.m_controller->setParentWidget(window);
    }
    return window;
}

void Application::onInstanceWindowClosed()
{
    const InstanceWindow* instance_window =
        qobject_cast<InstanceWindow*>(QObject::sender());
    if (!instance_window)
    {
        return;
    }
    const QString instance_id = instance_window->instanceId();
    auto& extras = m_d->m_instance_extras[instance_id];
    extras.m_window = nullptr;
    if (extras.m_controller)
    {
        extras.m_controller->setParentWidget(
            (m_d->m_main_window && m_d->m_main_window->isVisible())
                ? m_d->m_main_window.get()
                : nullptr);
    }
    else if (m_d->m_instances)
    {
        if (const auto instance =
                m_d->m_instances->getInstanceById(instance_id))
        {
            instance->clearLaunchTask();
        }
    }
    if (!extras.m_window && !extras.m_controller)
    {
        m_d->m_instance_extras.erase(instance_id);
    }
}

void Application::updateProxySettings(const QString& type, QString addr,
                                      int port, const QString& user,
                                      const QString& password)
{
    // IPv6-specific:
    if (addr.startsWith(u'[') && addr.endsWith(u']'))
    {
        addr = addr.mid(1, addr.size() - 2);
    }

    const quint16 proxy_port = static_cast<quint16>(port & 0xffff);

    // Set the application proxy settings.
    if (type == "SOCKS5"_L1)
    {
        QNetworkProxy::setApplicationProxy(QNetworkProxy(
            QNetworkProxy::Socks5Proxy, addr, proxy_port, user, password));
    }
    else if (type == "HTTP"_L1)
    {
        QNetworkProxy::setApplicationProxy(QNetworkProxy(
            QNetworkProxy::HttpProxy, addr, proxy_port, user, password));
    }
    else if (type == "None"_L1)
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
    m_d->m_network->setProxy(proxy);

    QString proxy_desc;
    if (proxy.type() == QNetworkProxy::NoProxy)
    {
        qCDebug(lcLauncher) << "Using no proxy is an option!";
        return;
    }
    switch (proxy.type())
    {
        case QNetworkProxy::DefaultProxy:
            proxy_desc = u"Default proxy: "_s;
            break;
        case QNetworkProxy::Socks5Proxy:
            proxy_desc = u"Socks5 proxy: "_s;
            break;
        case QNetworkProxy::HttpProxy:
            proxy_desc = u"HTTP proxy: "_s;
            break;
        case QNetworkProxy::HttpCachingProxy:
            proxy_desc = u"HTTP caching: "_s;
            break;
        case QNetworkProxy::FtpCachingProxy:
            proxy_desc = u"FTP caching: "_s;
            break;
        default:
            proxy_desc = u"Unknown proxy: "_s;
            break;
    }
    QString proxy_host = proxy.hostName();
    if (proxy_host.contains(u':'))
    {
        proxy_host = u'[' + proxy_host + u']';
    }
    proxy_desc += u"%1:%2"_s.arg(proxy_host).arg(proxy.port());
    qCDebug(lcLauncher) << proxy_desc;
}

HttpMetaCache* Application::metacache()
{
    return m_d->m_metacache.get();
}

QNetworkAccessManager* Application::network()
{
    return m_d->m_network.get();
}

Meta::Index* Application::metadataIndex()
{
    if (!m_d->m_metadata_index)
    {
        m_d->m_metadata_index = std::make_unique<Meta::Index>();
    }
    return m_d->m_metadata_index.get();
}

void Application::invalidateMetaCache()
{
    if (m_d->m_metacache)
    {
        m_d->m_metacache->clearBase(u"meta"_s);
    }
    m_d->m_metadata_index.reset();
}

void Application::updateCapabilities()
{
    m_d->m_capabilities = None;
    if (!getMSAClientID().isEmpty())
    {
        m_d->m_capabilities |= SupportsMSA;
    }
    if (!getFlameAPIKey().isEmpty())
    {
        m_d->m_capabilities |= SupportsFlame;
    }

#ifdef Q_OS_LINUX
    if (gamemode_query_status() >= 0)
    {
        m_d->m_capabilities |= SupportsGameMode;
    }

    const QString mangohud_lib = LibraryUtils::findMangoHud();
    if (!mangohud_lib.isEmpty())
    {
        m_d->m_capabilities |= SupportsMangoHud;
        m_d->m_chosen_mango = mangohud_lib;
    }
    else
    {
        static const QStringList k_mangohud_dlls = {u"libMangoHud_shim.so"_s,
                                                    u"libMangoHud_dlsym.so"_s};

        for (const QString& dll : k_mangohud_dlls)
        {
            const QByteArray dll_bytes = dll.toLocal8Bit();
            void* dummy = dlopen(dll_bytes.constData(), RTLD_LAZY);
            if (dummy != nullptr)
            {
                dlclose(dummy);
                m_d->m_capabilities |= SupportsMangoHud;
                m_d->m_chosen_mango = dll;
                break;
            }
        }
    }
#endif
}

QString Application::getJarPath(const QString& jar)
{
    QStringList directory_candidates = {
#if defined(Q_OS_LINUX) || defined(Q_OS_FREEBSD) || defined(Q_OS_OPENBSD)
        FS::pathCombine(m_d->m_root_path, u"share/jars"_s),
#elif defined(Q_OS_MACOS)
        FS::pathCombine(m_d->m_root_path, u"Contents/Resources/jars"_s),
#endif
        FS::pathCombine(m_d->m_root_path, u"jars"_s),
        FS::pathCombine(applicationDirPath(), u"jars"_s)};
    for (const QString& p : directory_candidates)
    {
        QString jar_candidate = FS::pathCombine(p, jar);
        if (QFileInfo(jar_candidate).isFile())
        {
            return jar_candidate;
        }
    }
    return {};
}

QString Application::getPropertiesPath(const QString& file)
{
    QStringList directory_candidates = {
#if defined(Q_OS_LINUX) || defined(Q_OS_FREEBSD) || defined(Q_OS_OPENBSD)
        FS::pathCombine(m_d->m_root_path, u"share/polymc"_s),
#endif
        FS::pathCombine(m_d->m_root_path, u"Contents/Resources"_s),
        applicationDirPath()};
    for (const QString& p : directory_candidates)
    {
        QString prop_candidate = FS::pathCombine(p, file);
        if (QFileInfo(prop_candidate).isFile())
        {
            return prop_candidate;
        }
    }
    return {};
}

QString Application::getMSAClientID()
{
    QString client_id_override =
        m_d->m_settings->get(u"MSAClientIDOverride"_s).toString();
    if (!client_id_override.isEmpty())
    {
        return client_id_override;
    }

    return BuildConfig.MSA_CLIENT_ID;
}

QString Application::getFlameAPIKey()
{
    QString flame_key_override =
        m_d->m_settings->get(u"FlameKeyOverride"_s).toString();
    if (!flame_key_override.isEmpty())
    {
        return flame_key_override;
    }

    return BuildConfig.FLAME_API_KEY;
}

QString Application::getUserAgent()
{
    QString useragent_override =
        m_d->m_settings->get(u"UserAgentOverride"_s).toString();
    if (!useragent_override.isEmpty())
    {
        return useragent_override.replace(u"$LAUNCHER_VER"_s,
                                          BuildConfig.printableVersionString());
    }

    return BuildConfig.USER_AGENT;
}

QString Application::getUserAgentUncached()
{
    QString useragent_override =
        m_d->m_settings->get(u"UserAgentOverride"_s).toString();
    if (!useragent_override.isEmpty())
    {
        useragent_override += u" (Uncached)"_s;
        return useragent_override.replace(u"$LAUNCHER_VER"_s,
                                          BuildConfig.printableVersionString());
    }

    return BuildConfig.USER_AGENT_UNCACHED;
}

#include "moc_Application.cpp"
