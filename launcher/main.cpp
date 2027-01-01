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

#include "Application.h"

#include <QGuiApplication>

#if defined(Q_OS_UNIX)
#include "cli/Parser.h"
#include "cli/Registry.h"

#include <memory>
#endif

#ifdef Q_OS_MACOS
#include <ApplicationServices/ApplicationServices.h>
#include <QFont>
#include <QFontDatabase>
#endif

int main(int argc, char* argv[])
{
#if defined(Q_OS_UNIX)
#if !defined(Q_OS_MACOS)
    bool forced_offscreen = false;
    const bool had_qpa_env = qEnvironmentVariableIsSet("QT_QPA_PLATFORM");
    const QByteArray prev_qpa_env = qgetenv("QT_QPA_PLATFORM");
#endif
    auto pre_registry = std::make_unique<Cli::Registry>();
    Cli::registerBuiltinCommands(*pre_registry);
    if (Cli::wantsOffscreenPlatform(argc, argv, *pre_registry))
    {
#if defined(Q_OS_MACOS)
        if (qEnvironmentVariableIsEmpty(
                "QT_MAC_DISABLE_FOREGROUND_APPLICATION_TRANSFORM"))
        {
            qputenv("QT_MAC_DISABLE_FOREGROUND_APPLICATION_TRANSFORM", "1");
        }
        ProcessSerialNumber psn = {0, kCurrentProcess};
        static_cast<void>(TransformProcessType(
            &psn, kProcessTransformToBackgroundApplication));
#else
        qputenv("QT_QPA_PLATFORM", "offscreen");
        forced_offscreen = true;
#endif
    }
#endif

#ifdef Q_OS_WIN
    // Qt 6's DirectWrite font database populates every installed system font
    // face on first fallback (e.g. an emoji in a modpack description or
    // opening Settings), pinning ~18-20 MB of permanent DirectWrite arenas.
    // The GDI font database still uses DirectWrite for HiDPI and color emoji
    // rendering while keeping font enumeration lightweight.
    if (qEnvironmentVariableIsEmpty("QT_QPA_PLATFORM"))
    {
        qputenv("QT_QPA_PLATFORM", "windows:fontengine=gdi");
    }
#endif

    Q_INIT_RESOURCE(multimc);
    Q_INIT_RESOURCE(backgrounds);
    Q_INIT_RESOURCE(documents);
    Q_INIT_RESOURCE(polymc);

    Q_INIT_RESOURCE(pe_dark);
    Q_INIT_RESOURCE(pe_light);
    Q_INIT_RESOURCE(pe_blue);
    Q_INIT_RESOURCE(pe_colored);
    Q_INIT_RESOURCE(OSX);
    Q_INIT_RESOURCE(iOS);
    Q_INIT_RESOURCE(flat);

    // initialize Qt
#if defined(Q_OS_UNIX)
    Application app(argc, argv, std::move(pre_registry));
#else
    Application app(argc, argv);
#endif

#if defined(Q_OS_UNIX) && !defined(Q_OS_MACOS)
    if (forced_offscreen)
    {
        if (had_qpa_env)
        {
            qputenv("QT_QPA_PLATFORM", prev_qpa_env);
        }
        else
        {
            qunsetenv("QT_QPA_PLATFORM");
        }
    }
#endif

#ifdef Q_OS_MACOS
    if (!app.isHeadless() && (app.status() == Application::StartingUp ||
                              app.status() == Application::Initialized))
    {
        app.setFont(QFontDatabase::systemFont(QFontDatabase::GeneralFont));
    }
#endif

    switch (app.status())
    {
        case Application::StartingUp:
        case Application::Initialized:
        {
            QMetaObject::invokeMethod(&app, &Application::start,
                                      Qt::QueuedConnection);
            const int exit_code = app.exec();
            return exit_code != 0 ? exit_code : app.exitCode();
        }
        case Application::Failed:
        case Application::Succeeded:
            return app.exitCode();
    }
    return app.exitCode();
}
