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

#include "Download.h"

#include <QNetworkRequest>

#include <utility>

#include "ByteArraySink.h"
#include "FileSink.h"
#include "MetaCacheSink.h"

namespace Net
{

Download::Download(QUrl url, Options options) : NetAction(), m_options(options)
{
    setUrl(std::move(url));
}

Download::Ptr Download::makeCached(QUrl url, MetaEntryPtr entry,
                                   Options options)
{
    Download::Ptr dl(new Download(std::move(url), options));
    dl->setSink(std::make_unique<MetaCacheSink>(
        std::move(entry), options.testFlag(Option::MakeEternal)));
    return dl;
}

Download::Ptr Download::makeByteArray(QUrl url, QByteArray* output,
                                      Options options)
{
    Download::Ptr dl(new Download(std::move(url), options));
    dl->setSink(std::make_unique<ByteArraySink>(output));
    return dl;
}

Download::Ptr Download::makeByteArray(QUrl url,
                                      std::shared_ptr<QByteArray> output,
                                      Options options)
{
    Download::Ptr dl(new Download(std::move(url), options));
    dl->setSink(std::make_unique<ByteArraySink>(std::move(output)));
    return dl;
}

Download::Ptr Download::makeFile(QUrl url, QString path, Options options)
{
    Download::Ptr dl(new Download(std::move(url), options));
    dl->setSink(std::make_unique<FileSink>(std::move(path)));
    return dl;
}

void Download::addValidator(std::unique_ptr<Validator> validator)
{
    sink()->addValidator(std::move(validator));
}

void Download::addValidator(Validator* validator)
{
    sink()->addValidator(validator);
}

void Download::executeTask()
{
    m_cache_hit = false;
    NetAction::executeTask();
}

void Download::prepareRequest(QNetworkRequest& request)
{
    applyApiHeaders(request, true);
}

QNetworkReply* Download::sendRequest(QNetworkAccessManager& network,
                                     QNetworkRequest& request)
{
    return network.get(request);
}

bool Download::allowLocalFallback() const
{
    return m_options.testFlag(Option::AcceptLocalFiles) && sink() != nullptr &&
           sink()->hasLocalData();
}

void Download::onCacheHit()
{
    m_cache_hit = true;
}

}  // namespace Net

#include "moc_Download.cpp"
