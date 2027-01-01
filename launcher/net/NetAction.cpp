// SPDX-License-Identifier: GPL-3.0-only
/*
 *  PolyMC - Minecraft Launcher
 *  Copyright (c) 2022 flowln <flowlnlnln@gmail.com>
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

#include "NetAction.h"
#include "Logging.h"

#include <QCoreApplication>
#include <QDateTime>
#include <QDebug>
#include <QLocale>
#include <QNetworkRequest>
#include <QTimeZone>
#include <QVariant>

#include <algorithm>
#include <cstdint>
#include <utility>

#include "Application.h"
#include "BuildConfig.h"
#include "MMCStrings.h"
#include "modplatform/modrinth/ModrinthSource.h"

using namespace Qt::StringLiterals;

namespace
{

constexpr int k_transfer_timeout_ms = 60000;
constexpr int k_max_redirects = 20;
constexpr int k_max_rate_limit_retries = 4;
constexpr int64_t k_max_retry_delay_seconds = 60;
constexpr qsizetype k_max_error_body_bytes = 4096;

bool isRedirectStatusCode(int code)
{
    return code == 301 || code == 302 || code == 303 || code == 307 ||
           code == 308;
}

int64_t parseRetryAfterSeconds(const QByteArray& header, int attempt)
{
    const QByteArray trimmed = header.trimmed();
    if (!trimmed.isEmpty())
    {
        bool ok = false;
        const qlonglong delta = trimmed.toLongLong(&ok);
        if (ok && delta > 0)
        {
            return delta;
        }

        if (trimmed.endsWith("GMT"))
        {
            QDateTime parsed = QLocale::c().toDateTime(
                QString::fromLatin1(trimmed),
                u"ddd, dd MMM yyyy HH:mm:ss 'GMT'"_s);
            if (parsed.isValid())
            {
                parsed.setTimeZone(QTimeZone::utc());
                const qint64 seconds =
                    QDateTime::currentDateTimeUtc().secsTo(parsed);
                if (seconds > 0)
                {
                    return seconds;
                }
            }
        }
    }

    const int shift = qBound(0, attempt, 4);
    return int64_t{5} << shift;
}

}  // namespace

NetAction::NetAction(QObject* parent) : Task(parent)
{
    m_retry_timer.setSingleShot(true);
    m_retry_timer.setTimerType(Qt::VeryCoarseTimer);
    connect(&m_retry_timer, &QTimer::timeout, this, &NetAction::onRetryTimeout);
}

NetAction::~NetAction()
{
    m_retry_timer.stop();
    if (m_reply)
    {
        m_reply->disconnect(this);
        m_reply->abort();
        delete m_reply.data();
    }
}

void NetAction::setUrl(QUrl url)
{
    m_url = std::move(url);
}

void NetAction::setSink(std::unique_ptr<Net::Sink> sink)
{
    m_sink = std::move(sink);
}

const QByteArray& NetAction::response() const noexcept
{
    static const QByteArray empty;
    if (m_sink)
    {
        if (const QByteArray* data = m_sink->outputData())
        {
            return *data;
        }
    }
    return empty;
}

QByteArray NetAction::takeResponse() noexcept
{
    return m_sink ? m_sink->takeOutputData() : QByteArray();
}

QNetworkAccessManager* NetAction::network() const
{
    if (m_network != nullptr)
    {
        return m_network;
    }
    if (auto* app = qobject_cast<Application*>(QCoreApplication::instance()))
    {
        return app->network();
    }
    return nullptr;
}

void NetAction::applyApiHeaders(QNetworkRequest& request, bool forgecdn)
{
    auto* app = qobject_cast<Application*>(QCoreApplication::instance());
    if (app == nullptr)
    {
        request.setHeader(QNetworkRequest::UserAgentHeader,
                          BuildConfig.USER_AGENT.toUtf8());
        return;
    }

    const QUrl url = request.url();
    const QString host = url.host();
    const bool is_https =
        url.scheme().compare("https"_L1, Qt::CaseInsensitive) == 0;
    const bool is_flame_host =
        host.compare("api.curseforge.com"_L1, Qt::CaseInsensitive) == 0 ||
        (forgecdn &&
         host.compare("edge.forgecdn.net"_L1, Qt::CaseInsensitive) == 0);

    request.setHeader(QNetworkRequest::UserAgentHeader,
                      app->getUserAgent().toUtf8());

    if ((app->capabilities() & Application::SupportsFlame) && is_https &&
        is_flame_host)
    {
        request.setRawHeader("x-api-key"_ba, app->getFlameAPIKey().toUtf8());
        request.setAttribute(QNetworkRequest::RedirectPolicyAttribute,
                             QNetworkRequest::ManualRedirectPolicy);
    }

    const QString modrinth_token = Modrinth::tokenFor(url);
    if (!modrinth_token.isEmpty())
    {
        request.setRawHeader("Authorization"_ba, modrinth_token.toUtf8());
        // Qt would follow redirects with the token, even to other hosts.
        // handleRedirect() issues a fresh request so the token is only sent to
        // matching API hosts.
        request.setAttribute(QNetworkRequest::RedirectPolicyAttribute,
                             QNetworkRequest::ManualRedirectPolicy);
    }
}

QString NetAction::initialStatus() const
{
    return tr("Downloading");
}

void NetAction::prepareRequest(QNetworkRequest& request)
{
    auto* app = qobject_cast<Application*>(QCoreApplication::instance());
    const QString user_agent =
        app != nullptr ? app->getUserAgent() : BuildConfig.USER_AGENT;
    request.setHeader(QNetworkRequest::UserAgentHeader, user_agent.toUtf8());
    request.setTransferTimeout(k_transfer_timeout_ms);
}

void NetAction::onCacheHit()
{
}

Result<> NetAction::handleResponse(QNetworkReply& /*reply*/,
                                   const QByteArray& /*body*/)
{
    return {};
}

