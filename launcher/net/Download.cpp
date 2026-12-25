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

#include <QCryptographicHash>
#include <QDebug>
#include <QNetworkRequest>

#include "ByteArraySink.h"
#include "ChecksumValidator.h"
#include "FileSink.h"
#include "MetaCacheSink.h"

#include <algorithm>

#include "Application.h"
#include "MMCStrings.h"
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

Download::Download() : NetAction()
{
    m_state = State::Inactive;
}

Download::Ptr Download::makeCached(QUrl url, MetaEntryPtr entry,
                                   Options options)
{
    auto* dl = new Download();
    dl->m_url = url;
    dl->m_options = options;
    auto md5Node = new ChecksumValidator(QCryptographicHash::Md5);
    auto cachedNode = new MetaCacheSink(entry, md5Node,
                                        options.testFlag(Option::MakeEternal));
    dl->m_sink.reset(cachedNode);
    return dl;
}

Download::Ptr Download::makeByteArray(QUrl url, QByteArray* output,
                                      Options options)
{
    auto* dl = new Download();
    dl->m_url = url;
    dl->m_options = options;
    dl->m_sink.reset(new ByteArraySink(output));
    return dl;
}

Download::Ptr Download::makeByteArray(QUrl url,
                                      std::shared_ptr<QByteArray> output,
                                      Options options)
{
    auto* dl = new Download();
    dl->m_url = url;
    dl->m_options = options;
    dl->m_sink.reset(new ByteArraySink(std::move(output)));
    return dl;
}

Download::Ptr Download::makeFile(QUrl url, QString path, Options options)
{
    auto* dl = new Download();
    dl->m_url = url;
    dl->m_options = options;
    dl->m_sink.reset(new FileSink(path));
    return dl;
}

void Download::addValidator(Validator* v)
{
    m_sink->addValidator(v);
}

void Download::executeTask()
{
    setStatus(tr("Downloading"));

    if (!m_redirecting)
    {
        m_redirectCount = 0;
        m_cache_hit = false;
    }
    m_redirecting = false;

    if (m_downloadState == Task::State::AbortedByUser)
    {
        qWarning() << "Attempt to start an aborted Download:"
                   << m_url.toString();
        emitAborted();
        return;
    }

    QNetworkRequest request(m_url);
    // Keep m_state == State::Running until we terminate via Task::emit*().
    m_downloadState = m_sink->init(request);
    switch (m_downloadState)
    {
        case State::Succeeded:
            qDebug() << "Download cache hit " << m_url.toString();
            m_cache_hit = true;
            if (m_expected_size > 0)
            {
                setProgress(m_expected_size, m_expected_size);
            }
            else
            {
                setProgress(1, 1);
            }
            emitSucceeded();
            return;
        case State::Running:
            qDebug() << "Downloading " << m_url.toString();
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
    const auto host = url.host();
    const bool isHttps =
        url.scheme().compare(QStringLiteral("https"), Qt::CaseInsensitive) == 0;
    if (APPLICATION->capabilities() & Application::SupportsFlame && isHttps &&
        (host.compare(QStringLiteral("api.curseforge.com"),
                      Qt::CaseInsensitive) == 0 ||
         host.compare(QStringLiteral("edge.forgecdn.net"),
                      Qt::CaseInsensitive) == 0))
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

    request.setTransferTimeout(60000);

    QNetworkReply* rep = m_network->get(request);

    if (m_reply)
    {
        m_reply->disconnect(this);
    }
    m_reply.reset(rep);
    connect(rep, &QNetworkReply::downloadProgress, this,
            &Download::downloadProgress);
    connect(rep, &QNetworkReply::finished, this, &Download::downloadFinished);
    connect(rep, &QNetworkReply::errorOccurred, this, &Download::downloadError);
    connect(rep, &QNetworkReply::sslErrors, this, &Download::sslErrors);
    connect(rep, &QNetworkReply::readyRead, this, &Download::downloadReadyRead);
}

void Download::downloadProgress(qint64 received, qint64 total)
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
    setProgressFormat(effective > 0
                          ? Strings::formatByteProgress(clamped, effective)
                          : QString());
    setProgress(clamped, effective);
}

void Download::downloadError(QNetworkReply::NetworkError error)
{
    if (error == QNetworkReply::OperationCanceledError &&
        m_downloadState == State::AbortedByUser)
    {
        qCritical() << "Aborted " << m_url.toString();
    }
    else
    {
        if (m_options & Option::AcceptLocalFiles)
        {
            if (m_sink->hasLocalData())
            {
                m_downloadState = State::Succeeded;
                return;
            }
        }
        // error happened during download.
        qCritical() << "Failed " << m_url.toString() << " with reason "
                    << error;
        m_downloadState = State::Failed;
    }
}

void Download::sslErrors(const QList<QSslError>& errors)
{
    int i = 1;
    for (const auto& error : errors)
    {
        qCritical() << "Download" << m_url.toString() << "SSL Error #" << i
                    << " : " << error.errorString();
        auto cert = error.certificate();
        qCritical() << "Certificate in question:\n" << cert.toText();
        i++;
    }
}

bool Download::handleRedirect()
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

void Download::downloadFinished()
{
    // handle HTTP redirection first
    if (m_downloadState == State::Running && handleRedirect())
    {
        qDebug() << "Download redirected:" << m_url.toString();
        return;
    }

    // if the download failed before this point ...
    if (m_downloadState ==
        State::Succeeded)  // pretend to succeed so we continue processing :)
    {
        qDebug() << "Download failed but we are allowed to proceed:"
                 << m_url.toString();
        m_sink->abort();
        m_reply.reset();
        emitSucceeded();
        return;
    }
    else if (m_downloadState == State::Failed)
    {
        qDebug() << "Download failed in previous step:" << m_url.toString();
        m_sink->abort();
        const QString errorString = m_reply->errorString();
        m_reply.reset();
        emitFailed(errorString);
        return;
    }
    else if (m_downloadState == State::AbortedByUser)
    {
        qDebug() << "Download aborted in previous step:" << m_url.toString();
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
        m_downloadState = m_sink->write(data);
    }

    // otherwise, finalize the whole graph
    if (m_downloadState != State::Failed)
    {
        m_downloadState = m_sink->finalize(*m_reply.get());
    }
    if (m_downloadState != State::Succeeded)
    {
        qDebug() << "Download failed to finalize:" << m_url.toString();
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
        setProgressFormat(done > 0 ? Strings::formatByteProgress(done, done)
                                   : QString());
        setProgress(done, done);
    }
    qDebug() << "Download succeeded:" << m_url.toString();
    emitSucceeded();
}

void Download::downloadReadyRead()
{
    if (m_downloadState == State::Running)
    {
        auto data = m_reply->readAll();
        m_downloadState = m_sink->write(data);
        if (m_downloadState == State::Failed)
        {
            qCritical() << "Failed to process response chunk";
        }
        // qDebug() << "Download" << m_url.toString() << "gained" << data.size()
        // << "bytes";
    }
    else
    {
        qCritical() << "Cannot write download data! illegal status "
                    << m_status;
    }
}

}  // namespace Net

bool Net::Download::abort()
{
    m_downloadState = State::AbortedByUser;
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

#include "moc_Download.cpp"
