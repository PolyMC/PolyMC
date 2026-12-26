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

#include "SkinUpload.h"
#include "Logging.h"

#include <QDebug>
#include <QHttpMultiPart>
#include <QHttpPart>
#include <QNetworkRequest>
#include <QUrl>

#include <utility>

using namespace Qt::StringLiterals;

namespace
{

QByteArray skinVariant(SkinUpload::Model model)
{
    switch (model)
    {
        case SkinUpload::STEVE:
            return "CLASSIC"_ba;
        case SkinUpload::ALEX:
            return "SLIM"_ba;
        default:
            qCDebug(lcAuth) << "Unknown skin type!";
            return "CLASSIC"_ba;
    }
}

}  // namespace

SkinUpload::SkinUpload(QObject* parent, QString token, QByteArray skin,
                       Model model)
    : NetAction(parent),
      m_model(model),
      m_skin(std::move(skin)),
      m_token(std::move(token))
{
    setUrl(QUrl(u"https://api.minecraftservices.com/minecraft/profile/skins"_s));
}

QString SkinUpload::initialStatus() const
{
    return tr("Uploading skin");
}

void SkinUpload::prepareRequest(QNetworkRequest& request)
{
    NetAction::prepareRequest(request);
    request.setRawHeader("Authorization"_ba,
                         QString(u"Bearer %1"_s).arg(m_token).toUtf8());
}

QNetworkReply* SkinUpload::sendRequest(QNetworkAccessManager& network,
                                       QNetworkRequest& request)
{
    auto* multipart = new QHttpMultiPart(QHttpMultiPart::FormDataType);

    QHttpPart skin_part;
    skin_part.setHeader(QNetworkRequest::ContentTypeHeader, "image/png"_ba);
    skin_part.setHeader(QNetworkRequest::ContentDispositionHeader,
                        "form-data; name=\"file\"; filename=\"skin.png\""_ba);
    skin_part.setBody(m_skin);

    QHttpPart model_part;
    model_part.setHeader(QNetworkRequest::ContentDispositionHeader,
                         "form-data; name=\"variant\""_ba);
    model_part.setBody(skinVariant(m_model));

    multipart->append(skin_part);
    multipart->append(model_part);

    QNetworkReply* reply = network.post(request, multipart);
    multipart->setParent(reply);
    return reply;
}

#include "moc_SkinUpload.cpp"
