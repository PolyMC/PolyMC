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

#include "LoggedProcess.h"
#include "Logging.h"
#include <QByteArray>
#include <QChar>
#include <QDebug>

#if defined(Q_OS_UNIX)
#include <signal.h>
#include <sys/types.h>
#endif

using namespace Qt::StringLiterals;

LoggedProcess::LoggedProcess(QObject* parent) : QProcess(parent)
{
    // QProcess has a strange interface... let's map a lot of those into a few.
    connect(this, &QProcess::readyReadStandardOutput, this,
            &LoggedProcess::on_stdOut);
    connect(this, &QProcess::readyReadStandardError, this,
            &LoggedProcess::on_stdErr);
    connect(this, &QProcess::finished, this, &LoggedProcess::on_exit);
    connect(this, &QProcess::errorOccurred, this, &LoggedProcess::on_error);
    connect(this, &QProcess::stateChanged, this,
            &LoggedProcess::on_stateChange);
}

LoggedProcess::~LoggedProcess()
{
    if (m_is_detachable)
    {
        setProcessState(QProcess::NotRunning);
    }
}

namespace
{
QStringList reprocess(const QByteArray& data, QStringDecoder& decoder,
                      QString& leftover)
{
    const QString decoded = decoder(data);
    QString text = leftover + decoded;
    const auto last_line_feed = text.lastIndexOf(QChar::LineFeed);
    if (text.size() - (last_line_feed + 1) < 65536)
    {
        leftover = text.sliced(last_line_feed + 1);
        text.truncate(last_line_feed + 1);
    }
    else
    {
        leftover.clear();
    }
    return text.remove(QChar::CarriageReturn)
        .split(QChar::LineFeed, Qt::SkipEmptyParts);
}
}  // namespace

void LoggedProcess::on_stdErr()
{
    const auto lines =
        reprocess(readAllStandardError(), m_err_decoder, m_err_leftover);
    if (!lines.isEmpty())
    {
        Q_EMIT log(lines, MessageLevel::StdErr);
    }
}

void LoggedProcess::on_stdOut()
{
    const auto lines =
        reprocess(readAllStandardOutput(), m_out_decoder, m_out_leftover);
    if (!lines.isEmpty())
    {
        Q_EMIT log(lines, MessageLevel::StdOut);
    }
}

void LoggedProcess::on_exit(int code, QProcess::ExitStatus status)
{
    // save the exit code
    m_exit_code = code;

    if (m_suspender.isAttached())
    {
        m_suspender.release();
        Q_EMIT suspendStateChanged();
    }

    if (!QStringView(m_out_leftover).trimmed().isEmpty())
    {
        Q_EMIT log({m_out_leftover.remove(QChar::CarriageReturn)},
                   MessageLevel::StdOut);
    }
    if (!QStringView(m_err_leftover).trimmed().isEmpty())
    {
        Q_EMIT log({m_err_leftover.remove(QChar::CarriageReturn)},
                   MessageLevel::StdErr);
    }
    m_out_leftover.clear();
    m_err_leftover.clear();

    bool is_aborted = m_is_aborting;
#if defined(Q_OS_UNIX)
    if (m_termination_requested && status == QProcess::CrashExit &&
        code == SIGTERM)
    {
        is_aborted = true;
    }
    m_termination_requested = false;
#endif
    // based on state, send signals
    if (!is_aborted)
    {
        if (status == QProcess::NormalExit)
        {
            Q_EMIT log({u"Process exited with code %1."_s.arg(code)},
                       MessageLevel::Launcher);
            changeState(LoggedProcess::Finished);
        }
        else
        {
            if (code == -1)
            {
                Q_EMIT log({u"Process crashed."_s}, MessageLevel::Launcher);
            }
            else
            {
                Q_EMIT log({u"Process crashed with exitcode %1."_s.arg(code)},
                           MessageLevel::Launcher);
            }
            changeState(LoggedProcess::Crashed);
        }
    }
    else
    {
        Q_EMIT log({u"Process was killed by user."_s}, MessageLevel::Error);
        changeState(LoggedProcess::Aborted);
    }
}