void NetAction::executeTask()
{
    setStatus(initialStatus());

    if (m_transfer_state == State::AbortedByUser)
    {
        qCWarning(lcNet) << "Attempt to start an aborted NetAction:"
                   << m_url.toString();
        emitAborted();
        return;
    }

    m_redirect_count = 0;
    m_retry_count = 0;
    m_retry_timer.stop();
    m_current_url = m_url;
    startRequest();
}

void NetAction::startRequest()
{
    resetReply();
    m_http_status = 0;
    m_network_error = QNetworkReply::NoError;
    m_error_string.clear();
    m_error_body.clear();

    QNetworkRequest request(m_current_url);
    if (m_sink)
    {
        const auto init_res = m_sink->init(request);
        if (!init_res)
        {
            m_transfer_state = State::Failed;
            emitFailed(init_res.error());
            return;
        }
        if (init_res.value() == Net::Sink::InitStatus::CacheHit)
        {
            m_transfer_state = State::Succeeded;
            qCDebug(lcNet) << "Transfer cache hit" << m_current_url.toString();
            onCacheHit();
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
        }
        m_transfer_state = State::Running;
        qCDebug(lcNet) << "Transferring" << m_current_url.toString();
        setProgress(0, m_expected_size);
    }
    else
    {
        m_transfer_state = State::Running;
        qCDebug(lcNet) << "Transferring" << m_current_url.toString();
    }

    request.setTransferTimeout(k_transfer_timeout_ms);
    prepareRequest(request);

    QNetworkAccessManager* net = network();
    if (net == nullptr)
    {
        if (m_sink)
        {
            m_sink->abort();
        }
        m_transfer_state = State::Failed;
        emitFailed(u"No network manager available."_s);
        return;
    }

    QNetworkReply* reply = sendRequest(*net, request);
    if (reply == nullptr)
    {
        if (m_sink)
        {
            m_sink->abort();
        }
        if (isRunning())
        {
            m_transfer_state = State::Failed;
            emitFailed();
        }
        return;
    }

    m_reply = reply;
    if (usesUploadProgress())
    {
        connect(reply, &QNetworkReply::uploadProgress, this,
                &NetAction::onTransferProgress);
    }
    else
    {
        connect(reply, &QNetworkReply::downloadProgress, this,
                &NetAction::onTransferProgress);
    }
    if (m_sink)
    {
        connect(reply, &QNetworkReply::readyRead, this,
                &NetAction::onReadyRead);
    }
    connect(reply, &QNetworkReply::errorOccurred, this,
            &NetAction::onNetworkError);
    connect(reply, &QNetworkReply::sslErrors, this, &NetAction::onSslErrors);
    connect(reply, &QNetworkReply::finished, this, &NetAction::onFinished);
}

void NetAction::resetReply()
{
    if (m_reply)
    {
        QNetworkReply* reply = m_reply;
        m_reply = nullptr;
        reply->disconnect(this);
        reply->deleteLater();
    }
}

void NetAction::snapshotReply(QNetworkReply& reply)
{
    m_http_status =
        reply.attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
    m_network_error = reply.error();
    if (m_error_string.isEmpty() || m_transfer_state == State::Running)
    {
        m_error_string = reply.errorString();
    }
}

void NetAction::appendErrorBody(const QByteArray& chunk)
{
    if (chunk.isEmpty() || m_error_body.size() >= k_max_error_body_bytes)
    {
        return;
    }
    const qsizetype remaining = k_max_error_body_bytes - m_error_body.size();
    const qsizetype take = qMin(remaining, chunk.size());
    m_error_body.append(chunk.constData(), take);
}

