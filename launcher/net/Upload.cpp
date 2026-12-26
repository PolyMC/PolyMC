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

#include "Upload.h"

#include <QNetworkRequest>

#include <utility>

#include "ByteArraySink.h"

namespace Net
{

using namespace Qt::StringLiterals;

Upload::Upload(QUrl url, QByteArray postdata)
    : NetAction(), m_post_data(std::move(postdata))
{
    setUrl(std::move(url));
}

QString Upload::initialStatus() const
{
    return tr("Uploading");
}

void Upload::prepareRequest(QNetworkRequest& request)
{
    applyApiHeaders(request, false);
    request.setHeader(QNetworkRequest::ContentTypeHeader,
                      "application/json"_ba);
}

QNetworkReply* Upload::sendRequest(QNetworkAccessManager& network,
                                   QNetworkRequest& request)
{
    return network.post(request, m_post_data);
}

Upload::Ptr Upload::makeByteArray(QUrl url, QByteArray* output,
                                  QByteArray postdata)
{
    auto* up = new Upload(std::move(url), std::move(postdata));
    up->setSink(std::make_unique<ByteArraySink>(output));
    return Upload::Ptr(up);
}

Upload::Ptr Upload::makeByteArray(QUrl url, std::shared_ptr<QByteArray> output,
                                  QByteArray postdata)
{
    auto* up = new Upload(std::move(url), std::move(postdata));
    up->setSink(std::make_unique<ByteArraySink>(std::move(output)));
    return Upload::Ptr(up);
}

}  // namespace Net

#include "moc_Upload.cpp"