void LoggedProcess::on_error(QProcess::ProcessError error)
{
    switch (error)
    {
        case QProcess::FailedToStart:
        {
            Q_EMIT log({u"The process failed to start."_s}, MessageLevel::Fatal);
            changeState(LoggedProcess::FailedToStart);
            break;
        }
        // we'll just ignore those... never needed them
        case QProcess::Crashed:
        case QProcess::ReadError:
        case QProcess::Timedout:
        case QProcess::UnknownError:
        case QProcess::WriteError:
            break;
    }
}

void LoggedProcess::kill()
{
    m_is_aborting = true;
    QProcess::kill();
    if (m_suspender.resume())
    {
        Q_EMIT suspendStateChanged();
    }
}

void LoggedProcess::terminate()
{
#if defined(Q_OS_UNIX)
    m_termination_requested = true;
#endif
    QProcess::terminate();
    if (m_suspender.resume())
    {
        Q_EMIT suspendStateChanged();
    }
#if defined(Q_OS_UNIX)
    else if (m_suspender.isAttached())
    {
        m_suspender.wake();
    }
    else if (const qint64 pid = processId(); pid > 0)
    {
        ::kill(static_cast<pid_t>(pid), SIGCONT);
    }
#endif
}

bool LoggedProcess::canSuspend() const
{
    return m_suspender.isAttached();
}

bool LoggedProcess::isSuspended() const
{
    return m_suspender.isSuspended();
}

bool LoggedProcess::suspend()
{
    if (!m_suspender.suspend())
    {
        Q_EMIT log({u"Couldn't pause the process."_s}, MessageLevel::Error);
        return false;
    }
    Q_EMIT log({u"Process paused."_s}, MessageLevel::Launcher);
    Q_EMIT suspendStateChanged();
    return true;
}

bool LoggedProcess::resume()
{
    if (!m_suspender.isSuspended())
    {
        return false;
    }
    if (!m_suspender.resume())
    {
        Q_EMIT log({u"Couldn't resume the process."_s}, MessageLevel::Error);
        return false;
    }
    Q_EMIT log({u"Process resumed."_s}, MessageLevel::Launcher);
    Q_EMIT suspendStateChanged();
    return true;
}

int LoggedProcess::exitCode() const
{
    return m_exit_code;
}

void LoggedProcess::changeState(LoggedProcess::State state)
{
    if (state == m_state)
    {
        return;
    }
    m_state = state;
    Q_EMIT stateChanged(m_state);
}

LoggedProcess::State LoggedProcess::state() const
{
    return m_state;
}

void LoggedProcess::on_stateChange(QProcess::ProcessState state)
{
    switch (state)
    {
        case QProcess::NotRunning:
            break;  // let's not - there are too many that handle this already.
        case QProcess::Starting:
        {
            if (m_state != LoggedProcess::NotRunning)
            {
                qCWarning(lcLaunch)
                    << "Wrong state change for process from state" << m_state
                    << "to" << static_cast<int>(LoggedProcess::Starting);
            }
            changeState(LoggedProcess::Starting);
            return;
        }
        case QProcess::Running:
        {
            if (m_state != LoggedProcess::Starting)
            {
                qCWarning(lcLaunch)
                    << "Wrong state change for process from state" << m_state
                    << "to" << static_cast<int>(LoggedProcess::Running);
            }
            if (m_suspender.attach(processId()))
            {
                Q_EMIT suspendStateChanged();
            }
            changeState(LoggedProcess::Running);
            return;
        }
    }
}

void LoggedProcess::setDetachable(bool detachable)
{
    m_is_detachable = detachable;
}

#include "moc_LoggedProcess.cpp"
