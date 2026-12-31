// SPDX-License-Identifier: GPL-3.0-only
/*
 *  PolyMC - Minecraft Launcher
 *  Copyright (C) 2022 Lenny McLennington <lenny@sneed.church>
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
 */

#pragma once

#include <QString>

#include "net/NetAction.h"

class FetchFlameAPIKey : public NetAction
{
    Q_OBJECT
    Q_DISABLE_COPY_MOVE(FetchFlameAPIKey)

public:
    explicit FetchFlameAPIKey(QObject* parent = nullptr);
    explicit FetchFlameAPIKey(const QUrl& url, QObject* parent = nullptr);

    QString m_result;

protected:
    QString initialStatus() const override;
    QNetworkReply* sendRequest(QNetworkAccessManager& network,
                               QNetworkRequest& request) override;
    Result<> handleResponse(QNetworkReply& reply,
                            const QByteArray& body) override;
};
