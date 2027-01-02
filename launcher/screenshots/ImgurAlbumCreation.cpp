// SPDX-License-Identifier: GPL-3.0-only
/*
 *  PolyMC - Minecraft Launcher
 *  Copyright (c) 2022 flowln <flowlnlnln@gmail.com>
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

#include "ImgurAlbumCreation.h"
#include "Logging.h"

#include <QByteArray>
#include <QDebug>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonParseError>
#include <QNetworkRequest>
#include <QStringList>
#include <QUrl>

#include <utility>

#include "BuildConfig.h"
#include "LauncherServices.h"

using namespace Qt::StringLiterals;

ImgurAlbumCreation::ImgurAlbumCreation(QList<ScreenShot::Ptr> screenshots)
    : NetAction(), m_screenshots(std::move(screenshots))
{
    setUrl(QUrl(QString::fromUtf8(BuildConfig.IMGUR_BASE_URL) + "album.json"_L1));
}

QString ImgurAlbumCreation::initialStatus() const
{
    return tr("Creating album");
}

void ImgurAlbumCreation::prepareRequest(QNetworkRequest& request)
{
    request.setHeader(QNetworkRequest::UserAgentHeader,
                      LAUNCHER_SERVICES->getUserAgentUncached().toUtf8());
    request.setHeader(QNetworkRequest::ContentTypeHeader,
                      "application/x-www-form-urlencoded"_ba);
    request.setRawHeader(
        "Authorization"_ba,
        u"Client-ID %1"_s.arg(QString::fromUtf8(BuildConfig.IMGUR_CLIENT_ID)).toUtf8());
    request.setRawHeader("Accept"_ba, "application/json"_ba);
}

QNetworkReply* ImgurAlbumCreation::sendRequest(QNetworkAccessManager& network,
                                               QNetworkRequest& request)
{
    QStringList hashes;
    for (const auto& shot : std::as_const(m_screenshots))
    {
        hashes.append(shot->m_imgurDeleteHash);
    }

    const QByteArray data = "deletehashes="_ba + hashes.join(u',').toUtf8() +
                            "&title=Minecraft%20Screenshots&privacy=hidden"_ba;
    return network.post(request, data);
}

Result<> ImgurAlbumCreation::handleResponse(QNetworkReply& /*reply*/,
                                            const QByteArray& body)
{
    QJsonParseError json_error;
    const QJsonDocument doc = QJsonDocument::fromJson(body, &json_error);
    if (json_error.error != QJsonParseError::NoError)
    {
        qCDebug(lcNet) << json_error.errorString();
        return Unexpected(
            tr("Imgur server did not reply with valid JSON: %1")
                .arg(json_error.errorString()));
    }

    const QJsonObject object = doc.object();
    if (!object.value("success"_L1).toBool())
    {
        qCDebug(lcNet) << doc.toJson();
        return Unexpected(tr("Imgur album creation failed."));
    }

    const QJsonObject album = object.value("data"_L1).toObject();
    m_delete_hash = album.value("deletehash"_L1).toString();
    m_id = album.value("id"_L1).toString();
    return {};
}

#include "moc_ImgurAlbumCreation.cpp"
