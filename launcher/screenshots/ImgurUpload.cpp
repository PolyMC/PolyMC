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
#include "BuildConfig.h"
#include "Application.h"

#include <QNetworkRequest>
#include <QHttpMultiPart>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonParseError>
#include <QHttpPart>
#include <QFile>
#include <QByteArray>
#include <QUrl>
#include <QDebug>

ImgurUpload::ImgurUpload(ScreenShot::Ptr shot) : NetAction(), m_shot(shot)
{
    m_url = BuildConfig.IMGUR_BASE_URL + "upload.json";
    m_state = State::Inactive;
}

void ImgurUpload::executeTask()
{
    m_state = Task::State::Running;
    QNetworkRequest request(m_url);
    request.setHeader(QNetworkRequest::UserAgentHeader,
                      APPLICATION->getUserAgentUncached().toUtf8());
    request.setRawHeader("Authorization", QString("Client-ID %1")
                                              .arg(BuildConfig.IMGUR_CLIENT_ID)
                                              .toStdString()
                                              .c_str());
    request.setRawHeader("Accept", "application/json");

    QFile f(m_shot->m_file.absoluteFilePath());
    if (!f.open(QFile::ReadOnly))
    {
        emitFailed();
        return;
    }

    QHttpMultiPart* multipart =
        new QHttpMultiPart(QHttpMultiPart::FormDataType);
    QHttpPart filePart;
    filePart.setBody(f.readAll().toBase64());
    filePart.setHeader(QNetworkRequest::ContentTypeHeader, "image/png");
    filePart.setHeader(QNetworkRequest::ContentDispositionHeader,
                       "form-data; name=\"image\"");
    multipart->append(filePart);
    QHttpPart typePart;
    typePart.setHeader(QNetworkRequest::ContentDispositionHeader,
                       "form-data; name=\"type\"");
    typePart.setBody("base64");
    multipart->append(typePart);
    QHttpPart namePart;
    namePart.setHeader(QNetworkRequest::ContentDispositionHeader,
                       "form-data; name=\"name\"");
    namePart.setBody(m_shot->m_file.baseName().toUtf8());
    multipart->append(namePart);

    QNetworkReply* rep = m_network->post(request, multipart);
    // The reply needs the data until it's done, so let it own (and later
    // delete) it
    multipart->setParent(rep);

    if (m_reply)
    {
        m_reply->disconnect(this);
    }
    m_reply.reset(rep);
    connect(rep, &QNetworkReply::uploadProgress, this,
            &ImgurUpload::downloadProgress);
    connect(rep, &QNetworkReply::finished, this,
            &ImgurUpload::downloadFinished);
    connect(rep, &QNetworkReply::errorOccurred, this,
            &ImgurUpload::downloadError);
}
void ImgurUpload::downloadError(QNetworkReply::NetworkError /*error*/)
{
    if (!m_reply)
    {
        return;
    }
    // Failure is handled in downloadFinished() after Qt finishes the reply.
    qCritical() << "ImgurUpload failed with error" << m_reply->errorString();
}
void ImgurUpload::downloadFinished()
{
    if (!m_reply)
    {
        return;
    }
    m_reply->disconnect(this);
    const auto error = m_reply->error();
    const QString errorString = m_reply->errorString();
    const QByteArray data = m_reply->readAll();
    m_reply.reset();

    if (error != QNetworkReply::NoError)
    {
        qCritical() << "ImgurUpload failed with error" << errorString
                    << "Server reply:\n"
                    << data;
        emitFailed(errorString);
        return;
    }

    QJsonParseError jsonError;
    QJsonDocument doc = QJsonDocument::fromJson(data, &jsonError);
    if (jsonError.error != QJsonParseError::NoError)
    {
        qDebug() << "imgur server did not reply with JSON"
                 << jsonError.errorString();
        emitFailed();
        return;
    }
    auto object = doc.object();
    if (!object.value("success").toBool())
    {
        qDebug() << "Screenshot upload not successful:" << doc.toJson();
        emitFailed();
        return;
    }
    const QJsonObject uploaded = object.value("data").toObject();
    m_shot->m_imgurId = uploaded.value("id").toString();
    m_shot->m_url = uploaded.value("link").toString();
    m_shot->m_imgurDeleteHash = uploaded.value("deletehash").toString();
    emitSucceeded();
    return;
}
void ImgurUpload::downloadProgress(qint64 bytesReceived, qint64 bytesTotal)
{
    setProgress(bytesReceived, bytesTotal);
}

#include "moc_ImgurUpload.cpp"
