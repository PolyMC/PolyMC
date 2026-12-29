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

#include <QByteArray>
#include <QList>
#include <QNetworkReply>
#include <QObject>
#include <QPointer>
#include <QString>
#include <QUrl>

#include <deque>

#include "minecraft/auth/AccountData.h"
#include "tasks/Task.h"

class AuthRequest;
class MSAOAuth;

enum class AccountTaskState
{
    STATE_CREATED,
    STATE_WORKING,
    STATE_SUCCEEDED,
    STATE_DISABLED,     //!< MSA Client ID has changed. Tell user to relogin
    STATE_FAILED_SOFT,  //!< soft failure. authentication went through partially
    STATE_FAILED_HARD,  //!< hard failure. main tokens are invalid
    STATE_FAILED_GONE,  //!< hard failure. account no longer exists
    STATE_OFFLINE       //!< network / offline failure
};

class AccountTask final : public Task
{
    Q_OBJECT
public:
    enum class Flow
    {
        MSALogin,
        MSARefresh,
        AuthlibInjectorLogin,
        AuthlibInjectorRefresh,
        Offline,
    };

    AccountTask(AccountDataPtr data, Flow flow, QString password = {},
                QObject* parent = nullptr);
    ~AccountTask() override;

    [[nodiscard]] AccountTaskState taskState() const noexcept
    {
        return m_task_state;
    }

    void executeTask() override;
    bool abort() override;

Q_SIGNALS:
    void showVerificationUriAndCode(const QUrl& uri, const QString& code,
                                    int expires);
    void hideVerificationUriAndCode();

private Q_SLOTS:
    void onMsaFinished(AccountTaskState state, QString message);
    void onRequestDone(QNetworkReply::NetworkError error, QByteArray data,
                       QList<QNetworkReply::RawHeaderPair> headers);

private:
    enum class Stage
    {
        None,
        MSALogin,
        MSARefresh,
        XboxUser,
        XboxAuthLive,
        XboxAuthMojang,
        LauncherLogin,
        Entitlements,
        MinecraftProfile,
        AuthlibDiscover,
        YggdrasilAuth,
        MojangProfile,
        GetSkin,
        OfflineComplete,
    };

    [[nodiscard]] QString stateMessage() const;
    [[nodiscard]] QString describeStage(Stage stage) const;
    [[nodiscard]] static const char* stageName(Stage stage) noexcept;
    bool changeState(AccountTaskState state, QString reason = {});
    void finishStage(AccountTaskState state, QString message = {});
    void nextStage();
    void startStage(Stage stage);
    void stopActiveRequest();

    void sendGet(const QNetworkRequest& request);
    void sendPost(const QNetworkRequest& request, const QByteArray& body);

    void startXboxUser();
    void startXboxAuth(const QString& party);
    void startLauncherLogin();
    void startEntitlements();
    void startMinecraftProfile();
    void startAuthlibDiscover();
    void startYggdrasilAuth();
    void startMojangProfile();
    void startGetSkin();

    void handleXboxUser(QNetworkReply::NetworkError error,
                        const QByteArray& data, const QString& errorstring);
    void handleXboxAuth(QNetworkReply::NetworkError error,
                        const QByteArray& data, const QString& errorstring,
                        Token& target, const QString& kind);
    bool handleXboxStsError(QNetworkReply::NetworkError error,
                            const QByteArray& data, const QString& kind);
    void handleLauncherLogin(QNetworkReply::NetworkError error,
                             const QByteArray& data,
                             const QString& errorstring);
    void handleEntitlements(QNetworkReply::NetworkError error,
                            const QByteArray& data, const QString& errorstring);
    void handleMinecraftProfile(QNetworkReply::NetworkError error,
                                const QByteArray& data, int httpstatus,
                                const QString& errorstring, bool mojang);
    void handleAuthlibDiscover(
        const QList<QNetworkReply::RawHeaderPair>& headers,
        const QUrl& effectiveurl);
    void handleYggdrasil(QNetworkReply::NetworkError error,
                         const QByteArray& data, int httpstatus,
                         const QString& errorstring);
    void failYggdrasilOffline(const QString& message);
    void handleGetSkin(QNetworkReply::NetworkError error,
                       const QByteArray& data);

    AccountDataPtr m_data;
    QString m_password;
    AccountTaskState m_task_state = AccountTaskState::STATE_CREATED;
    Stage m_current_stage = Stage::None;
    std::deque<Stage> m_stages;
    QPointer<AuthRequest> m_request;
    QPointer<MSAOAuth> m_msa_oauth;
};
