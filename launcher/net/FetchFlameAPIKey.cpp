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

#include <utility>

using namespace Qt::StringLiterals;

FetchFlameAPIKey::FetchFlameAPIKey(QObject* parent)
    : FetchFlameAPIKey(QUrl(BuildConfig.FLAME_API_KEY_API_URL), parent)
{
}

FetchFlameAPIKey::FetchFlameAPIKey(const QUrl& url, QObject* parent)
    : NetAction(parent)
{
    setUrl(url);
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

Result<> FetchFlameAPIKey::handleResponse(QNetworkReply& /*reply*/,
                                          const QByteArray& body)
{
    const auto doc = Json::requireDocument(body);
    if (!doc)
    {
        qCCritical(lcNet) << "Output:" << body;
        return Unexpected(tr("The API returned an unexpected JSON output: %1")
                              .arg(doc.error()));
    }
    const auto obj = Json::requireObject(doc.value());
    if (!obj)
    {
        qCCritical(lcNet) << "Output:" << body;
        return Unexpected(tr("The API returned an unexpected JSON output: %1")
                              .arg(obj.error()));
    }
    const auto success = Json::requireBoolean(obj.value(), u"ok"_s);
    if (!success)
    {
        qCCritical(lcNet) << "Output:" << body;
        return Unexpected(tr("The API returned an unexpected JSON output: %1")
                              .arg(success.error()));
    }
    if (success.value())
    {
        auto token = Json::requireString(obj.value(), u"token"_s);
        if (!token)
        {
            qCCritical(lcNet) << "Output:" << body;
            return Unexpected(
                tr("The API returned an unexpected JSON output: %1")
                    .arg(token.error()));
        }
        m_result = std::move(token).value();
        return {};
    }
    return Unexpected(tr("The API returned an output indicating failure."));
}

#include "moc_FetchFlameAPIKey.cpp"
