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

#include "MSAOAuth.h"
#include "Logging.h"

#include <QDateTime>
#include <QDebug>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonParseError>
#include <QNetworkAccessManager>
#include <QNetworkRequest>
#include <QUrl>
#include <QUrlQuery>
#include <QVariant>

#include <algorithm>
#include <initializer_list>
#include <utility>

#include "Application.h"

using namespace Qt::StringLiterals;

namespace
{

constexpr int k_msa_request_timeout_ms = 30 * 1000;
constexpr int k_msa_min_poll_interval_s = 1;
constexpr int k_msa_default_poll_interval_s = 5;
constexpr int k_msa_max_poll_interval_s = 300;
constexpr int k_msa_max_expires_in_s = 86400;

QUrl msaDeviceCodeUrl()
{
    return QUrl(
        u"https://login.microsoftonline.com/consumers/oauth2/v2.0/devicecode"_s);
}

QUrl msaTokenUrl()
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
        out.append(entry.first.toPercentEncoding());
        out.append('=');
        out.append(entry.second.toPercentEncoding());
    }
    return out;
}

QJsonObject parseMsaJsonObject(const QByteArray& data)
{
    QJsonParseError parse_error;
    const QJsonDocument doc = QJsonDocument::fromJson(data, &parse_error);
    if (parse_error.error != QJsonParseError::NoError || !doc.isObject())
    {
        return {};
    }
    return doc.object();
}

bool isTransientMsaNetworkError(QNetworkReply::NetworkError net_error,
                                const QVariant& status_attr)
{
    const int http_status = status_attr.isValid() ? status_attr.toInt() : 0;
    if (http_status <= 0 || (http_status >= 500 && http_status < 600))
    {
        return true;
    }
    return (net_error >= QNetworkReply::ConnectionRefusedError &&
            net_error <= QNetworkReply::UnknownNetworkError) ||
           (net_error >= QNetworkReply::ProxyConnectionRefusedError &&
            net_error <= QNetworkReply::UnknownProxyError) ||
           (net_error >= QNetworkReply::InternalServerError &&
            net_error <= QNetworkReply::UnknownServerError);
}

int parseMsaPositiveInt(const QJsonObject& obj, QLatin1StringView key, bool* ok)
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

void storeMsaTokens(Token& target, const QJsonObject& obj,
                    const QString& accesstoken, bool clearmissingexpiry)
{
    const QDateTime now = QDateTime::currentDateTimeUtc();
    target.token = accesstoken;
    target.issueInstant = now;
    bool has_expires = false;
    const int expires_in =
        parseMsaPositiveInt(obj, "expires_in"_L1, &has_expires);
    if (has_expires)
    {
        target.notAfter = now.addSecs(expires_in);
    }
    else if (clearmissingexpiry)
    {
        target.notAfter = QDateTime();
    }
    const QString refresh_token = obj.value("refresh_token"_L1).toString();
    if (!refresh_token.isEmpty())
    {
        target.refresh_token = refresh_token;
    }
    target.validity = Validity::Certain;
}

}  // namespace

MSAOAuth::MSAOAuth(AccountDataPtr data, QObject* parent,
                   QNetworkAccessManager* network, QString client_id)
    : QObject(parent),
      m_data(std::move(data)),
      m_network(network),
      m_client_id(std::move(client_id))
{
    if (m_client_id.isEmpty())
    {
        if (auto* app = qobject_cast<Application*>(QCoreApplication::instance()))
        {
            m_client_id = app->getMSAClientID();
        }
    }

    m_expiration_timer.setTimerType(Qt::VeryCoarseTimer);
    m_expiration_timer.setSingleShot(true);
    connect(&m_expiration_timer, &QTimer::timeout, this,
            &MSAOAuth::onPollExpired);

    m_poll_timer.setTimerType(Qt::VeryCoarseTimer);
    m_poll_timer.setSingleShot(true);
    connect(&m_poll_timer, &QTimer::timeout, this, &MSAOAuth::onPollTimeout);
}

