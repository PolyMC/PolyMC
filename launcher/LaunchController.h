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
#include <QEventLoopLocker>
#include <QObject>
#include <QPointer>
#include <QString>
#include <QWidget>
#include <utility>
#include "minecraft/MinecraftInstance.h"
#include <tools/BaseProfiler.h>

#include "QObjectPtr.h"
#include "tasks/Task.h"
#include "launch/LaunchTask.h"
#include "minecraft/launch/MinecraftServerTarget.h"
#include "minecraft/auth/AuthSession.h"
#include "minecraft/auth/MinecraftAccount.h"

class InstanceWindow;
class LaunchController : public Task
{
    Q_OBJECT
public:
    void executeTask() override;

    LaunchController(QObject* parent = nullptr);
    virtual ~LaunchController() {};

    void setInstance(InstancePtr instance)
    {
        m_instance = std::move(instance);
    }

    InstancePtr instance() const
    {
        return m_instance;
    }

    void setOnline(bool online)
    {
        m_online = online;
    }

    void setDemo(bool demo)
    {
        m_demo = demo;
    }

    void setProfiler(BaseProfilerFactory* profiler)
    {
        m_profiler = profiler;
    }

    void setParentWidget(QWidget* widget)
    {
        m_parentWidget = widget;
    }

    void setServerToJoin(MinecraftServerTargetPtr target)
    {
        m_serverToJoin = std::move(target);
    }

    void setAccountToUse(MinecraftAccountPtr account)
    {
        m_accountToUse = std::move(account);
    }

    QString id() const
    {
        return m_instance->id();
    }

    bool abort() override;

private:
    void login();
    void launchInstance();
    void decideAccount();
    void onProfilerReady(const QString& message);
    void onProfilerAborted(const QString& message);

private Q_SLOTS:
    void readyForLaunch();

    void onSucceeded();
    void onFailed(QString reason);
    void onProgressRequested(Task* task);

private:
    BaseProfilerFactory* m_profiler = nullptr;
    bool m_online = true;
    bool m_demo = false;
    InstancePtr m_instance;
    QWidget* m_parentWidget = nullptr;
    MinecraftAccountPtr m_accountToUse = nullptr;
    AuthSessionPtr m_session;
    QPointer<LaunchTask> m_launcher;
    MinecraftServerTargetPtr m_serverToJoin;
    QEventLoopLocker m_event_loop_locker;
};
