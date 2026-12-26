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

#include "MSAStep.h"
#include "Logging.h"

#include <QDateTime>
#include <QDebug>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonParseError>
#include <QNetworkAccessManager>
#include <QNetworkRequest>
#include <QUrl>
#include <QVariant>

#include <algorithm>
#include <initializer_list>
#include <utility>

#include "Application.h"
#include "minecraft/auth/AccountData.h"

namespace
{

using namespace Qt::StringLiterals;

constexpr int k_request_timeout_ms = 30 * 1000;
constexpr int k_min_poll_interval_s = 1;
constexpr int k_default_poll_interval_s = 5;
constexpr int k_max_poll_interval_s = 300;
constexpr int k_max_expires_in_s = 86400;

QUrl deviceCodeUrl()
{
    return QUrl(
        u"https://login.microsoftonline.com/consumers/oauth2/v2.0/devicecode"_s);
}

QUrl tokenUrl()
{
    return QUrl(
        u"https://login.microsoftonline.com/consumers/oauth2/v2.0/token"_s);
}

QByteArray encodeForm(
    std::initializer_list<std::pair<QByteArray, QByteArray>> params)
{
    QByteArray out;
    bool first = true;
    for (const auto& entry : params)
    {
        if (!first)
        {
            out.append('&');
        }
        first = false;
        out.append(QUrl::toPercentEncoding(entry.first));
        out.append('=');
        out.append(QUrl::toPercentEncoding(entry.second));
    }
    return out;
}

QJsonObject parseJsonObject(const QByteArray& data)
{
    QJsonParseError parse_error;
    const QJsonDocument doc = QJsonDocument::fromJson(data, &parse_error);
    if (parse_error.error != QJsonParseError::NoError || !doc.isObject())
    {
        return {};
    }
    return doc.object();
}

int parsePositiveInt(const QJsonObject& obj, QLatin1StringView key, bool* ok)
{
    const QJsonValue value = obj.value(key);
    bool converted = false;
    const int number = value.toVariant().toInt(&converted);
    if (ok != nullptr)
    {
        *ok = converted && number > 0;
    }
    return converted ? number : 0;
}

}  // namespace

MSAStep::MSAStep(AccountDataPtr data, Action action)
    : AuthStep(std::move(data)), m_action(action)
{
    m_clientid = APPLICATION->getMSAClientID();

    m_expirationtimer.setTimerType(Qt::VeryCoarseTimer);
    m_expirationtimer.setSingleShot(true);
    connect(&m_expirationtimer, &QTimer::timeout, this,
            &MSAStep::onPollExpired);

    m_polltimer.setTimerType(Qt::VeryCoarseTimer);
    m_polltimer.setSingleShot(true);
    connect(&m_polltimer, &QTimer::timeout, this, &MSAStep::onPollTimeout);
}

MSAStep::~MSAStep() noexcept
{
    abort();
}

QString MSAStep::describe()
{
    return tr("Logging in with Microsoft account.");
}

void MSAStep::abort()
{
    stopPolling();
}

void MSAStep::perform()
{
    switch (m_action)
    {
        case Refresh:
            startRefresh();
            return;
        case Login:
            startLogin();
            return;
    }
}

void MSAStep::startLogin()
{
    stopPolling();

    const QString internal_id = m_data->internalId;
    const AccountState account_state = m_data->accountState;
    *m_data = AccountData();
    m_data->internalId = internal_id;
    m_data->accountState = account_state;
    m_data->msaClientID = m_clientid;

    const QByteArray payload =
        encodeForm({{"client_id"_ba, m_clientid.toUtf8()},
                    {"scope"_ba, "XboxLive.signin offline_access"_ba}});
    postForm(deviceCodeUrl(), payload, &MSAStep::onDeviceCodeFinished);
}

void MSAStep::startRefresh()
{
    stopPolling();

    if (m_data->msaClientID != m_clientid)
    {
        Q_EMIT hideVerificationUriAndCode();
        Q_EMIT finished(AccountTaskState::STATE_DISABLED,
                        tr("Microsoft user authentication failed - "
                           "client identification has changed."));
        return;
    }
    if (m_data->msaToken.refresh_token.isEmpty())
    {
        qCWarning(lcAuth) << "MSAStep: missing refresh token";
        failHard(tr("Microsoft user authentication failed."));
        return;
    }

    qCDebug(lcAuth) << "MSAStep: refreshing token ending in ..."
             << m_data->msaToken.refresh_token.right(7);

    const QByteArray payload = encodeForm(
        {{"client_id"_ba, m_clientid.toUtf8()},
         {"refresh_token"_ba, m_data->msaToken.refresh_token.toUtf8()},
         {"grant_type"_ba, "refresh_token"_ba}});
    postForm(tokenUrl(), payload, &MSAStep::onRefreshFinished);
}