MSAOAuth::~MSAOAuth() noexcept
{
    m_expired = true;
    m_expiration_timer.stop();
    m_poll_timer.stop();
    if (m_reply)
    {
        m_reply->disconnect(this);
        m_reply->abort();
        m_reply->deleteLater();
        m_reply.clear();
    }
}

QUrl MSAOAuth::buildVerificationUrl(const QUrl& uri, const QString& code)
{
    QUrl result = uri;
    const QString host = result.host();
    if (!code.isEmpty() &&
        result.scheme().compare("https"_L1, Qt::CaseInsensitive) == 0 &&
        result.port() == -1 && result.userInfo().isEmpty() &&
        (host.compare("www.microsoft.com"_L1, Qt::CaseInsensitive) == 0 ||
         host.compare("microsoft.com"_L1, Qt::CaseInsensitive) == 0) &&
        result.path() == "/link"_L1)
    {
        QUrlQuery query(result);
        if (!query.hasQueryItem(u"otc"_s))
        {
            query.addQueryItem(u"otc"_s, code);
            result.setQuery(query);
        }
    }
    return result;
}

void MSAOAuth::abort()
{
    stopPolling();
}

void MSAOAuth::startLogin()
{
    stopPolling();

    const QString internal_id = m_data->internalId;
    const AccountState account_state = m_data->accountState;
    *m_data = AccountData();
    m_data->internalId = internal_id;
    m_data->accountState = account_state;
    m_data->msaClientID = m_client_id;

    const QByteArray payload =
        encodeForm({{"client_id"_ba, m_client_id.toUtf8()},
                    {"scope"_ba, "XboxLive.signin offline_access"_ba}});
    postForm(msaDeviceCodeUrl(), payload, &MSAOAuth::onDeviceCodeFinished);
}

void MSAOAuth::startRefresh()
{
    stopPolling();

    if (m_data->msaClientID != m_client_id)
    {
        Q_EMIT hideVerificationUriAndCode();
        Q_EMIT finished(AccountTaskState::STATE_DISABLED,
                        tr("Microsoft user authentication failed - "
                           "client identification has changed."));
        return;
    }
    if (m_data->msaToken.refresh_token.isEmpty())
    {
        qCWarning(lcAuth) << "MSAOAuth: missing refresh token";
        failHard(tr("Microsoft user authentication failed."));
        return;
    }

    qCDebug(lcAuth) << "MSAOAuth: refreshing token";

    const QByteArray payload = encodeForm(
        {{"client_id"_ba, m_client_id.toUtf8()},
         {"refresh_token"_ba, m_data->msaToken.refresh_token.toUtf8()},
         {"grant_type"_ba, "refresh_token"_ba}});
    postForm(msaTokenUrl(), payload, &MSAOAuth::onRefreshFinished);
}

void MSAOAuth::postForm(const QUrl& url, const QByteArray& payload,
                        void (MSAOAuth::*slot)())
{
    abortReply();

    QNetworkRequest request(url);
    request.setTransferTimeout(k_msa_request_timeout_ms);
    request.setHeader(QNetworkRequest::ContentTypeHeader,
                      "application/x-www-form-urlencoded"_ba);
    auto* app = qobject_cast<Application*>(QCoreApplication::instance());
    const QString user_agent = app ? app->getUserAgent() : QString();
    if (!user_agent.isEmpty())
    {
        request.setHeader(QNetworkRequest::UserAgentHeader,
                          user_agent.toUtf8());
    }

    QNetworkAccessManager* net =
        m_network != nullptr ? m_network : (app ? app->network() : nullptr);
    Q_ASSERT(net != nullptr);
    QNetworkReply* reply = net->post(request, payload);
    m_reply = reply;
    connect(reply, &QNetworkReply::finished, this, slot, Qt::QueuedConnection);
}

void MSAOAuth::abortReply()
{
    if (m_reply)
    {
        QNetworkReply* reply = m_reply;
        m_reply = nullptr;
        reply->disconnect(this);
        reply->abort();
        reply->deleteLater();
    }
}

