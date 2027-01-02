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

#include <QDebug>
#include "Logging.h"
#include <QNetworkAccessManager>

#include "LauncherServices.h"
#include "AuthRequest.h"

AuthRequest::AuthRequest(QObject* parent) : QObject(parent)
{
}

AuthRequest::~AuthRequest()
{
    status_ = Idle;
    if (reply_)
    {
        reply_->disconnect(this);
        reply_->abort();
        reply_->deleteLater();
        reply_.clear();
    }
}

void AuthRequest::abort()
{
    status_ = Idle;
    if (reply_)
    {
        reply_->disconnect(this);
        reply_->abort();
        reply_->deleteLater();
        reply_.clear();
    }
}

void AuthRequest::get(const QNetworkRequest& req, int timeout /* = 60*1000*/)
{
    QNetworkRequest request = prepareRequest(req, timeout);
    attachReply(LAUNCHER_SERVICES->network()->get(request));
}

void AuthRequest::post(const QNetworkRequest& req, const QByteArray& data,
                       int timeout /* = 60*1000*/)
{
    QNetworkRequest request = prepareRequest(req, timeout);
    attachReply(LAUNCHER_SERVICES->network()->post(request, data));
}

QNetworkRequest AuthRequest::prepareRequest(const QNetworkRequest& req,
                                            int timeout)
{
    QNetworkRequest request = req;
    request.setTransferTimeout(timeout);

    url_ = req.url();
    status_ = Requesting;
    error_ = QNetworkReply::NoError;
    errorString_.clear();
    httpStatus_ = 0;
    return request;
}

void AuthRequest::attachReply(QNetworkReply* reply)
{
    reply_ = reply;
    connect(reply_, &QNetworkReply::errorOccurred, this,
            &AuthRequest::onRequestError);
    connect(reply_, &QNetworkReply::finished, this,
            &AuthRequest::onRequestFinished, Qt::QueuedConnection);
    connect(reply_, &QNetworkReply::sslErrors, this, &AuthRequest::onSslErrors);
}

void AuthRequest::onRequestFinished()
{
    if (status_ == Idle || !reply_)
    {
        return;
    }
    if (reply_ != qobject_cast<QNetworkReply*>(sender()))
    {
        return;
    }
    httpStatus_ =
        reply_->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
    QByteArray data = reply_->readAll();
    url_ = reply_->url();
    QList<QNetworkReply::RawHeaderPair> headers = reply_->rawHeaderPairs();
    status_ = Idle;
    reply_->disconnect(this);
    reply_->deleteLater();
    reply_ = nullptr;
    Q_EMIT finished(error_, data, headers);
}

void AuthRequest::onRequestError(QNetworkReply::NetworkError error)
{
    qCWarning(lcAuth) << "AuthRequest::onRequestError: Error"
                      << static_cast<int>(error);
    if (status_ == Idle || !reply_)
    {
        return;
    }
    if (reply_ != qobject_cast<QNetworkReply*>(sender()))
    {
        return;
    }
    errorString_ = reply_->errorString();
    httpStatus_ =
        reply_->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
    error_ = error;
    qCWarning(lcAuth) << "AuthRequest::onRequestError: Error string: " << errorString_;
    qCWarning(lcAuth) << "AuthRequest::onRequestError: HTTP status" << httpStatus_
               << reply_->attribute(QNetworkRequest::HttpReasonPhraseAttribute)
                      .toString();
}

void AuthRequest::onSslErrors(QList<QSslError> errors)
{
    int i = 1;
    for (const auto& error : errors)
    {
        qCCritical(lcAuth) << "LOGIN SSL Error #" << i << " : " << error.errorString();
        auto cert = error.certificate();
        qCCritical(lcAuth) << "Certificate in question:\n" << cert.toText();
        i++;
    }
}

#include "moc_AuthRequest.cpp"
