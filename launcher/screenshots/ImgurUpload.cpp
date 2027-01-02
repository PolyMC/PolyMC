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

#include "ImgurUpload.h"
#include "Logging.h"

#include <QByteArray>
#include <QDebug>
#include <QFile>
#include <QHttpMultiPart>
#include <QHttpPart>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonParseError>
#include <QNetworkRequest>
#include <QUrl>

#include <utility>

#include "BuildConfig.h"
#include "LauncherServices.h"

using namespace Qt::StringLiterals;

ImgurUpload::ImgurUpload(ScreenShot::Ptr shot)
    : NetAction(), m_shot(std::move(shot))
{
    setUrl(QUrl(QString::fromUtf8(BuildConfig.IMGUR_BASE_URL) + "upload.json"_L1));
}

QString ImgurUpload::initialStatus() const
{
    return tr("Uploading");
}

void ImgurUpload::prepareRequest(QNetworkRequest& request)
{
    request.setHeader(QNetworkRequest::UserAgentHeader,
                      LAUNCHER_SERVICES->getUserAgentUncached().toUtf8());
    request.setRawHeader(
        "Authorization"_ba,
        u"Client-ID %1"_s.arg(QString::fromUtf8(BuildConfig.IMGUR_CLIENT_ID)).toUtf8());
    request.setRawHeader("Accept"_ba, "application/json"_ba);
}

QNetworkReply* ImgurUpload::sendRequest(QNetworkAccessManager& network,
                                        QNetworkRequest& request)
{
    QFile file(m_shot->m_file.absoluteFilePath());
    if (!file.open(QFile::ReadOnly))
    {
        emitFailed(file.errorString());
        return nullptr;
    }

    auto* multipart = new QHttpMultiPart(QHttpMultiPart::FormDataType);
    QHttpPart file_part;
    file_part.setBody(file.readAll().toBase64());
    file_part.setHeader(QNetworkRequest::ContentTypeHeader, "image/png"_ba);
    file_part.setHeader(QNetworkRequest::ContentDispositionHeader,
                        "form-data; name=\"image\""_ba);
    multipart->append(file_part);

    QHttpPart type_part;
    type_part.setHeader(QNetworkRequest::ContentDispositionHeader,
                        "form-data; name=\"type\""_ba);
    type_part.setBody("base64"_ba);
    multipart->append(type_part);

    QHttpPart name_part;
    name_part.setHeader(QNetworkRequest::ContentDispositionHeader,
                        "form-data; name=\"name\""_ba);
    name_part.setBody(m_shot->m_file.baseName().toUtf8());
    multipart->append(name_part);

    QNetworkReply* reply = network.post(request, multipart);
    multipart->setParent(reply);
    return reply;
}

Result<> ImgurUpload::handleResponse(QNetworkReply& /*reply*/,
                                     const QByteArray& body)
{
    QJsonParseError json_error;
    const QJsonDocument doc = QJsonDocument::fromJson(body, &json_error);
    if (json_error.error != QJsonParseError::NoError)
    {
        qCDebug(lcNet) << "Imgur server did not reply with JSON:"
                       << json_error.errorString();
        return Unexpected(
            tr("Imgur server did not reply with valid JSON: %1")
                .arg(json_error.errorString()));
    }

    const QJsonObject object = doc.object();
    if (!object.value("success"_L1).toBool())
    {
        qCDebug(lcNet) << "Screenshot upload not successful:" << doc.toJson();
        return Unexpected(tr("Imgur screenshot upload failed."));
    }

    const QJsonObject uploaded = object.value("data"_L1).toObject();
    m_shot->m_imgurId = uploaded.value("id"_L1).toString();
    m_shot->m_url = uploaded.value("link"_L1).toString();
    m_shot->m_imgurDeleteHash = uploaded.value("deletehash"_L1).toString();
    return {};
}

#include "moc_ImgurUpload.cpp"
