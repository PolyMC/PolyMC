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

#include "CapeChange.h"

#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkRequest>
#include <QUrl>

#include <utility>

using namespace Qt::StringLiterals;

CapeChange::CapeChange(QObject* parent, QString token, QString cape)
    : NetAction(parent),
      m_cape_id(std::move(cape)),
      m_token(std::move(token))
{
    setUrl(QUrl(
        u"https://api.minecraftservices.com/minecraft/profile/capes/active"_s));
}

QString CapeChange::initialStatus() const
{
    return m_cape_id.isEmpty() ? tr("Removing cape") : tr("Equipping cape");
}

void CapeChange::prepareRequest(QNetworkRequest& request)
{
    NetAction::prepareRequest(request);
    request.setRawHeader("Authorization"_ba,
                         QString(u"Bearer %1"_s).arg(m_token).toUtf8());
    if (!m_cape_id.isEmpty())
    {
        request.setHeader(QNetworkRequest::ContentTypeHeader,
                          "application/json"_ba);
    }
}

QNetworkReply* CapeChange::sendRequest(QNetworkAccessManager& network,
                                       QNetworkRequest& request)
{
    if (m_cape_id.isEmpty())
    {
        return network.deleteResource(request);
    }
    const QJsonObject payload{{u"capeId"_s, m_cape_id}};
    return network.put(request, QJsonDocument(payload).toJson(
                                    QJsonDocument::Compact));
}

#include "moc_CapeChange.cpp"
