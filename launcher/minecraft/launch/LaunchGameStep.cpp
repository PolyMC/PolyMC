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

#include "LaunchGameStep.h"
#include "Logging.h"

#include <QDebug>
#include <QDir>
#include <QPointer>
#include <QRegularExpression>
#include <QStandardPaths>
#include <memory>
#include <utility>

#include "Application.h"
#include "Commandline.h"
#include "FileSystem.h"
#include "launch/LaunchTask.h"
#include "minecraft/MinecraftInstance.h"

using namespace Qt::StringLiterals;

#ifdef Q_OS_LINUX
#include "gamemode_client.h"
#endif

#ifdef Q_OS_WIN
#include <windows.h>
#endif

namespace
{
#ifdef Q_OS_WIN
bool fitsInLocal8bit(const QString& text)
{
    return text == QString::fromLocal8Bit(text.toLocal8Bit());
}

QString toWindowsJavaPath(const QString& path)
{
    if (fitsInLocal8bit(path))
    {
        return path;
    }
    const auto input = path.toStdWString();
    const long length = GetShortPathNameW(input.c_str(), nullptr, 0);
    if (length == 0)
    {
        return path;
    }
    std::wstring output(static_cast<size_t>(length), L'\0');
    const long written =
        GetShortPathNameW(input.c_str(), output.data(), length);
    if (written == 0 || written >= length)
    {
        return path;
    }
    output.resize(static_cast<size_t>(written));
    return QString::fromStdWString(output);
}
#else
QString toWindowsJavaPath(const QString& path)
{
    return path;
}
#endif
}  // namespace

LaunchGameStep::LaunchGameStep(LaunchTask* parent, Mode mode)
    : LaunchStep(parent), m_mode(mode)
{
    connect(&m_process, &LoggedProcess::log, this, &LaunchGameStep::logLines);
    connect(&m_process, &LoggedProcess::stateChanged, this,
            &LaunchGameStep::onStateChanged);
    connect(&m_process, &LoggedProcess::suspendStateChanged, this,
            &LaunchGameStep::suspendStateChanged);
}

void LaunchGameStep::closeWindowsOnLogin(QStringList lines)
{
    static const QRegularExpression setting_user_regex(
        u".*Setting user.+"_s, QRegularExpression::CaseInsensitiveOption);
    if (!lines.filter(setting_user_regex).isEmpty())
    {
        APPLICATION->closeAllWindows();
        disconnect(&m_process, &LoggedProcess::log, this,
                   &LaunchGameStep::closeWindowsOnLogin);
    }
}

void LaunchGameStep::executeTask()
{
    const auto instance = m_parent->instance();
    if (!m_parent->isHeadless() &&
        instance->settings()->get(u"CloseAfterLaunch"_s).toBool())
    {
        connect(&m_process, &LoggedProcess::log, this,
                &LaunchGameStep::closeWindowsOnLogin, Qt::UniqueConnection);
    }
    QStringList args = instance->javaArguments();
    auto class_path = instance->getClassPath();

    if (m_mode == Mode::LauncherPart)
    {
        const QString jar_path = APPLICATION->getJarPath(u"NewLaunch.jar"_s);
        if (jar_path.isEmpty())
        {
            const QString reason =
                u"Launcher library could not be found. Please check your "
                "installation."_s;
            Q_EMIT logLine(reason, MessageLevel::Fatal);
            emitFailed(reason);
            return;
        }
        m_launch_script =
            instance->createLaunchScript(m_session, m_server_to_join);
        Q_EMIT logLine(u"Java Arguments:\n["_s +
                           m_parent->censorPrivateInfo(args.join(u", "_s)) +
                           u"]\n\n"_s,
                       MessageLevel::Launcher);
        class_path.prepend(jar_path);
    }

    args << u"-Djava.library.path="_s +
                toWindowsJavaPath(instance->getNativePath());

    QStringList processed_cp;
    processed_cp.reserve(class_path.size());
    for (const QString& item : std::as_const(class_path))
    {
        processed_cp << toWindowsJavaPath(item);
    }
    args << u"-cp"_s << processed_cp.join(QDir::listSeparator());

    if (m_mode == Mode::LauncherPart)
    {
        args << u"org.polymc.EntryPoint"_s;
        qCDebug(lcLaunch) << m_parent->censorPrivateInfo(args.join(u' '));
    }
    else
    {
        args << instance->getMainClass();
        Q_EMIT logLine(u"Java Arguments:\n["_s +
                           m_parent->censorPrivateInfo(args.join(u", "_s)) +
                           u"]\n\n"_s,
                       MessageLevel::Launcher);
        args.append(
            instance->processMinecraftArgs(m_session, m_server_to_join));
    }

    const auto java_path = FS::resolveExecutable(instance->javaPath());
    m_process.setProcessEnvironment(instance->createLaunchEnvironment());
    m_process.setDetachable(true);
#if defined(Q_OS_UNIX) && QT_VERSION >= QT_VERSION_CHECK(6, 7, 0)
    if (m_parent->isHeadless())
    {
        m_process.setUnixProcessParameters(
            QProcess::UnixProcessFlag::CreateNewSession);
    }
#endif

    const QString wrapper_command_line = instance->getWrapperCommand().trimmed();
    if (!wrapper_command_line.isEmpty())
    {
        auto wrapper_args = Commandline::splitArgs(wrapper_command_line);
        const auto wrapper_command =
            wrapper_args.isEmpty() ? QString() : wrapper_args.takeFirst();
        if (QStandardPaths::findExecutable(wrapper_command).isEmpty())
        {
            const QString reason =
                u"The wrapper command \"%1\" couldn't be found."_s.arg(
                    wrapper_command);
            Q_EMIT logLine(reason, MessageLevel::Fatal);
            emitFailed(reason);
            return;
        }
        Q_EMIT logLine(
            u"Wrapper command is:\n"_s + wrapper_command_line + u"\n\n"_s,
            MessageLevel::Launcher);
        args.prepend(java_path);
        m_process.start(wrapper_command, wrapper_args + args);
    }
    else
    {
        m_process.start(java_path, args);
    }

#ifdef Q_OS_LINUX
    if (instance->settings()->get(u"EnableFeralGamemode"_s).toBool() &&
        APPLICATION->capabilities() & Application::SupportsGameMode)
    {
        const auto pid = m_process.processId();
        if (pid)
        {
            gamemode_request_start_for(pid);
        }
    }
#endif
}

