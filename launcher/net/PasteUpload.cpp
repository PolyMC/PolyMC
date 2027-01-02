// SPDX-License-Identifier: GPL-3.0-only
/*
 *  PolyMC - Minecraft Launcher
 *  Copyright (C) 2022 Lenny McLennington <lenny@sneed.church>
 *  Copyright (C) 2022 Swirl <swurl@swurl.xyz>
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

#include "PasteUpload.h"
#include "Logging.h"

#include <QDateTime>
#include <QDebug>
#include <QHttpMultiPart>
#include <QHttpPart>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkRequest>
#include <QUrl>

#include <utility>

#include "LauncherServices.h"

using namespace Qt::StringLiterals;

std::array<PasteUpload::PasteTypeInfo, 4> PasteUpload::PasteTypes = {
    {{u"0x0.st"_s, u"https://0x0.st"_s, QString()},
     {u"hastebin"_s, u"https://hst.sh"_s, u"/documents"_s},
     {u"paste.gg"_s, u"https://paste.gg"_s, u"/api/v1/pastes"_s},
     {u"mclo.gs"_s, u"https://api.mclo.gs"_s, u"/1/log"_s}}};

PasteUpload::PasteUpload(QString text, QString baseurl, PasteType type)
    : NetAction(),
      m_base_url(std::move(baseurl)),
      m_paste_type(type),
      m_text(text.toUtf8())
{
    if (m_base_url.isEmpty())
    {
        m_base_url = PasteTypes.at(type).defaultBase;
    }

    // HACK: Paste's docs say the standard API path is at /api/<version> but the
    // official instance paste.gg doesn't follow that.
    if (type == PasteGG && m_base_url == PasteTypes.at(type).defaultBase)
    {
        m_upload_url = u"https://api.paste.gg/v1/pastes"_s;
    }
    else
    {
        m_upload_url = m_base_url + PasteTypes.at(type).endpointPath;
    }
    setUrl(QUrl(m_upload_url));
}

QString PasteUpload::initialStatus() const
{
    return tr("Uploading");
}

void PasteUpload::prepareRequest(QNetworkRequest& request)
{
    request.setHeader(QNetworkRequest::UserAgentHeader,
                      LAUNCHER_SERVICES->getUserAgentUncached().toUtf8());
}

QNetworkReply* PasteUpload::sendRequest(QNetworkAccessManager& network,
                                        QNetworkRequest& request)
{
    switch (m_paste_type)
    {
        case NullPointer:
        {
            auto* multipart = new QHttpMultiPart(QHttpMultiPart::FormDataType);
            QHttpPart file_part;
            file_part.setBody(m_text);
            file_part.setHeader(QNetworkRequest::ContentTypeHeader,
                                "text/plain"_ba);
            file_part.setHeader(
                QNetworkRequest::ContentDispositionHeader,
                "form-data; name=\"file\"; filename=\"log.txt\""_ba);
            multipart->append(file_part);

            QNetworkReply* reply = network.post(request, multipart);
            multipart->setParent(reply);
            return reply;
        }
        case Hastebin:
            return network.post(request, m_text);
        case Mclogs:
            request.setHeader(QNetworkRequest::ContentTypeHeader,
                              "application/x-www-form-urlencoded"_ba);
            return network.post(request,
                                "content="_ba + m_text.toPercentEncoding());
        case PasteGG:
        {
            request.setHeader(QNetworkRequest::ContentTypeHeader,
                              "application/json"_ba);

            QJsonObject obj;
            obj.insert("expires"_L1,
                       QDateTime::currentDateTimeUtc().addDays(100).toString(
                           Qt::DateFormat::ISODate));

            QJsonObject log_file_content;
            log_file_content.insert("format"_L1, u"text"_s);
            log_file_content.insert("value"_L1, QString::fromUtf8(m_text));

            QJsonObject log_file;
            log_file.insert("name"_L1, u"log.txt"_s);
            log_file.insert("content"_L1, log_file_content);

            QJsonArray files;
            files.append(log_file);
            obj.insert("files"_L1, files);

            return network.post(request, QJsonDocument(obj).toJson());
        }
        default:
            emitFailed(u"Unknown paste type."_s);
            return nullptr;
    }
}

Result<> PasteUpload::handleResponse(QNetworkReply& reply,
                                     const QByteArray& body)
{
    const int status_code = httpStatusCode();
    if (status_code != 200 && status_code != 201)
    {
        const QString reason_phrase =
            reply.attribute(QNetworkRequest::HttpReasonPhraseAttribute)
                .toString();
        qCCritical(lcNet) << m_upload_url << "returned unexpected status code"
                          << status_code << "with body:" << body;
        return Unexpected(tr("Error: %1 returned unexpected status code %2 %3")
                              .arg(m_upload_url)
                              .arg(status_code)
                              .arg(reason_phrase));
    }

    bool malformed = false;
    switch (m_paste_type)
    {
        case NullPointer:
            m_paste_link = QString::fromUtf8(body).trimmed();
            break;
        case Hastebin:
        {
            const QJsonObject json_obj = QJsonDocument::fromJson(body).object();
            if (!json_obj.contains("key"_L1) ||
                !json_obj.value("key"_L1).isString())
            {
                malformed = true;
                break;
            }
            m_paste_link =
                m_base_url + u"/"_s + json_obj.value("key"_L1).toString();
            break;
        }
        case Mclogs:
        {
            const QJsonObject json_obj = QJsonDocument::fromJson(body).object();
            if (!json_obj.contains("success"_L1) ||
                !json_obj.value("success"_L1).isBool())
            {
                malformed = true;
                break;
            }
            if (!json_obj.value("success"_L1).toBool())
            {
                const QString err_msg = json_obj.value("error"_L1).toString();
                qCCritical(lcNet)
                    << m_upload_url << "returned error:" << err_msg;
                qCCritical(lcNet) << "Response body:" << body;
                return Unexpected(tr("Error: %1 returned an error: %2")
                                      .arg(m_upload_url, err_msg));
            }
            m_paste_link = json_obj.value("url"_L1).toString();
            break;
        }
        case PasteGG:
        {
            const QJsonObject json_obj = QJsonDocument::fromJson(body).object();
            if (!json_obj.contains("status"_L1) ||
                !json_obj.value("status"_L1).isString())
            {
                malformed = true;
                break;
            }
            if (json_obj.value("status"_L1).toString() != "success"_L1)
            {
                const QString err_code = json_obj.value("error"_L1).toString();
                const QString raw_message =
                    json_obj.value("message"_L1).isString()
                        ? json_obj.value("message"_L1).toString()
                        : QString();
                qCCritical(lcNet)
                    << m_upload_url << "returned error:" << err_code;
                qCCritical(lcNet)
                    << "Error message:"
                    << (raw_message.isEmpty() ? u"none"_s : raw_message);
                qCCritical(lcNet) << "Response body:" << body;
                const QString display_message =
                    raw_message.isEmpty() ? tr("none") : raw_message;
                return Unexpected(
                    tr("Error: %1 returned an error code: %2\nError "
                       "message: %3")
                        .arg(m_upload_url, err_code, display_message));
            }
            m_paste_link = m_base_url + u"/p/anonymous/"_s +
                           json_obj.value("result"_L1)
                               .toObject()
                               .value("id"_L1)
                               .toString();
            break;
        }
    }

    if (malformed)
    {
        qCCritical(lcNet) << m_upload_url
                          << "returned malformed response body:" << body;
        return Unexpected(tr("Error: %1 returned a malformed response body")
                              .arg(m_upload_url));
    }
    return {};
}

#include "moc_PasteUpload.cpp"
