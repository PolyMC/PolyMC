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
#include <QNetworkReply>
#include <QString>
#include <QTimer>
#include <QUrl>

#include "QObjectPtr.h"
#include "minecraft/auth/AuthStep.h"

class MSAStep : public AuthStep
{
    Q_OBJECT
    Q_DISABLE_COPY_MOVE(MSAStep)

public:
    enum Action
    {
        Refresh,
        Login
    };

    explicit MSAStep(AccountDataPtr data, Action action);
    ~MSAStep() noexcept override;

    void perform() override;
    void abort() override;

    QString describe() override;

private Q_SLOTS:
    void onDeviceCodeFinished();
    void onPollTimeout();
    void onPollReplyFinished();
    void onPollExpired();
    void onRefreshFinished();

private:
    void startLogin();
    void startRefresh();
    void startPolling(int expires, int interval);
    void stopPolling();
    void abortReply();
    void postForm(const QUrl& url, const QByteArray& payload,
                  void (MSAStep::*slot)());
    void failHard(const QString& message);
    void failGone(const QString& message);
    void failOffline(const QString& message);

    Action m_action;
    QString m_clientid;
    QString m_devicecode;
    QTimer m_expirationtimer;
    QTimer m_polltimer;
    unique_qobject_ptr<QNetworkReply> m_reply;
    int m_pollinterval = 5;
    bool m_expired = false;
};
