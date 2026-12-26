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

#include "FetchFlameAPIKey.h"
#include "Logging.h"

#include <QDebug>
#include <QJsonDocument>
#include <QNetworkRequest>
#include <QUrl>

#include <BuildConfig.h>
#include <Json.h>

using namespace Qt::StringLiterals;

FetchFlameAPIKey::FetchFlameAPIKey(QObject* parent) : NetAction(parent)
{
    setUrl(QUrl(BuildConfig.FLAME_API_KEY_API_URL));
}

QString FetchFlameAPIKey::initialStatus() const
{
    return tr("Fetching Curseforge core API key");
}

QNetworkReply* FetchFlameAPIKey::sendRequest(QNetworkAccessManager& network,
                                             QNetworkRequest& request)
{
    return network.get(request);
}

bool FetchFlameAPIKey::handleResponse(QNetworkReply& /*reply*/,
                                      const QByteArray& body)
{
    const QJsonDocument doc = QJsonDocument::fromJson(body);
    try
    {
        const auto obj = Json::requireObject(doc);
        const bool success = Json::requireBoolean(obj, u"ok"_s);
        if (success)
        {
            m_result = Json::requireString(obj, u"token"_s);
            return true;
        }
        emitFailed(tr("The API returned an output indicating failure."));
    }
    catch (const Json::JsonException&)
    {
        qCCritical(lcNet) << "Output:" << body;
        emitFailed(tr("The API returned an unexpected JSON output."));
    }
    return false;
}

#include "moc_FetchFlameAPIKey.cpp"
