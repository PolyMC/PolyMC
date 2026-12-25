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

#include <QDebug>
#include <QNetworkRequest>
#include <QString>

#include <algorithm>
#include <utility>
#include "ByteArraySink.h"
#include "Application.h"
#include "modplatform/modrinth/ModrinthSource.h"

namespace Net
{

namespace
{
bool isRedirectStatusCode(int code)
{
    return code == 301 || code == 302 || code == 303 || code == 307 ||
           code == 308;
}
}  // namespace

bool Upload::abort()
{
    m_uploadState = State::AbortedByUser;
    if (m_reply)
    {
        m_reply->abort();
    }
    else if (isRunning())
    {
        emitAborted();
    }
    return true;
}

void Upload::downloadProgress(qint64 received, qint64 total)
{
    if (m_reply)
    {
        const int code =
            m_reply->attribute(QNetworkRequest::HttpStatusCodeAttribute)
                .toInt();
        if (isRedirectStatusCode(code))
        {
            return;
        }
    }

    const qint64 clamped = std::max<qint64>(0, received);
    qint64 effective = total;
    if (effective <= 0)
    {
        effective =
            m_expected_size > 0 ? std::max(m_expected_size, clamped) : 0;
    }
    else if (clamped > effective)
    {
        effective = clamped;
    }

    if (clamped == m_progress && effective == m_progressTotal)
    {
        return;
    }
    setProgress(clamped, effective);
}

void Upload::downloadError(QNetworkReply::NetworkError error)
{
    if (error == QNetworkReply::OperationCanceledError &&
        m_uploadState == State::AbortedByUser)
    {
        qCritical() << "Aborted " << m_url.toString();
    }
    else
    {
        // error happened during download.
        qCritical() << "Failed " << m_url.toString() << " with reason "
                    << error;
        m_uploadState = State::Failed;
    }
}

void Upload::sslErrors(const QList<QSslError>& errors)
{
    int i = 1;
    for (const auto& error : errors)
    {
        qCritical() << "Upload" << m_url.toString() << "SSL Error #" << i
                    << " : " << error.errorString();
        auto cert = error.certificate();
        qCritical() << "Certificate in question:\n" << cert.toText();
        i++;
    }
}

bool Upload::handleRedirect()
{
    constexpr int MaxRedirects = 20;
    const QVariant statusCodeV =
        m_reply->attribute(QNetworkRequest::HttpStatusCodeAttribute);
    const int statusCode = statusCodeV.toInt();
    if (!isRedirectStatusCode(statusCode))
    {
        return false;
    }

    QUrl redirect =
        m_reply->attribute(QNetworkRequest::RedirectionTargetAttribute).toUrl();
    if (!redirect.isValid())
    {
        const QByteArray redirect_ba = m_reply->rawHeader("Location");
        if (redirect_ba.isEmpty())
        {
            // no redirect -> it's fine to continue
            return false;
        }
        qWarning() << "Failed to parse redirect URL:"
                   << QString::fromUtf8(redirect_ba);
        downloadError(QNetworkReply::ProtocolFailure);
        return false;
    }
    qDebug() << "Location header:" << redirect;

    if (redirect.isRelative())
    {
        redirect = m_reply->url().resolved(redirect);
    }
    if (!redirect.isValid())
    {
        qWarning() << "Failed to resolve redirect URL:" << redirect;
        downloadError(QNetworkReply::ProtocolFailure);
        return false;
    }

    if (m_redirectCount >= MaxRedirects)
    {
        qWarning() << "Too many redirects for" << m_url.toString();
        downloadError(QNetworkReply::TooManyRedirectsError);
        return false;
    }

    ++m_redirectCount;
    m_redirecting = true;
    m_url = redirect;
    qDebug() << "Following redirect to " << m_url.toString();
    startAction(m_network);
    return true;
}

void Upload::downloadFinished()
{
    // handle HTTP redirection first
    // very unlikely for post requests, still can happen
    if (m_uploadState == State::Running && handleRedirect())
    {
        qDebug() << "Upload redirected:" << m_url.toString();
        return;
    }

    // if the upload failed before this point ...
    if (m_uploadState == State::Failed)
    {
        qDebug() << "Upload failed in previous step:" << m_url.toString();
        m_sink->abort();
        const QString errorString = m_reply->errorString();
        m_reply.reset();
        emitFailed(errorString);
        return;
    }
    else if (m_uploadState == State::AbortedByUser)
    {
        qDebug() << "Upload aborted in previous step:" << m_url.toString();
        m_sink->abort();
        m_reply.reset();
        emitAborted();
        return;
    }

    // make sure we got all the remaining data, if any
    auto data = m_reply->readAll();
    if (data.size())
    {
        qDebug() << "Writing extra" << data.size() << "bytes";
        m_uploadState = m_sink->write(data);
    }

    // otherwise, finalize the whole graph
    if (m_uploadState != State::Failed)
    {
        m_uploadState = m_sink->finalize(*m_reply.get());
    }
    if (m_uploadState != State::Succeeded)
    {
        qDebug() << "Upload failed to finalize:" << m_url.toString();
        m_sink->abort();
        m_reply.reset();
        emitFailed();
        return;
    }
    m_reply.reset();
    const qint64 done =
        m_progressTotal > 0
            ? std::max(m_progress, m_progressTotal)
            : (m_expected_size > 0 ? std::max(m_progress, m_expected_size)
                                   : std::max<qint64>(m_progress, 1));
    if (m_progress != done || m_progressTotal != done)
    {
        setProgress(done, done);
    }
    qDebug() << "Upload succeeded:" << m_url.toString();
    emitSucceeded();
}

void Upload::downloadReadyRead()
{
    if (m_uploadState == State::Running)
    {
        auto data = m_reply->readAll();
        m_uploadState = m_sink->write(data);
    }
}

void Upload::executeTask()
{
    setStatus(tr("Uploading %1").arg(m_url.toString()));

    if (!m_redirecting)
    {
        m_redirectCount = 0;
    }
    m_redirecting = false;

    if (m_uploadState == State::AbortedByUser)
    {
        qWarning() << "Attempt to start an aborted Upload:" << m_url.toString();
        emitAborted();
        return;
    }
    QNetworkRequest request(m_url);
    m_uploadState = m_sink->init(request);
    switch (m_uploadState)
    {
        case State::Succeeded:
            qDebug() << "Upload cache hit " << m_url.toString();
            emitSucceeded();
            return;
        case State::Running:
            qDebug() << "Uploading " << m_url.toString();
            setProgress(0, m_expected_size);
            break;
        case State::Inactive:
        case State::Failed:
            emitFailed();
            return;
        case State::AbortedByUser:
            emitAborted();
            return;
    }

    const auto url = request.url();
    const bool isHttps =
        url.scheme().compare(QStringLiteral("https"), Qt::CaseInsensitive) == 0;
    if (APPLICATION->capabilities() & Application::SupportsFlame && isHttps &&
        url.host().compare(QStringLiteral("api.curseforge.com"),
                           Qt::CaseInsensitive) == 0)
    {
        request.setRawHeader("x-api-key",
                             APPLICATION->getFlameAPIKey().toUtf8());
        request.setAttribute(QNetworkRequest::RedirectPolicyAttribute,
                             QNetworkRequest::ManualRedirectPolicy);
    }
    else
    {
        request.setHeader(QNetworkRequest::UserAgentHeader,
                          APPLICATION->getUserAgent().toUtf8());
    }

    auto modrinth_token = Modrinth::tokenFor(request.url());
    if (!modrinth_token.isEmpty())
    {
        request.setRawHeader("Authorization", modrinth_token.toUtf8());
        // Qt would follow redirects with the token, even to other hosts.
        // handleRedirect() makes a new request instead, which only gets a
        // token if it goes to that token's API too.
        request.setAttribute(QNetworkRequest::RedirectPolicyAttribute,
                             QNetworkRequest::ManualRedirectPolicy);
    }
    // TODO other types of post requests ?
    request.setHeader(QNetworkRequest::ContentTypeHeader, "application/json");
    emit details(m_url.toString());
    QNetworkReply* rep = m_network->post(request, m_post_data);

    if (m_reply)
    {
        m_reply->disconnect(this);
    }
    m_reply.reset(rep);
    connect(rep, &QNetworkReply::downloadProgress, this,
            &Net::Upload::downloadProgress);
    connect(rep, &QNetworkReply::finished, this,
            &Net::Upload::downloadFinished);
    connect(rep, &QNetworkReply::errorOccurred, this,
            &Net::Upload::downloadError);
    connect(rep, &QNetworkReply::sslErrors, this, &Upload::sslErrors);
    connect(rep, &QNetworkReply::readyRead, this, &Upload::downloadReadyRead);
}

Upload::Ptr Upload::makeByteArray(QUrl url, QByteArray* output,
                                  QByteArray m_post_data)
{
    auto* up = new Upload();
    up->m_url = std::move(url);
    up->m_sink.reset(new ByteArraySink(output));
    up->m_post_data = std::move(m_post_data);
    return up;
}

Upload::Ptr Upload::makeByteArray(QUrl url, std::shared_ptr<QByteArray> output,
                                  QByteArray m_post_data)
{
    auto* up = new Upload();
    up->m_url = std::move(url);
    up->m_sink.reset(new ByteArraySink(std::move(output)));
    up->m_post_data = std::move(m_post_data);
    return up;
}
}  // namespace Net

#include "moc_Upload.cpp"
