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

#include "ProfileServices.h"

#include <QBuffer>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QHttpMultiPart>
#include <QHttpPart>
#include <QImage>
#include <QImageReader>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkRequest>
#include <QRegularExpression>
#include <QUrl>

#include <utility>

using namespace Qt::StringLiterals;

ProfileServiceAction::ProfileServiceAction(Operation operation, QString token,
                                           QObject* parent)
    : NetAction(parent), m_operation(operation), m_token(std::move(token))
{
}

Result<ProfileServiceAction::SkinModel> ProfileServiceAction::parseSkinModel(
    QStringView value)
{
    const QStringView trimmed = value.trimmed();
    if (trimmed.compare("classic"_L1, Qt::CaseInsensitive) == 0 ||
        trimmed.compare("steve"_L1, Qt::CaseInsensitive) == 0)
    {
        return SkinModel::Steve;
    }
    if (trimmed.compare("slim"_L1, Qt::CaseInsensitive) == 0 ||
        trimmed.compare("alex"_L1, Qt::CaseInsensitive) == 0)
    {
        return SkinModel::Alex;
    }
    return Unexpected(
        tr("Invalid skin model '%1'. Expected 'classic' (or 'steve') or "
           "'slim' (or 'alex').")
            .arg(trimmed.toString()));
}

QString ProfileServiceAction::skinModelName(SkinModel model)
{
    return model == SkinModel::Alex ? u"slim"_s : u"classic"_s;
}

Result<QByteArray, ProfileServiceAction::SkinLoadFailure>
ProfileServiceAction::loadSkinFile(const QString& path_or_url,
                                   const QString& base_dir)
{
    if (path_or_url.trimmed().isEmpty())
    {
        return Unexpected(SkinLoadFailure{
            SkinLoadError::InvalidInput,
            tr("Skin file path cannot be empty."),
        });
    }

    static const QRegularExpression url_prefix_matcher(
        QRegularExpression::anchoredPattern(
            u"([a-zA-Z][a-zA-Z0-9+.-]+)://.*"_s));
    QString file_name;
    if (url_prefix_matcher.matchView(path_or_url).hasMatch())
    {
        const QUrl file_url(path_or_url);
        if (!file_url.isValid())
        {
            return Unexpected(SkinLoadFailure{
                SkinLoadError::InvalidInput,
                tr("You cannot use an invalid URL for uploading skins."),
            });
        }
        if (!file_url.isLocalFile())
        {
            return Unexpected(SkinLoadFailure{
                SkinLoadError::InvalidInput,
                tr("Using remote URLs for setting skins is not implemented "
                   "yet."),
            });
        }
        file_name = file_url.toLocalFile();
        if (file_name.isEmpty())
        {
            return Unexpected(SkinLoadFailure{
                SkinLoadError::InvalidInput,
                tr("You cannot use an invalid URL for uploading skins."),
            });
        }
    }
    else if (!base_dir.isEmpty() && QFileInfo(path_or_url).isRelative())
    {
        file_name = QDir(base_dir).filePath(path_or_url);
    }
    else
    {
        file_name = path_or_url;
    }

    const QFileInfo file_info(file_name);
    if (!file_info.exists())
    {
        return Unexpected(SkinLoadFailure{
            SkinLoadError::NotFound,
            tr("Skin file does not exist!"),
        });
    }
    if (!file_info.isFile())
    {
        return Unexpected(SkinLoadFailure{
            SkinLoadError::InvalidInput,
            tr("Skin path is not a regular file!"),
        });
    }
    constexpr qint64 k_max_skin_file_bytes = 256 * 1024;
    if (file_info.size() > k_max_skin_file_bytes)
    {
        return Unexpected(SkinLoadFailure{
            SkinLoadError::InvalidInput,
            tr("Skin file is too large (maximum 256 KiB)."),
        });
    }

    QFile file(file_name);
    if (!file.open(QIODevice::ReadOnly))
    {
        return Unexpected(SkinLoadFailure{
            SkinLoadError::ReadError,
            tr("Skin file could not be read!"),
        });
    }

    const QByteArray bytes = file.read(k_max_skin_file_bytes + 1);
    if (file.error() != QFileDevice::NoError)
    {
        return Unexpected(SkinLoadFailure{
            SkinLoadError::ReadError,
            tr("Skin file could not be read!"),
        });
    }
    if (bytes.size() > k_max_skin_file_bytes)
    {
        return Unexpected(SkinLoadFailure{
            SkinLoadError::InvalidInput,
            tr("Skin file is too large (maximum 256 KiB)."),
        });
    }

    QBuffer buffer;
    buffer.setData(bytes);
    if (!buffer.open(QIODevice::ReadOnly))
    {
        return Unexpected(SkinLoadFailure{
            SkinLoadError::ReadError,
            tr("Skin file could not be read!"),
        });
    }

    QImageReader reader(&buffer, "PNG");
    constexpr int k_max_skin_dimension = 1024;
    const QSize dims = reader.size();
    if (dims.isValid() && (dims.width() > k_max_skin_dimension ||
                           dims.height() > k_max_skin_dimension))
    {
        return Unexpected(SkinLoadFailure{
            SkinLoadError::InvalidInput,
            tr("Skin image dimensions are too large (maximum 1024x1024)."),
        });
    }
    if (!reader.canRead() || reader.read().isNull())
    {
        return Unexpected(SkinLoadFailure{
            SkinLoadError::InvalidInput,
            tr("Skin file is not a valid PNG image!"),
        });
    }

    return bytes;
}