bool NetAction::abort()
{
    m_transfer_state = State::AbortedByUser;
    m_retry_timer.stop();
    if (m_reply)
    {
        m_reply->abort();
    }
    else if (isRunning())
    {
        if (m_sink)
        {
            m_sink->abort();
        }
        emitAborted();
    }
    return true;
}

void NetAction::onTransferProgress(qint64 received, qint64 total)
{
    if (!usesUploadProgress() && m_reply)
    {
        const int code =
            m_reply->attribute(QNetworkRequest::HttpStatusCodeAttribute)
                .toInt();
        if (isRedirectStatusCode(code))
        {
            return;
        }
    }

    const qint64 clamped = qMax(qint64{0}, received);
    qint64 effective = total;
    if (effective <= 0)
    {
        effective =
            m_expected_size > 0 ? qMax(m_expected_size, clamped) : 0;
    }
    else if (clamped > effective)
    {
        effective = clamped;
    }

    if (clamped == m_progress && effective == m_progressTotal)
    {
        return;
    }
    if (formatsByteProgress())
    {
        setProgressFormat(effective > 0
                              ? Strings::formatByteProgress(clamped, effective)
                              : QString());
    }
    setProgress(clamped, effective);
}

void NetAction::onNetworkError(QNetworkReply::NetworkError error)
{
    if (m_transfer_state == State::Failed)
    {
        return;
    }
    if (m_reply)
    {
        snapshotReply(*m_reply);
    }
    m_network_error = error;

    if (error == QNetworkReply::OperationCanceledError &&
        m_transfer_state == State::AbortedByUser)
    {
        qCCritical(lcNet) << "Aborted" << m_current_url.toString();
        return;
    }

    if (m_http_status == 429 && m_transfer_state != State::AbortedByUser)
    {
        const QByteArray retry_header =
            m_reply ? m_reply->rawHeader("Retry-After"_ba) : QByteArray();
        const int64_t delay =
            parseRetryAfterSeconds(retry_header, m_retry_count);
        ++m_retry_count;
        if (delay <= k_max_retry_delay_seconds &&
            m_retry_count <= k_max_rate_limit_retries)
        {
            qCDebug(lcNet) << "Rate limited (HTTP 429) on"
                           << m_current_url.toString() << "- retrying in"
                           << delay << "s";
            if (m_sink)
            {
                m_sink->abort();
            }
            m_retry_timer.start(static_cast<int>(delay * 1000));
            return;
        }
        m_error_string =
            tr("Rate limited (HTTP 429); retry after %1s").arg(delay);
    }

    if (allowLocalFallback())
    {
        m_transfer_state = State::Succeeded;
        return;
    }

    qCCritical(lcNet) << "Failed" << m_current_url.toString() << "with reason"
                << error;
    m_transfer_state = State::Failed;
}

void NetAction::onSslErrors(const QList<QSslError>& errors)
{
    int index = 1;
    for (const auto& error : errors)
    {
        qCCritical(lcNet) << "NetAction" << m_current_url.toString() << "SSL Error #"
                    << index << ":" << error.errorString();
        const auto cert = error.certificate();
        qCCritical(lcNet) << "Certificate in question:\n" << cert.toText();
        index++;
    }
}

void NetAction::onReadyRead()
{
    if (!m_reply || m_retry_timer.isActive())
    {
        return;
    }
    const QByteArray data = m_reply->readAll();
    const int status =
        m_reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
    if (status >= 400)
    {
        appendErrorBody(data);
    }
    if (!m_sink)
    {
        return;
    }
    if (m_transfer_state == State::Running)
    {
        if (auto res = m_sink->write(data); !res)
        {
            m_transfer_state = State::Failed;
            m_error_string = std::move(res).error();
            qCCritical(lcNet) << "Failed to process response chunk:"
                              << m_error_string;
            m_reply->abort();
        }
    }
    else if (status < 400 && m_transfer_state != State::Failed &&
             m_transfer_state != State::AbortedByUser)
    {
        qCCritical(lcNet) << "Cannot write transfer data in state"
                          << static_cast<int>(m_transfer_state);
    }
}