void MSAStep::postForm(const QUrl& url, const QByteArray& payload,
                       void (MSAStep::*slot)())
{
    abortReply();

    QNetworkRequest request(url);
    request.setTransferTimeout(k_request_timeout_ms);
    request.setHeader(QNetworkRequest::ContentTypeHeader,
                      "application/x-www-form-urlencoded"_ba);
    const QString user_agent = APPLICATION->getUserAgent();
    if (!user_agent.isEmpty())
    {
        request.setHeader(QNetworkRequest::UserAgentHeader,
                          user_agent.toUtf8());
    }

    QNetworkReply* reply = APPLICATION->network()->post(request, payload);
    m_reply.reset(reply);
    connect(reply, &QNetworkReply::finished, this, slot, Qt::QueuedConnection);
}

void MSAStep::abortReply()
{
    if (m_reply)
    {
        m_reply->disconnect(this);
        m_reply->abort();
        m_reply.reset();
    }
}

void MSAStep::stopPolling()
{
    m_expired = true;
    m_expirationtimer.stop();
    m_polltimer.stop();
    m_devicecode.clear();
    abortReply();
}

void MSAStep::startPolling(int expires, int interval)
{
    m_expired = false;
    m_pollinterval =
        std::clamp(interval, k_min_poll_interval_s, k_max_poll_interval_s);
    const int clamped_expires = std::clamp(expires, 1, k_max_expires_in_s);

    m_expirationtimer.start(clamped_expires * 1000);
    m_polltimer.start(m_pollinterval * 1000);
}

void MSAStep::onDeviceCodeFinished()
{
    auto* reply = qobject_cast<QNetworkReply*>(sender());
    if (reply == nullptr || reply != m_reply.get())
    {
        return;
    }
    unique_qobject_ptr<QNetworkReply> guard = std::move(m_reply);

    const QByteArray body = reply->readAll();
    const QJsonObject obj = parseJsonObject(body);

    if (reply->error() != QNetworkReply::NoError)
    {
        qCWarning(lcAuth) << "MSAStep: device code request failed:"
                   << reply->errorString()
                   << obj.value("error"_L1).toString()
                   << obj.value("error_description"_L1).toString();
        failHard(tr("Microsoft user authentication failed."));
        return;
    }

    const QString device_code = obj.value("device_code"_L1).toString();
    const QString user_code = obj.value("user_code"_L1).toString();
    QString verification_str = obj.value("verification_uri"_L1).toString();
    if (verification_str.isEmpty())
    {
        verification_str = obj.value("verification_url"_L1).toString();
    }
    const QUrl verification_uri(verification_str);

    bool has_expires = false;
    const int expires_in = parsePositiveInt(obj, "expires_in"_L1, &has_expires);

    if (device_code.isEmpty() || user_code.isEmpty() ||
        !verification_uri.isValid() || verification_uri.isEmpty() ||
        !has_expires)
    {
        qCWarning(lcAuth) << "MSAStep: invalid device authorization response:"
                   << obj.value("error"_L1).toString()
                   << obj.value("error_description"_L1).toString();
        failHard(tr("Microsoft user authentication failed."));
        return;
    }

    bool has_interval = false;
    int interval = parsePositiveInt(obj, "interval"_L1, &has_interval);
    if (!has_interval)
    {
        interval = k_default_poll_interval_s;
    }

    m_devicecode = device_code;
    Q_EMIT showVerificationUriAndCode(verification_uri, user_code, expires_in);
    startPolling(expires_in, interval);
}

void MSAStep::onPollTimeout()
{
    if (m_expired || !m_expirationtimer.isActive() || m_devicecode.isEmpty())
    {
        return;
    }

    const QByteArray payload = encodeForm(
        {{"client_id"_ba, m_clientid.toUtf8()},
         {"device_code"_ba, m_devicecode.toUtf8()},
         {"grant_type"_ba,
          "urn:ietf:params:oauth:grant-type:device_code"_ba}});
    postForm(tokenUrl(), payload, &MSAStep::onPollReplyFinished);
}