unique_qobject_ptr<ProfileServiceAction> ProfileServiceAction::uploadSkin(
    QString token, QByteArray skin, SkinModel model, QObject* parent)
{
    unique_qobject_ptr<ProfileServiceAction> action(new ProfileServiceAction(
        Operation::UploadSkin, std::move(token), parent));
    action->m_skin = std::move(skin);
    action->m_model = model;
    action->setUrl(
        QUrl(u"https://api.minecraftservices.com/minecraft/profile/skins"_s));
    return action;
}

unique_qobject_ptr<ProfileServiceAction> ProfileServiceAction::deleteSkin(
    QString token, QObject* parent)
{
    unique_qobject_ptr<ProfileServiceAction> action(new ProfileServiceAction(
        Operation::DeleteSkin, std::move(token), parent));
    action->setUrl(QUrl(
        u"https://api.minecraftservices.com/minecraft/profile/skins/active"_s));
    return action;
}

unique_qobject_ptr<ProfileServiceAction> ProfileServiceAction::changeCape(
    QString token, QString cape, QObject* parent)
{
    unique_qobject_ptr<ProfileServiceAction> action(new ProfileServiceAction(
        Operation::ChangeCape, std::move(token), parent));
    action->m_cape_id = std::move(cape);
    action->setUrl(QUrl(
        u"https://api.minecraftservices.com/minecraft/profile/capes/active"_s));
    return action;
}

QString ProfileServiceAction::initialStatus() const
{
    switch (m_operation)
    {
        case Operation::UploadSkin:
            return tr("Uploading skin");
        case Operation::DeleteSkin:
            return tr("Deleting skin");
        case Operation::ChangeCape:
            return m_cape_id.isEmpty() ? tr("Removing cape")
                                       : tr("Equipping cape");
    }
    return {};
}

void ProfileServiceAction::prepareRequest(QNetworkRequest& request)
{
    NetAction::prepareRequest(request);
    request.setRawHeader("Authorization"_ba,
                         u"Bearer %1"_s.arg(m_token).toUtf8());
    if (m_operation == Operation::ChangeCape && !m_cape_id.isEmpty())
    {
        request.setHeader(QNetworkRequest::ContentTypeHeader,
                          "application/json"_ba);
    }
}

QNetworkReply* ProfileServiceAction::sendRequest(
    QNetworkAccessManager& network, QNetworkRequest& request)
{
    switch (m_operation)
    {
        case Operation::UploadSkin:
        {
            auto* multipart = new QHttpMultiPart(QHttpMultiPart::FormDataType);

            QHttpPart skin_part;
            skin_part.setHeader(QNetworkRequest::ContentTypeHeader,
                                "image/png"_ba);
            skin_part.setHeader(
                QNetworkRequest::ContentDispositionHeader,
                "form-data; name=\"file\"; filename=\"skin.png\""_ba);
            skin_part.setBody(m_skin);

            QHttpPart model_part;
            model_part.setHeader(QNetworkRequest::ContentDispositionHeader,
                                 "form-data; name=\"variant\""_ba);
            model_part.setBody(m_model == SkinModel::Alex ? "SLIM"_ba
                                                          : "CLASSIC"_ba);

            multipart->append(skin_part);
            multipart->append(model_part);

            QNetworkReply* reply = network.post(request, multipart);
            multipart->setParent(reply);
            return reply;
        }
        case Operation::DeleteSkin:
            return network.deleteResource(request);
        case Operation::ChangeCape:
        {
            if (m_cape_id.isEmpty())
            {
                return network.deleteResource(request);
            }
            const QJsonObject payload{{u"capeId"_s, m_cape_id}};
            return network.put(
                request, QJsonDocument(payload).toJson(QJsonDocument::Compact));
        }
    }
    return nullptr;
}

#include "moc_ProfileServices.cpp"
