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
 *      Authors: Orochimarufan <orochimarufan.x3@gmail.com>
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
#include <deque>
#include <vector>
#include <QMap>
#include <QString>
#include <QStringList>
#include <QObjectPtr.h>
#include "LaunchStep.h"
#include "LogModel.h"
#include "MessageLevel.h"
#include "minecraft/MinecraftInstance.h"
#include "minecraft/MinecraftLogParser.h"
#include "minecraft/auth/MinecraftAccount.h"
#include "tasks/Task.h"

class LaunchTask : public Task
{
    Q_OBJECT
protected:
    explicit LaunchTask(InstancePtr instance);
    void init();

public:
    enum State
    {
        NotStarted,
        Running,
        Waiting,
        Failed,
        Aborted,
        Finished
    };
    Q_ENUM(State)

public: /* methods */
    static unique_qobject_ptr<LaunchTask> create(InstancePtr instance);
    ~LaunchTask() override;

    void setSessionAccountToClaim(AuthSessionPtr session);
    void claimSessionAccount();
    void releaseSessionAccount();

    void appendStep(unique_qobject_ptr<LaunchStep> step);
    void prependStep(unique_qobject_ptr<LaunchStep> step);
    void setCensorFilter(QMap<QString, QString> filter);

    InstancePtr instance() const
    {
        return m_instance;
    }

    void setPid(qint64 pid)
    {
        m_pid = pid;
    }

    qint64 pid() const
    {
        return m_pid;
    }

    void setHeadless(bool headless) noexcept
    {
        m_headless = headless;
    }

    [[nodiscard]] bool isHeadless() const noexcept
    {
        return m_headless;
    }

    void markGameLaunched();

    [[nodiscard]] bool gameLaunched() const noexcept
    {
        return m_game_launched;
    }

    void markGameFinished() noexcept
    {
        m_game_finished = true;
    }

    [[nodiscard]] bool gameFinished() const noexcept
    {
        return m_game_finished;
    }

    void setGameAborted(bool aborted) noexcept
    {
        m_game_aborted = aborted;
    }

    [[nodiscard]] bool gameAborted() const noexcept
    {
        return m_game_aborted;
    }

    [[nodiscard]] bool wasAborted() const noexcept
    {
        return m_was_aborted;
    }

    void setProcessCrashed(bool crashed) noexcept
    {
        m_process_crashed = crashed;
    }

    [[nodiscard]] bool processCrashed() const noexcept
    {
        return m_process_crashed;
    }

    void setExitCode(int code) noexcept
    {
        m_exit_code = code;
        m_has_exit_code = true;
    }

    [[nodiscard]] bool hasExitCode() const noexcept
    {
        return m_has_exit_code;
    }

    [[nodiscard]] int exitCode() const noexcept
    {
        return m_exit_code;
    }

    /**
     * @brief prepare the process for launch (for multi-stage launch)
     */
    virtual void executeTask() override;

    /**
     * @brief launch the armed instance
     */
    void proceed();

    /**
     * @brief abort launch
     */
    bool abort() override;

    bool canAbort() const override;

    [[nodiscard]] bool requestGameStop();

    /**
     * @brief pause or resume the running game
     */
    bool canSuspend() const;
    bool isSuspended() const;
    bool suspend();
    bool resume();

    LogModel* getLogModel();
    void clearLog();

public:
    void substituteVariables(QStringList& args) const;
    QString censorPrivateInfo(QString in) const;

protected: /* methods */
    virtual void emitFailed(QString reason) override;
    virtual void emitSucceeded() override;

Q_SIGNALS:
    /**
     * @brief emitted when the launch preparations are done
     */
    void readyForLaunch();

    void requestProgress(Task* task);

    void requestLogging();

    void logLineAdded(const QString& line, MessageLevel::Enum level);

    void gameStarted(qint64 pid);

public Q_SLOTS:
    void onLogLines(const QStringList& lines,
                    MessageLevel::Enum level = MessageLevel::Launcher);
    void onLogLine(QString line,
                   MessageLevel::Enum level = MessageLevel::Launcher);
    void onReadyForLaunch();
    void onStepFinished();
    void onProgressReportingRequested();
    void onSuspendStateChanged();

private: /*methods */
    void finalizeSteps(bool successful, const QString& error);
    void appendParsedItems(const QList<MinecraftLogParser::Item>& items,
                           MessageLevel::Enum streamlevel);
    void flushLogParsers();

protected: /* data */
    InstancePtr m_instance;
    unique_qobject_ptr<LogModel> m_logModel;
    MinecraftLogParser::LogParser m_stdout_parser;
    MinecraftLogParser::LogParser m_stderr_parser;
    std::deque<unique_qobject_ptr<LaunchStep>> m_steps;
    QMap<QString, QString> m_censorFilter;
    int currentStep = -1;
    State state = NotStarted;
    qint64 m_pid = -1;
    bool m_headless = false;
    bool m_game_launched = false;
    bool m_game_finished = false;
    bool m_game_aborted = false;
    bool m_failed = false;
    bool m_was_aborted = false;
    bool m_abort_pending = false;
    bool m_process_crashed = false;
    bool m_has_exit_code = false;
    int m_exit_code = 0;
    QString m_fail_reason;
    std::vector<int> m_started_steps;
    MinecraftAccountPtr m_account_to_claim;
    bool m_account_claimed = false;
};
