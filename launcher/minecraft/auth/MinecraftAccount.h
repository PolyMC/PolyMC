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
#include <QPointer>
#include <QString>
#include <QStringView>
#include <QJsonObject>
#include <QPixmap>

#include "AuthSession.h"
#include "AccountData.h"
#include "Result.h"

#include <cstddef>
#include <memory>

class Task;
class AccountTask;
class MinecraftAccount;

using MinecraftAccountPtr = std::shared_ptr<MinecraftAccount>;

/**
 * Object that stores information about a certain Mojang account.
 *
 * Said information may include things such as that account's username, client
 * token, and access token if the user chose to stay logged in.
 */
class MinecraftAccount : public QObject
{
    Q_OBJECT
    Q_DISABLE_COPY_MOVE(MinecraftAccount)
public: /* construction */
    //! Default constructor
    explicit MinecraftAccount(QObject* parent = nullptr);
    ~MinecraftAccount() override;

    static MinecraftAccountPtr createAuthlibInjectorFromUsername(
        const QString& username, const QString& url);

    static MinecraftAccountPtr createBlankMSA();

    static MinecraftAccountPtr createOffline(const QString& username);

    static Result<> validateOfflineUsername(QStringView username,
                                            bool ignore_rules = false);

    static MinecraftAccountPtr loadFromJsonV3(const QJsonObject& json);

    //! Saves a MinecraftAccount to a JSON object and returns it.
    QJsonObject saveToJson() const;

public: /* manipulation */
    /**
     * Attempt to login. Empty password means we use the token.
     * If the attempt fails because we already are performing some task, it
     * returns false.
     */
    AccountTask* login(const QString& password);

    AccountTask* loginMSA();

    AccountTask* loginOffline();

    AccountTask* refresh();

    AccountTask* currentTask() const;

public: /* queries */
    QString internalId() const
    {
        return data->internalId;
    }

    QString accountDisplayString() const
    {
        return data->accountDisplayString();
    }

    QString mojangUserName() const
    {
        return data->userName();
    }

    QString accessToken() const
    {
        return data->accessToken();
    }

    QString profileId() const
    {
        return data->profileId();
    }

    QString profileName() const
    {
        return data->profileName();
    }

    bool isActive() const;

    bool isInUse() const noexcept
    {
        return m_use_count > 0;
    }

    void incrementUses();
    void decrementUses();

    bool isMSA() const
    {
        return data->type == AccountType::MSA;
    }

    bool isOffline() const
    {
        return data->type == AccountType::Offline;
    }

    bool ownsMinecraft() const
    {
        return data->minecraftEntitlement.ownsMinecraft;
    }

    bool hasProfile() const
    {
        return data->profileId().size() != 0;
    }

    QString typeString() const
    {
        switch (data->type)
        {
            case AccountType::MSA:
            {
                return QStringLiteral("msa");
            }
            break;
            case AccountType::AuthlibInjector:
            {
                return QStringLiteral("authlib-injector");
            }
            break;
            case AccountType::Offline:
            {
                return QStringLiteral("offline");
            }
            break;
            default:
            {
                return QStringLiteral("unknown");
            }
        }
    }

    QString typeDisplayName() const;

    QPixmap getFace() const;

    //! Returns the current state of the account
    AccountState accountState() const;

    AccountData* accountData() const
    {
        return data.get();
    }

    bool shouldRefresh() const;

    void fillSession(AuthSessionPtr session);

Q_SIGNALS:
    /**
     * This signal is emitted when the account changes
     */
    void changed();

    void activityChanged(bool active);

    // TODO: better signalling for the various possible state changes -
    // especially errors

protected: /* variables */
    AccountDataPtr data;

    // current task we are executing here
    QPointer<AccountTask> m_currentTask;
    size_t m_use_count = 0;

private Q_SLOTS:
    void authSucceeded();
    void authFailed(QString reason);

private:
    AccountTask* startTask(AccountTask* task);
    void clearCurrentTask();
    void authAborted();
};
