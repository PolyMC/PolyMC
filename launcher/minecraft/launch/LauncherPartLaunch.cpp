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

#include "LauncherPartLaunch.h"
#include "Logging.h"

#include <QDebug>
#include <QRegularExpression>
#include <QStandardPaths>
#include <memory>

#include "launch/LaunchTask.h"
#include "minecraft/MinecraftInstance.h"
#include "FileSystem.h"
#include "Commandline.h"
#include "Application.h"

using namespace Qt::StringLiterals;

#ifdef Q_OS_LINUX
#include "gamemode_client.h"
#endif

LauncherPartLaunch::LauncherPartLaunch(LaunchTask* parent) : LaunchStep(parent)
{
    auto instance = parent->instance();
    if (instance->settings()->get(u"CloseAfterLaunch"_s).toBool())
    {
        connect(&m_process, &LoggedProcess::log, this,
                &LauncherPartLaunch::closeWindowsOnLogin);
    }

    connect(&m_process, &LoggedProcess::log, this,
            &LauncherPartLaunch::logLines);
    connect(&m_process, &LoggedProcess::stateChanged, this,
            &LauncherPartLaunch::on_state);
    connect(&m_process, &LoggedProcess::suspendStateChanged, this,
            &LauncherPartLaunch::suspendStateChanged);
}

void LauncherPartLaunch::closeWindowsOnLogin(QStringList lines)
{
    static const QRegularExpression settingUserRe(
        u".*Setting user.+"_s, QRegularExpression::CaseInsensitiveOption);
    if (lines.filter(settingUserRe).length() != 0)
    {
        APPLICATION->closeAllWindows();
        disconnect(&m_process, &LoggedProcess::log, this,
                   &LauncherPartLaunch::closeWindowsOnLogin);
    }
}

#ifdef Q_OS_WIN
// returns 8.3 file format from long path
#include <windows.h>
QString shortPathName(const QString& file)
{
    auto input = file.toStdWString();
    std::wstring output;
    long length = GetShortPathNameW(input.c_str(), NULL, 0);
    // 0 means it failed, for example because the path doesn't exist (yet). Keep
    // the long path then.
    if (length == 0)
    {
        return file;
    }
    // NOTE: when the buffer is too small, GetShortPathNameW returns the length
    // including the null character when it succeeds, it returns the length
    // excluding the null character See:
    // https://msdn.microsoft.com/en-us/library/windows/desktop/aa364989(v=vs.85).aspx
    output.resize(length);
    long written = GetShortPathNameW(input.c_str(), &output[0], length);
    if (written == 0 || written >= length)
    {
        return file;
    }
    output.resize(written);
    QString ret = QString::fromStdWString(output);
    return ret;
}
#endif

// if the string survives roundtrip through local 8bit encoding...
bool fitsInLocal8bit(const QString& string)
{
    return string == QString::fromLocal8Bit(string.toLocal8Bit());
}

