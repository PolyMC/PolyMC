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

#include <QObject>
#include <QProcess>
#include <QString>
#include <QStringDecoder>
#include <QStringList>
#include "MessageLevel.h"
#include "ProcessSuspender.h"

/*
 * This is a basic process.
 * It has line-based logging support and hides some of the nasty bits.
 */
class LoggedProcess : public QProcess
{
    Q_OBJECT
public:
    enum State
    {
        NotRunning,
        Starting,
        FailedToStart,
        Running,
        Finished,
        Crashed,
        Aborted
    };

public:
    explicit LoggedProcess(QObject* parent = nullptr);
    virtual ~LoggedProcess();

    State state() const;
    int exitCode() const;

    void setDetachable(bool detachable);

    bool canSuspend() const;
    bool isSuspended() const;

Q_SIGNALS:
    void log(QStringList lines, MessageLevel::Enum level);
    void stateChanged(LoggedProcess::State state);
    void suspendStateChanged();

public Q_SLOTS:
    /**
     * @brief kill the process - equivalent to kill -9
     */
    void kill();

    /**
     * @brief ask the process to exit cleanly via QProcess::terminate()
     */
    void terminate();

    /**
     * @brief pause the process, or resume it again
     */
    bool suspend();
    bool resume();

private Q_SLOTS:
    void on_stdErr();
    void on_stdOut();
    void on_exit(int code, QProcess::ExitStatus status);
    void on_error(QProcess::ProcessError error);
    void on_stateChange(QProcess::ProcessState state);

private:
    void changeState(LoggedProcess::State state);

private:
    QStringDecoder m_err_decoder{QStringConverter::System};
    QStringDecoder m_out_decoder{QStringConverter::System};
    QString m_err_leftover;
    QString m_out_leftover;
    State m_state = NotRunning;
    int m_exit_code = 0;
    bool m_is_aborting = false;
#if defined(Q_OS_UNIX)
    bool m_termination_requested = false;
#endif
    bool m_is_detachable = false;
    ProcessSuspender m_suspender;
};