bool NetAction::handleRedirect()
{
    if (!followsRedirects() || !m_reply)
    {
        return false;
    }

    const int status_code =
        m_reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
    if (!isRedirectStatusCode(status_code))
    {
        return false;
    }

    QUrl redirect =
        m_reply->attribute(QNetworkRequest::RedirectionTargetAttribute).toUrl();
    if (!redirect.isValid())
    {
        const QByteArray location = m_reply->rawHeader("Location"_ba);
        if (location.isEmpty())
        {
            return false;
        }
        qCWarning(lcNet) << "Failed to parse redirect URL:"
                   << QString::fromUtf8(location);
        onNetworkError(QNetworkReply::ProtocolFailure);
        return false;
    }
    qCDebug(lcNet) << "Location header:" << redirect;

    if (redirect.isRelative())
    {
        redirect = m_reply->url().resolved(redirect);
    }
    if (!redirect.isValid())
    {
        qCWarning(lcNet) << "Failed to resolve redirect URL:" << redirect;
        onNetworkError(QNetworkReply::ProtocolFailure);
        return false;
    }

    if (m_redirect_count >= k_max_redirects)
    {
        qCWarning(lcNet) << "Too many redirects for" << m_current_url.toString();
        onNetworkError(QNetworkReply::TooManyRedirectsError);
        return false;
    }

    ++m_redirect_count;
    m_current_url = redirect;
    qCDebug(lcNet) << "Following redirect to" << m_current_url.toString();
    startRequest();
    return true;
}

void NetAction::onFinished()
{
    if (!m_reply)
    {
        return;
    }

    if (m_retry_timer.isActive())
    {
        resetReply();
        return;
    }

    snapshotReply(*m_reply);

    if (m_transfer_state == State::Running && handleRedirect())
    {
        qCDebug(lcNet) << "Transfer redirected:" << m_current_url.toString();
        return;
    }

    if (m_transfer_state == State::Succeeded)
    {
        qCDebug(lcNet) << "Transfer failed but local fallback allowed:"
                 << m_current_url.toString();
        if (m_sink)
        {
            m_sink->abort();
        }
        resetReply();
        emitSucceeded();
        return;
    }
    if (m_transfer_state == State::Failed)
    {
        if (m_http_status >= 400)
        {
            appendErrorBody(m_reply->readAll());
        }
        qCDebug(lcNet) << "Transfer failed in previous step:"
                 << m_current_url.toString();
        if (m_http_status > 0)
        {
            qCCritical(lcNet) << "HTTP status:" << m_http_status
                              << m_error_string;
        }
        if (!m_error_body.isEmpty())
        {
            qCCritical(lcNet)
                << "Response from server:" << m_error_body.trimmed();
        }
        const QString reason = m_error_string;
        if (m_sink)
        {
            m_sink->abort();
        }
        resetReply();
        emitFailed(reason);
        return;
    }
    if (m_transfer_state == State::AbortedByUser)
    {
        qCDebug(lcNet) << "Transfer aborted in previous step:"
                 << m_current_url.toString();
        if (m_sink)
        {
            m_sink->abort();
        }
        resetReply();
        emitAborted();
        return;
    }

    QByteArray remaining = m_reply->readAll();
    if (m_sink)
    {
        if (!remaining.isEmpty())
        {
            qCDebug(lcNet) << "Writing extra" << remaining.size() << "bytes";
            if (const auto res = m_sink->write(remaining); !res)
            {
                m_transfer_state = State::Failed;
                qCDebug(lcNet) << "Transfer failed to write:"
                               << m_current_url.toString();
                m_sink->abort();
                resetReply();
                emitFailed(res.error());
                return;
            }
        }
        if (const auto res = m_sink->finalize(*m_reply); !res)
        {
            m_transfer_state = State::Failed;
            qCDebug(lcNet) << "Transfer failed to finalize:"
                           << m_current_url.toString();
            m_sink->abort();
            resetReply();
            emitFailed(res.error());
            return;
        }
        m_transfer_state = State::Succeeded;
    }
    else
    {
        QNetworkReply* reply = m_reply;
        m_reply = nullptr;
        reply->disconnect(this);
        reply->deleteLater();
        if (const auto res = handleResponse(*reply, remaining); !res)
        {
            if (isRunning())
            {
                emitFailed(res.error());
            }
            return;
        }
        if (!isRunning())
        {
            return;
        }
    }

    resetReply();
    qint64 done = 0;
    if (m_progressTotal > 0)
    {
        done = qMax(m_progress, m_progressTotal);
    }
    else if (m_expected_size > 0)
    {
        done = qMax(m_progress, m_expected_size);
    }
    else
    {
        done = qMax(m_progress, qint64{1});
    }
    if (m_progress != done || m_progressTotal != done)
    {
        if (formatsByteProgress())
        {
            setProgressFormat(done > 0 ? Strings::formatByteProgress(done, done)
                                       : QString());
        }
        setProgress(done, done);
    }
    qCDebug(lcNet) << "Transfer succeeded:" << m_current_url.toString();
    emitSucceeded();
}

void NetAction::onRetryTimeout()
{
    if (!isRunning() || m_transfer_state == State::AbortedByUser)
    {
        return;
    }
    startRequest();
}

#include "moc_NetAction.cpp"