void LauncherPartLaunch::executeTask()
{
    QString jarPath = APPLICATION->getJarPath(u"NewLaunch.jar"_s);
    if (jarPath.isEmpty())
    {
        const char* reason = QT_TR_NOOP(
            "Launcher library could not be found. Please check your "
            "installation.");
        Q_EMIT logLine(tr(reason), MessageLevel::Fatal);
        emitFailed(tr(reason));
        return;
    }

    auto instance = m_parent->instance();
    std::shared_ptr<MinecraftInstance> minecraftInstance =
        std::dynamic_pointer_cast<MinecraftInstance>(instance);

    m_launchScript =
        minecraftInstance->createLaunchScript(m_session, m_serverToJoin);
    QStringList args = minecraftInstance->javaArguments();
    QString allArgs = args.join(u", "_s);
    Q_EMIT logLine(
        u"Java Arguments:\n["_s + m_parent->censorPrivateInfo(allArgs) + u"]\n\n"_s,
        MessageLevel::Launcher);

    auto javaPath = FS::resolveExecutable(instance->javaPath());

    m_process.setProcessEnvironment(instance->createLaunchEnvironment());

    // make detachable - this will keep the process running even if the object
    // is destroyed
    m_process.setDetachable(true);

    auto classPath = minecraftInstance->getClassPath();
    classPath.prepend(jarPath);

    auto natPath = minecraftInstance->getNativePath();
#ifdef Q_OS_WIN
    if (!fitsInLocal8bit(natPath))
    {
        args << u"-Djava.library.path="_s + shortPathName(natPath);
    }
    else
    {
        args << u"-Djava.library.path="_s + natPath;
    }
#else
    args << u"-Djava.library.path="_s + natPath;
#endif

    args << u"-cp"_s;
#ifdef Q_OS_WIN
    QStringList processed;
    for (auto& item : classPath)
    {
        if (!fitsInLocal8bit(item))
        {
            processed << shortPathName(item);
        }
        else
        {
            processed << item;
        }
    }
    args << processed.join(u';');
#else
    args << classPath.join(':');
#endif
    args << u"org.polymc.EntryPoint"_s;

    qCDebug(lcLaunch) << m_parent->censorPrivateInfo(args.join(u' '));

    QString wrapperCommandStr = instance->getWrapperCommand().trimmed();
    if (!wrapperCommandStr.isEmpty())
    {
        auto wrapperArgs = Commandline::splitArgs(wrapperCommandStr);
        // Something like "" splits into nothing, which then fails to be found
        // below
        auto wrapperCommand =
            wrapperArgs.isEmpty() ? QString() : wrapperArgs.takeFirst();
        auto realWrapperCommand =
            QStandardPaths::findExecutable(wrapperCommand);
        if (realWrapperCommand.isEmpty())
        {
            const char* reason =
                QT_TR_NOOP("The wrapper command \"%1\" couldn't be found.");
            Q_EMIT logLine(QString::fromUtf8(reason).arg(wrapperCommand),
                         MessageLevel::Fatal);
            emitFailed(tr(reason).arg(wrapperCommand));
            return;
        }
        Q_EMIT logLine(u"Wrapper command is:\n"_s + wrapperCommandStr + u"\n\n"_s,
                     MessageLevel::Launcher);
        args.prepend(javaPath);
        m_process.start(wrapperCommand, wrapperArgs + args);
    }
    else
    {
        m_process.start(javaPath, args);
    }

#ifdef Q_OS_LINUX
    if (instance->settings()->get(u"EnableFeralGamemode"_s).toBool() &&
        APPLICATION->capabilities() & Application::SupportsGameMode)
    {
        auto pid = m_process.processId();
        if (pid)
        {
            gamemode_request_start_for(pid);
        }
    }
#endif
}

void LauncherPartLaunch::on_state(LoggedProcess::State state)
{
    switch (state)
    {
        case LoggedProcess::FailedToStart:
        {
            //: Error message displayed if instace can't start
            const char* reason = QT_TR_NOOP("Could not launch Minecraft!");
            Q_EMIT logLine(QString::fromUtf8(reason), MessageLevel::Fatal);
            emitFailed(tr(reason));
            return;
        }
        case LoggedProcess::Aborted:
        case LoggedProcess::Crashed:
        {
            auto instance = m_parent->instance();
            if (instance->settings()->get(u"CloseAfterLaunch"_s).toBool())
            {
                APPLICATION->showMainWindow();
            }

            m_parent->setPid(-1);
            emitFailed(tr("Game crashed."));
            return;
        }
        case LoggedProcess::Finished:
        {
            auto instance = m_parent->instance();
            if (instance->settings()->get(u"CloseAfterLaunch"_s).toBool())
            {
                APPLICATION->showMainWindow();
            }

            m_parent->setPid(-1);
            // if the exit code wasn't 0, report this as a crash
            auto exitCode = m_process.exitCode();
            if (exitCode != 0)
            {
                emitFailed(tr("Game crashed."));
                return;
            }
            // FIXME: make this work again
            //  m_postlaunchprocess.processEnvironment().insert("INST_EXITCODE",
            //  QString(exitCode)); run post-exit
            emitSucceeded();
            break;
        }
        case LoggedProcess::Running:
            Q_EMIT logLine(u"Minecraft process ID: %1\n\n"_s
                             .arg(m_process.processId()),
                         MessageLevel::Launcher);
            m_parent->setPid(m_process.processId());
            m_parent->instance()->setLastLaunch();
            // send the launch script to the launcher part
            m_process.write(m_launchScript.toUtf8());

            mayProceed = true;
            Q_EMIT readyForLaunch();
            break;
        default:
            break;
    }
}

void LauncherPartLaunch::setWorkingDirectory(const QString& wd)
{
    m_process.setWorkingDirectory(wd);
}

void LauncherPartLaunch::proceed()
{
    if (mayProceed)
    {
        QString launchString(u"launch\n"_s);
        m_process.write(launchString.toUtf8());
        mayProceed = false;
    }
}

bool LauncherPartLaunch::abort()
{
    if (mayProceed)
    {
        mayProceed = false;
        QString launchString(u"abort\n"_s);
        m_process.write(launchString.toUtf8());
    }
    else
    {
        auto state = m_process.state();
        if (state == LoggedProcess::Running || state == LoggedProcess::Starting)
        {
            m_process.kill();
        }
    }
    return true;
}

#include "moc_LauncherPartLaunch.cpp"
