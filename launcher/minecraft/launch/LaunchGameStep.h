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

#include <QString>
#include <QStringList>
#include <utility>

#include "LoggedProcess.h"
#include "MinecraftServerTarget.h"
#include "launch/LaunchStep.h"
#include "minecraft/auth/AuthSession.h"

class LaunchGameStep final : public LaunchStep
{
    Q_OBJECT
public:
    enum class Mode
    {
        LauncherPart,
        DirectJava,
    };

    LaunchGameStep(LaunchTask* parent, Mode mode);
    ~LaunchGameStep() override = default;

    void executeTask() override;
    bool abort() override;
    bool requestGracefulStop() override;
    void proceed() override;
    bool canAbort() const override
    {
        return true;
    }
    bool canSuspend() const override
    {
        return m_process.canSuspend();
    }
    bool isSuspended() const override
    {
        return m_process.isSuspended();
    }
    bool suspend() override
    {
        return m_process.suspend();
    }
    bool resume() override
    {
        return m_process.resume();
    }

    void setWorkingDirectory(const QString& directory);
    void setAuthSession(AuthSessionPtr session)
    {
        m_session = std::move(session);
    }
    void setServerToJoin(MinecraftServerTargetPtr target)
    {
        m_server_to_join = std::move(target);
    }

private Q_SLOTS:
    void onStateChanged(LoggedProcess::State state);
    void closeWindowsOnLogin(QStringList lines);

private:
    Mode m_mode;
    LoggedProcess m_process;
    AuthSessionPtr m_session;
    QString m_launch_script;
    MinecraftServerTargetPtr m_server_to_join;
    bool m_may_proceed = false;
};