void MSAOAuth::stopPolling()
{
    m_expired = true;
    m_expiration_timer.stop();
    m_poll_timer.stop();
    m_device_code.clear();
    abortReply();
}

void MSAOAuth::startPolling(int expires, int interval)
{
    m_expired = false;
    m_poll_interval = qBound(k_msa_min_poll_interval_s, interval,
                             k_msa_max_poll_interval_s);
    const int clamped_expires = qBound(1, expires, k_msa_max_expires_in_s);

    m_expiration_timer.start(clamped_expires * 1000);
    m_poll_timer.start(m_poll_interval * 1000);
}

void MSAOAuth::onDeviceCodeFinished()
{
    auto* reply = qobject_cast<QNetworkReply*>(sender());
    if (reply == nullptr || reply != m_reply)
    {
        return;
    }
    m_reply = nullptr;
    reply->disconnect(this);
    reply->deleteLater();

    const QJsonObject obj = parseMsaJsonObject(reply->readAll());
    if (reply->error() != QNetworkReply::NoError)
    {
        qCWarning(lcAuth) << "MSAOAuth: device code request failed:"
                          << reply->errorString()
                          << obj.value("error"_L1).toString()
                          << obj.value("error_description"_L1).toString();
        if (isTransientMsaNetworkError(
                reply->error(),
                reply->attribute(QNetworkRequest::HttpStatusCodeAttribute)))
        {
            failOffline(tr("Microsoft user authentication failed."));
        }
        else
        {
            failHard(tr("Microsoft user authentication failed."));
        }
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
    const int expires_in =
        parseMsaPositiveInt(obj, "expires_in"_L1, &has_expires);

    const bool verification_uri_ok =
        verification_uri.isValid() && !verification_uri.isEmpty() &&
        verification_uri.scheme().compare("https"_L1, Qt::CaseInsensitive) ==
            0 &&
        !verification_uri.host().isEmpty();

    if (device_code.isEmpty() || user_code.isEmpty() || !verification_uri_ok ||
        !has_expires)
    {
        qCWarning(lcAuth) << "MSAOAuth: invalid device authorization response:"
                          << obj.value("error"_L1).toString()
                          << obj.value("error_description"_L1).toString();
        failHard(tr("Microsoft user authentication failed."));
        return;
    }

    bool has_interval = false;
    int interval = parseMsaPositiveInt(obj, "interval"_L1, &has_interval);
    if (!has_interval)
    {
        interval = k_msa_default_poll_interval_s;
    }

    m_device_code = device_code;
    Q_EMIT showVerificationUriAndCode(verification_uri, user_code, expires_in);
    startPolling(expires_in, interval);
}

void MSAOAuth::onPollTimeout()
{
    if (m_expired || !m_expiration_timer.isActive() || m_device_code.isEmpty())
    {
        return;
    }

    const QByteArray payload = encodeForm(
        {{"client_id"_ba, m_client_id.toUtf8()},
         {"device_code"_ba, m_device_code.toUtf8()},
         {"grant_type"_ba,
          "urn:ietf:params:oauth:grant-type:device_code"_ba}});
    postForm(msaTokenUrl(), payload, &MSAOAuth::onPollReplyFinished);
}

void MSAOAuth::onPollReplyFinished()
{
    auto* reply = qobject_cast<QNetworkReply*>(sender());
    if (reply == nullptr || reply != m_reply)
    {
        return;
    }
    m_reply = nullptr;
    reply->disconnect(this);
    reply->deleteLater();

    if (m_expired || !m_expiration_timer.isActive())
    {
        return;
    }

    const QNetworkReply::NetworkError net_error = reply->error();
    if (net_error == QNetworkReply::TimeoutError ||
        net_error == QNetworkReply::OperationCanceledError)
    {
        // RFC 8628 section 3.2: back off polling frequency on timeouts.
        m_poll_interval = qBound(k_msa_min_poll_interval_s, m_poll_interval * 2,
                                 k_msa_max_poll_interval_s);
        m_poll_timer.start(m_poll_interval * 1000);
        return;
    }

    if (net_error != QNetworkReply::NoError &&
        isTransientMsaNetworkError(
            net_error,
            reply->attribute(QNetworkRequest::HttpStatusCodeAttribute)))
    {
        stopPolling();
        qCWarning(lcAuth) << "MSAOAuth: token poll network error:" << net_error
                          << "-" << reply->errorString();
        failOffline(
            tr("Microsoft user authentication ended with a network error."));
        return;
    }

    const QJsonObject obj = parseMsaJsonObject(reply->readAll());
    const QString oauth_error = obj.value("error"_L1).toString();

    if (oauth_error == "authorization_pending"_L1)
    {
        m_poll_timer.start(m_poll_interval * 1000);
        return;
    }
    if (oauth_error == "slow_down"_L1)
    {
        // RFC 8628 section 3.5: increase polling interval by 5 seconds.
        m_poll_interval = qBound(k_msa_min_poll_interval_s, m_poll_interval + 5,
                                 k_msa_max_poll_interval_s);
        m_poll_timer.start(m_poll_interval * 1000);
        return;
    }

    stopPolling();

    if (!oauth_error.isEmpty())
    {
        qCWarning(lcAuth) << "MSAOAuth: device token poll failed:"
                          << oauth_error
                          << obj.value("error_description"_L1).toString();
        failHard(tr("Microsoft user authentication failed."));
        return;
    }

    const QString access_token = obj.value("access_token"_L1).toString();
    if (net_error != QNetworkReply::NoError || access_token.isEmpty())
    {
        qCWarning(lcAuth) << "MSAOAuth: token poll failed without access token:"
                          << reply->errorString();
        failHard(tr("Microsoft user authentication failed."));
        return;
    }

    storeMsaTokens(m_data->msaToken, obj, access_token, false);
    Q_EMIT hideVerificationUriAndCode();
    Q_EMIT finished(AccountTaskState::STATE_WORKING, {});
}

void MSAOAuth::onPollExpired()
{
    if (m_expired)
    {
        return;
    }
    stopPolling();
    failHard(tr("Microsoft user authentication failed."));
}

void MSAOAuth::onRefreshFinished()
{
    auto* reply = qobject_cast<QNetworkReply*>(sender());
    if (reply == nullptr || reply != m_reply)
    {
        return;
    }
    m_reply = nullptr;
    reply->disconnect(this);
    reply->deleteLater();

    const QNetworkReply::NetworkError net_error = reply->error();
    if (net_error == QNetworkReply::NoError)
    {
        const QJsonObject obj = parseMsaJsonObject(reply->readAll());
        const QString access_token = obj.value("access_token"_L1).toString();
        // Captive portals or transient proxies can return 200 without a token;
        // preserve existing credentials and treat as offline.
        if (access_token.isEmpty())
        {
            qCWarning(lcAuth)
                << "MSAOAuth: refresh response did not contain an access token";
            failOffline(
                tr("Microsoft user authentication ended with a network error."));
            return;
        }

        storeMsaTokens(m_data->msaToken, obj, access_token, true);
        Q_EMIT hideVerificationUriAndCode();
        Q_EMIT finished(AccountTaskState::STATE_WORKING, {});
        return;
    }

    qCWarning(lcAuth) << "MSAOAuth: token refresh error:" << net_error << "-"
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

void MSAOAuth::failHard(const QString& message)
{
    m_data->msaToken = Token();
    Q_EMIT hideVerificationUriAndCode();
    Q_EMIT finished(AccountTaskState::STATE_FAILED_HARD, message);
}

void MSAOAuth::failGone(const QString& message)
{
    m_data->msaToken = Token();
    Q_EMIT hideVerificationUriAndCode();
    Q_EMIT finished(AccountTaskState::STATE_FAILED_GONE, message);
}

void MSAOAuth::failOffline(const QString& message)
{
    Q_EMIT hideVerificationUriAndCode();
    Q_EMIT finished(AccountTaskState::STATE_OFFLINE, message);
}

#include "moc_MSAOAuth.cpp"
