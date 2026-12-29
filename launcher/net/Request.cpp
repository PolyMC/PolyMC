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

#include "Request.h"

#include <QNetworkRequest>

#include <utility>

#include "ByteArraySink.h"
#include "FileSink.h"

using namespace Qt::StringLiterals;

namespace Net
{

Request::Request(QUrl url, Options options) : NetAction(), m_options(options)
{
    setUrl(std::move(url));
}

Request::Request(QUrl url, QByteArray postdata)
    : NetAction(), m_post_data(std::move(postdata)), m_is_post(true)
{
    setUrl(std::move(url));
}

Request::Ptr Request::makeCached(QUrl url, MetaEntryPtr entry, Options options)
{
    Request::Ptr req(new Request(std::move(url), options));
    req->setSink(std::make_unique<FileSink>(
        std::move(entry), options.testFlag(Option::MakeEternal)));
    return req;
}

Request::Ptr Request::makeByteArray(QUrl url, Options options)
{
    Request::Ptr req(new Request(std::move(url), options));
    req->setSink(std::make_unique<ByteArraySink>());
    return req;
}

Request::Ptr Request::makeFile(QUrl url, QString path, Options options)
{
    Request::Ptr req(new Request(std::move(url), options));
    req->setSink(std::make_unique<FileSink>(std::move(path)));
    return req;
}

Request::Ptr Request::makePost(QUrl url, QByteArray postdata)
{
    Request::Ptr req(new Request(std::move(url), std::move(postdata)));
    req->setSink(std::make_unique<ByteArraySink>());
    return req;
}

void Request::addValidator(std::unique_ptr<Validator> validator)
{
    sink()->addValidator(std::move(validator));
}

void Request::addValidator(Validator* validator)
{
    sink()->addValidator(validator);
}

QString Request::initialStatus() const
{
    return m_is_post ? tr("Uploading") : NetAction::initialStatus();
}

void Request::executeTask()
{
    m_cache_hit = false;
    NetAction::executeTask();
}

void Request::prepareRequest(QNetworkRequest& request)
{
    applyApiHeaders(request, !m_is_post);
    if (m_is_post)
    {
        request.setHeader(QNetworkRequest::ContentTypeHeader,
                          "application/json"_ba);
    }
}

QNetworkReply* Request::sendRequest(QNetworkAccessManager& network,
                                    QNetworkRequest& request)
{
    return m_is_post ? network.post(request, m_post_data)
                     : network.get(request);
}

bool Request::allowLocalFallback() const
{
    return m_options.testFlag(Option::AcceptLocalFiles) && sink() != nullptr &&
           sink()->hasLocalData();
}

void Request::onCacheHit()
{
    m_cache_hit = true;
}

}  // namespace Net

#include "moc_Request.cpp"
