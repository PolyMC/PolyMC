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

#pragma once

#include <QByteArray>
#include <QString>
#include <QUrl>

#include <memory>

#include "HttpMetaCache.h"
#include "NetAction.h"
#include "QObjectPtr.h"
#include "Validator.h"

namespace Net
{
class Request : public NetAction
{
    Q_OBJECT
    Q_DISABLE_COPY_MOVE(Request)

public:
    using Ptr = unique_qobject_ptr<Request>;

    enum class Option
    {
        NoOptions = 0,
        AcceptLocalFiles = 1,
        MakeEternal = 2
    };
    Q_DECLARE_FLAGS(Options, Option)
    Q_FLAG(Options)

    ~Request() override = default;

    static Request::Ptr makeCached(QUrl url, MetaEntryPtr entry,
                                   Options options = Option::NoOptions);
    static Request::Ptr makeByteArray(QUrl url,
                                      Options options = Option::NoOptions);
    static Request::Ptr makeFile(QUrl url, QString path,
                                 Options options = Option::NoOptions);
    static Request::Ptr makePost(QUrl url, QByteArray postdata);

    void addValidator(std::unique_ptr<Validator> validator);
    void addValidator(Validator* validator);

    bool reportsByteProgress() const override
    {
        return !m_is_post;
    }
    bool wasCacheHit() const override
    {
        return m_cache_hit;
    }

protected:
    Request(QUrl url, Options options);
    Request(QUrl url, QByteArray postdata);

    QString initialStatus() const override;
    void prepareRequest(QNetworkRequest& request) override;
    QNetworkReply* sendRequest(QNetworkAccessManager& network,
                               QNetworkRequest& request) override;
    bool formatsByteProgress() const override
    {
        return !m_is_post;
    }
    bool followsRedirects() const override
    {
        return true;
    }
    bool allowLocalFallback() const override;
    void onCacheHit() override;
    void executeTask() override;

private:
    Options m_options = Option::NoOptions;
    QByteArray m_post_data;
    bool m_is_post = false;
    bool m_cache_hit = false;
};
}  // namespace Net

Q_DECLARE_OPERATORS_FOR_FLAGS(Net::Request::Options)