void MSAStep::onPollReplyFinished()
{
    auto* reply = qobject_cast<QNetworkReply*>(sender());
    if (reply == nullptr || reply != m_reply.get())
    {
        return;
    }
    unique_qobject_ptr<QNetworkReply> guard = std::move(m_reply);

    if (m_expired || !m_expirationtimer.isActive())
    {
        return;
    }

    const QNetworkReply::NetworkError net_error = reply->error();
    if (net_error == QNetworkReply::TimeoutError ||
        net_error == QNetworkReply::OperationCanceledError)
    {
        // RFC 8628 section 3.2: back off polling frequency on timeouts.
        m_pollinterval = std::clamp(m_pollinterval * 2, k_min_poll_interval_s,
                                    k_max_poll_interval_s);
        m_polltimer.start(m_pollinterval * 1000);
        return;
    }

    const QJsonObject obj = parseJsonObject(reply->readAll());
    const QString oauth_error = obj.value("error"_L1).toString();

    if (oauth_error == "authorization_pending"_L1)
    {
        m_polltimer.start(m_pollinterval * 1000);
        return;
    }
    if (oauth_error == "slow_down"_L1)
    {
        // RFC 8628 section 3.5: increase polling interval by 5 seconds.
        m_pollinterval = std::clamp(m_pollinterval + 5, k_min_poll_interval_s,
                                    k_max_poll_interval_s);
        m_polltimer.start(m_pollinterval * 1000);
        return;
    }

    stopPolling();

    if (!oauth_error.isEmpty())
    {
        qCWarning(lcAuth) << "MSAStep: device token poll failed:" << oauth_error
                   << obj.value("error_description"_L1).toString();
        failHard(tr("Microsoft user authentication failed."));
        return;
    }

    const QString access_token = obj.value("access_token"_L1).toString();
    if (net_error != QNetworkReply::NoError || access_token.isEmpty())
    {
        qCWarning(lcAuth) << "MSAStep: token poll failed without access token:"
                   << reply->errorString();
        failHard(tr("Microsoft user authentication failed."));
        return;
    }

    const QDateTime now = QDateTime::currentDateTimeUtc();
    m_data->msaToken.token = access_token;
    m_data->msaToken.issueInstant = now;
    bool has_expires = false;
    const int expires_in = parsePositiveInt(obj, "expires_in"_L1, &has_expires);
    if (has_expires)
    {
        m_data->msaToken.notAfter = now.addSecs(expires_in);
    }
    const QString refresh_token = obj.value("refresh_token"_L1).toString();
    if (!refresh_token.isEmpty())
    {
        m_data->msaToken.refresh_token = refresh_token;
    }
    m_data->msaToken.validity = Validity::Certain;

    Q_EMIT hideVerificationUriAndCode();
    Q_EMIT finished(AccountTaskState::STATE_WORKING, tr("Got MSA token"));
}

void MSAStep::onPollExpired()
{
    if (m_expired)
    {
        return;
    }
    stopPolling();
    failHard(tr("Microsoft user authentication failed."));
}

void MSAStep::onRefreshFinished()
{
    auto* reply = qobject_cast<QNetworkReply*>(sender());
    if (reply == nullptr || reply != m_reply.get())
    {
        return;
    }
    unique_qobject_ptr<QNetworkReply> guard = std::move(m_reply);

    const QNetworkReply::NetworkError net_error = reply->error();
    if (net_error == QNetworkReply::NoError)
    {
        const QJsonObject obj = parseJsonObject(reply->readAll());
        const QString access_token = obj.value("access_token"_L1).toString();
        // Captive portals or transient proxies can return 200 without a token;
        // preserve existing credentials and treat as offline.
        if (access_token.isEmpty())
        {
            qCWarning(lcAuth)
                << "MSAStep: refresh response did not contain an access token";
            failOffline(
                tr("Microsoft user authentication ended with a network error."));
            return;
        }

        const QDateTime now = QDateTime::currentDateTimeUtc();
        m_data->msaToken.token = access_token;
        m_data->msaToken.issueInstant = now;
        bool has_expires = false;
        const int expires_in =
            parsePositiveInt(obj, "expires_in"_L1, &has_expires);
        m_data->msaToken.notAfter =
            has_expires ? now.addSecs(expires_in) : QDateTime();
        const QString refresh_token = obj.value("refresh_token"_L1).toString();
        if (!refresh_token.isEmpty())
        {
            m_data->msaToken.refresh_token = refresh_token;
        }
        m_data->msaToken.validity = Validity::Certain;

        Q_EMIT hideVerificationUriAndCode();
        Q_EMIT finished(AccountTaskState::STATE_WORKING, tr("Got MSA token"));
        return;
    }

    qCWarning(lcAuth) << "MSAStep: token refresh error:" << net_error << "-"
               << reply->errorString();
    switch (net_error)
    {
        case QNetworkReply::AuthenticationRequiredError:
        case QNetworkReply::ContentAccessDenied:
        case QNetworkReply::ContentOperationNotPermittedError:
        case QNetworkReply::ProtocolInvalidOperationError:
            failHard(tr("Microsoft user authentication failed."));
            return;
        case QNetworkReply::ContentGoneError:
            failGone(tr("Microsoft user authentication failed - user no "
                        "longer exists."));
            return;
        default:
            failOffline(
                tr("Microsoft user authentication ended with a network error."));
            return;
    }
}

void MSAStep::failHard(const QString& message)
{
    m_data->msaToken = Token();
    Q_EMIT hideVerificationUriAndCode();
    Q_EMIT finished(AccountTaskState::STATE_FAILED_HARD, message);
}

void MSAStep::failGone(const QString& message)
{
    m_data->msaToken = Token();
    Q_EMIT hideVerificationUriAndCode();
    Q_EMIT finished(AccountTaskState::STATE_FAILED_GONE, message);
}

void MSAStep::failOffline(const QString& message)
{
    Q_EMIT hideVerificationUriAndCode();
    Q_EMIT finished(AccountTaskState::STATE_OFFLINE, message);
}

#include "moc_MSAStep.cpp"
