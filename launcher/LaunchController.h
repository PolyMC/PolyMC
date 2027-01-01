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
#include <QStringView>
#include <QWidget>
#include <utility>
#include "minecraft/MinecraftInstance.h"
#include <tools/BaseProfiler.h>

#include "QObjectPtr.h"
#include "Result.h"
#include "tasks/Task.h"
#include "launch/LaunchTask.h"
#include "minecraft/launch/MinecraftServerTarget.h"
#include "minecraft/auth/AuthSession.h"
#include "minecraft/auth/MinecraftAccount.h"

class AccountList;
class AccountTask;
class InstanceWindow;
class LaunchController : public Task
{
    Q_OBJECT
public:
    enum class FailureKind
    {
        None,
        Launch,
        Authentication,
        Network,
        UserActionNeeded,
    };

    enum class AccountLookupError
    {
        NotFound,
        Ambiguous,
    };

    struct AccountLookupFailure
    {
        AccountLookupError kind = AccountLookupError::NotFound;
        QString message;
    };

    struct LoginDecision
    {
        enum class Action
        {
            Ready,
            NeedsRefresh,
            NeedsProfileSetup,
            NeedsDemoConfirmation,
            Failed,
        };

        Action action = Action::Failed;
        AuthSessionPtr session;
        FailureKind failure_kind = FailureKind::None;
        QString error;
        QString dialog_title;
    };

    struct PreflightError
    {
        FailureKind failure_kind = FailureKind::Launch;
        bool already_running = false;
        QString message;
    };

    void executeTask() override;

    LaunchController(QObject* parent = nullptr);
    ~LaunchController() override;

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

    void setHeadless(bool headless) noexcept
    {
        m_headless = headless;
    }

    [[nodiscard]] bool isHeadless() const noexcept
    {
        return m_headless;
    }

    void setNonInteractive(bool noninteractive) noexcept
    {
        m_noninteractive = noninteractive;
    }

    [[nodiscard]] bool isNonInteractive() const noexcept
    {
        return m_noninteractive || m_headless;
    }

    void setOfflinePlayerName(QString name)
    {
        m_offlinePlayerName = std::move(name);
    }

    void setAccountList(AccountList* accounts) noexcept
    {
        m_accountList = accounts;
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

    [[nodiscard]] FailureKind failureKind() const noexcept
    {
        return m_failureKind;
    }

    [[nodiscard]] LaunchTask* launchTask() const noexcept
    {
        return m_launcher.data();
    }

    [[nodiscard]] bool requestGameStop();
    [[nodiscard]] bool abortNow();

    bool abort() override;

    [[nodiscard]] static Result<> validateOfflinePlayerName(QStringView name);
    [[nodiscard]] static MinecraftAccountPtr selectAccountForInstance(
        MinecraftInstance& instance, const AccountList& accounts);
    [[nodiscard]] static Result<MinecraftAccountPtr, AccountLookupFailure>
    resolveAccount(const AccountList& accounts, QStringView identifier);
    [[nodiscard]] static LoginDecision evaluateLogin(
        const MinecraftAccountPtr& account, bool online, bool demo,
        bool supports_demo, const QString& offline_player_name,
        bool interactive = false, const QString& refresh_error = QString(),
        bool refresh_attempted = false);
    [[nodiscard]] static Result<MinecraftAccountPtr, PreflightError>
    validateNonInteractiveLaunch(MinecraftInstance& instance,
                                 const AccountList* accounts,
                                 MinecraftAccountPtr target_account,
                                 bool online, bool demo,
                                 const QString& offline_player_name,
                                 bool check_instance_ready = true);

Q_SIGNALS:
    void launchTaskCreated(LaunchTask* task);

private:
    AccountList* accountList() const;
    void failWith(FailureKind kind, QString reason);
    void login();
    void continueHeadlessLogin();
    void launchInstance();
    void decideAccount();
    void onProfilerReady(const QString& message);
    void onProfilerAborted(const QString& message);

private Q_SLOTS:
    void readyForLaunch();

    void onSucceeded();
    void onFailed(QString reason);
    void onProgressRequested(Task* task);
    void onAccountRefreshFailed(QString reason);
    void onAccountRefreshFinished();

private:
    BaseProfilerFactory* m_profiler = nullptr;
    bool m_online = true;
    bool m_demo = false;
    bool m_headless = false;
    bool m_noninteractive = false;
    bool m_refreshAttempted = false;
    FailureKind m_failureKind = FailureKind::None;
    QString m_offlinePlayerName;
    QString m_refreshError;
    AccountList* m_accountList = nullptr;
    InstancePtr m_instance;
    QPointer<QWidget> m_parentWidget;
    MinecraftAccountPtr m_accountToUse = nullptr;
    AuthSessionPtr m_session;
    QPointer<AccountTask> m_accountRefreshTask;
    QPointer<LaunchTask> m_launcher;
    MinecraftServerTargetPtr m_serverToJoin;
    QEventLoopLocker m_event_loop_locker;
};