void LaunchGameStep::onStateChanged(LoggedProcess::State state)
{
    switch (state)
    {
        case LoggedProcess::FailedToStart:
        {
            const QString reason = u"Could not launch Minecraft!"_s;
            Q_EMIT logLine(reason, MessageLevel::Fatal);
            emitFailed(reason);
            return;
        }
        case LoggedProcess::Aborted:
        case LoggedProcess::Crashed:
        {
            if (!m_parent->isHeadless() &&
                m_parent->instance()
                    ->settings()
                    ->get(u"CloseAfterLaunch"_s)
                    .toBool())
            {
                APPLICATION->showMainWindow();
            }
            m_parent->setPid(-1);
            m_parent->setProcessCrashed(state == LoggedProcess::Crashed);
            m_parent->setGameAborted(state == LoggedProcess::Aborted);
            m_parent->setExitCode(
                state == LoggedProcess::Aborted ? -1 : m_process.exitCode());
            m_parent->markGameFinished();
            emitFailed(u"Game crashed."_s);
            return;
        }
        case LoggedProcess::Finished:
        {
            if (!m_parent->isHeadless() &&
                m_parent->instance()
                    ->settings()
                    ->get(u"CloseAfterLaunch"_s)
                    .toBool())
            {
                APPLICATION->showMainWindow();
            }
            m_parent->setPid(-1);
            m_parent->setProcessCrashed(false);
            m_parent->setGameAborted(false);
            const auto exit_code = m_process.exitCode();
            m_parent->setExitCode(exit_code);
            m_parent->markGameFinished();
            if (exit_code != 0)
            {
                emitFailed(u"Game crashed."_s);
                return;
            }
            emitSucceeded();
            return;
        }
        case LoggedProcess::Running:
        {
            const QPointer<LaunchGameStep> self(this);
            const QPointer<LaunchTask> parent(m_parent);
            Q_EMIT logLine(
                u"Minecraft process ID: %1\n\n"_s.arg(m_process.processId()),
                MessageLevel::Launcher);
            if (!self || !parent || isFinished())
            {
                return;
            }
            parent->setPid(m_process.processId());
            parent->instance()->setLastLaunch();
            parent->markGameLaunched();
            if (!self || !parent || isFinished() || parent->wasAborted())
            {
                return;
            }
            if (m_mode == Mode::LauncherPart)
            {
                m_process.write(m_launch_script.toUtf8());
                m_may_proceed = true;
                Q_EMIT readyForLaunch();
            }
            return;
        }
        default:
            break;
    }
}

void LaunchGameStep::setWorkingDirectory(const QString& directory)
{
    m_process.setWorkingDirectory(directory);
}

void LaunchGameStep::proceed()
{
    if (m_mode == Mode::LauncherPart && m_may_proceed)
    {
        m_process.write("launch\n");
        m_may_proceed = false;
    }
}

bool LaunchGameStep::requestGracefulStop()
{
    if (m_mode == Mode::LauncherPart && m_may_proceed)
    {
        m_may_proceed = false;
        m_process.write("abort\n");
        return true;
    }

    const auto state = m_process.state();
    if (state == LoggedProcess::Running || state == LoggedProcess::Starting)
    {
        m_process.terminate();
        return true;
    }
    return false;
}

bool LaunchGameStep::abort()
{
    if (m_mode == Mode::LauncherPart && m_may_proceed)
    {
        m_may_proceed = false;
        m_process.write("abort\n");
        return true;
    }

    const auto state = m_process.state();
    if (state == LoggedProcess::Running || state == LoggedProcess::Starting)
    {
        m_process.kill();
    }
    return true;
}

#include "moc_LaunchGameStep.cpp"
