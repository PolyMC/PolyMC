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

#include "LaunchCommandStep.h"

#include <QProcess>

#include "launch/LaunchTask.h"

using namespace Qt::StringLiterals;

LaunchCommandStep::LaunchCommandStep(LaunchTask* parent, Phase phase)
    : LaunchStep(parent), m_phase(phase)
{
    auto instance = m_parent->instance();
    m_command = m_phase == Phase::Pre ? instance->getPreLaunchCommand()
                                      : instance->getPostExitCommand();
    connect(&m_process, &LoggedProcess::log, this,
            &LaunchCommandStep::logLines);
    connect(&m_process, &LoggedProcess::stateChanged, this,
            &LaunchCommandStep::onStateChanged);
}

void LaunchCommandStep::executeTask()
{
    auto args = QProcess::splitCommand(m_command);
    if (args.isEmpty())
    {
        emitSucceeded();
        return;
    }

    auto env = m_parent->instance()->createEnvironment();
    if (m_phase == Phase::Post && m_parent->hasExitCode())
    {
        env.insert(u"INST_EXITCODE"_s, QString::number(m_parent->exitCode()));
    }
    m_process.setProcessEnvironment(env);
#if defined(Q_OS_UNIX) && QT_VERSION >= QT_VERSION_CHECK(6, 7, 0)
    if (m_parent->isHeadless())
    {
        m_process.setUnixProcessParameters(
            QProcess::UnixProcessFlag::CreateNewSession);
    }
#endif
    m_parent->substituteVariables(args);

    const QString message =
        m_phase == Phase::Pre
            ? u"Running Pre-Launch command: %1"_s.arg(args.join(u' '))
            : u"Running Post-Launch command: %1"_s.arg(args.join(u' '));
    Q_EMIT logLine(message, MessageLevel::Launcher);

    const QString program = args.takeFirst();
    m_process.start(program, args);
}

void LaunchCommandStep::onStateChanged(LoggedProcess::State state)
{
    const bool is_pre = m_phase == Phase::Pre;
    switch (state)
    {
        case LoggedProcess::Aborted:
        {
            const QString error =
                is_pre ? u"Pre-Launch command was aborted."_s
                       : u"Post-Launch command was aborted."_s;
            Q_EMIT logLine(error + u"\n\n"_s, MessageLevel::Fatal);
            emitFailed(error);
            return;
        }
        case LoggedProcess::Crashed:
        {
            const QString error =
                is_pre ? u"Pre-Launch command crashed."_s
                       : u"Post-Launch command crashed."_s;
            Q_EMIT logLine(error + u"\n\n"_s, MessageLevel::Fatal);
            emitFailed(error);
            return;
        }
        case LoggedProcess::FailedToStart:
        {
            const QString error =
                is_pre ? u"Pre-Launch command failed to start."_s
                       : u"Post-Launch command failed to start."_s;
            Q_EMIT logLine(error + u"\n\n"_s, MessageLevel::Fatal);
            emitFailed(error);
            return;
        }
        case LoggedProcess::Finished:
        {
            if (m_process.exitCode() != 0)
            {
                const QString error =
                    is_pre ? u"Pre-Launch command failed with code %1."_s
                                 .arg(m_process.exitCode())
                           : u"Post-Launch command failed with code %1."_s
                                 .arg(m_process.exitCode());
                Q_EMIT logLine(error + u"\n\n"_s, MessageLevel::Fatal);
                emitFailed(error);
            }
            else
            {
                const QString ok =
                    is_pre ? u"Pre-Launch command ran successfully.\n\n"_s
                           : u"Post-Launch command ran successfully.\n\n"_s;
                Q_EMIT logLine(ok, MessageLevel::Launcher);
                emitSucceeded();
            }
            return;
        }
        default:
            break;
    }
}

void LaunchCommandStep::setWorkingDirectory(const QString& directory)
{
    m_process.setWorkingDirectory(directory);
}

bool LaunchCommandStep::abort()
{
    const auto state = m_process.state();
    if (state == LoggedProcess::Running || state == LoggedProcess::Starting)
    {
        m_process.kill();
    }
    return true;
}

#include "moc_LaunchCommandStep.cpp"
