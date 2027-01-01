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

#include "AccountTask.h"
#include "Logging.h"

#include <QDateTime>
#include <QDebug>
#include <QHostAddress>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonParseError>
#include <QNetworkRequest>
#include <QUuid>

#include <cstdint>
#include <utility>

#include "minecraft/auth/AuthRequest.h"
#include "minecraft/auth/MSAOAuth.h"
#include "minecraft/auth/Parsers.h"
#include "net/NetUtils.h"

using namespace Qt::StringLiterals;

namespace
{
QString stripTrailingSlashes(QString url)
{
    while (url.endsWith(u'/'))
    {
        url.chop(1);
    }
    return url;
}

AccountTaskState errorStateFor(QNetworkReply::NetworkError error)
{
    return Net::isApplicationError(error) ? AccountTaskState::STATE_FAILED_SOFT
                                          : AccountTaskState::STATE_OFFLINE;
}
}  // namespace

AccountTask::AccountTask(AccountDataPtr data, Flow flow, QString password,
                         QObject* parent)
    : Task(parent), m_data(std::move(data)), m_password(std::move(password))
{
    Q_ASSERT(m_data != nullptr);
    setAbortable(true);
    setStatus(stateMessage());

    switch (flow)
    {
        case Flow::MSALogin:
            m_stages = {Stage::MSALogin,      Stage::XboxUser,
                        Stage::XboxAuthLive,  Stage::XboxAuthMojang,
                        Stage::LauncherLogin, Stage::Entitlements,
                        Stage::MinecraftProfile, Stage::GetSkin};
            break;
        case Flow::MSARefresh:
            m_stages = {Stage::MSARefresh,    Stage::XboxUser,
                        Stage::XboxAuthLive,  Stage::XboxAuthMojang,
                        Stage::LauncherLogin, Stage::Entitlements,
                        Stage::MinecraftProfile, Stage::GetSkin};
            break;
        case Flow::AuthlibInjectorLogin:
        case Flow::AuthlibInjectorRefresh:
            m_stages = {Stage::AuthlibDiscover, Stage::YggdrasilAuth,
                        Stage::MojangProfile, Stage::GetSkin};
            break;
        case Flow::Offline:
            m_stages = {Stage::OfflineComplete};
            break;
    }
}

AccountTask::~AccountTask()
{
    if (m_request)
    {
        m_request->disconnect(this);
    }
    if (m_msa_oauth)
    {
        m_msa_oauth->disconnect(this);
    }
}

void AccountTask::stopActiveRequest()
{
    if (m_request)
    {
        AuthRequest* request = m_request;
        m_request = nullptr;
        request->disconnect(this);
        request->abort();
        request->deleteLater();
    }
    if (m_msa_oauth)
    {
        MSAOAuth* oauth = m_msa_oauth;
        m_msa_oauth = nullptr;
        oauth->disconnect(this);
        oauth->abort();
        oauth->deleteLater();
    }
}

bool AccountTask::abort()
{
    if (!isRunning())
    {
        return false;
    }
    stopActiveRequest();
    m_current_stage = Stage::None;
    m_stages.clear();
    Q_EMIT hideVerificationUriAndCode();
    emitAborted();
    return true;
}

void AccountTask::executeTask()
{
    if (!isRunning() || m_current_stage != Stage::None)
    {
        return;
    }
    changeState(AccountTaskState::STATE_WORKING);
    nextStage();
}

const char* AccountTask::stageName(Stage stage) noexcept
{
    switch (stage)
    {
        case Stage::MSALogin:
            return "MSALogin";
        case Stage::MSARefresh:
            return "MSARefresh";
        case Stage::XboxUser:
            return "XboxUser";
        case Stage::XboxAuthLive:
            return "XboxAuthLive";
        case Stage::XboxAuthMojang:
            return "XboxAuthMojang";
        case Stage::LauncherLogin:
            return "LauncherLogin";
        case Stage::Entitlements:
            return "Entitlements";
        case Stage::MinecraftProfile:
            return "MinecraftProfile";
        case Stage::AuthlibDiscover:
            return "AuthlibDiscover";
        case Stage::YggdrasilAuth:
            return "YggdrasilAuth";
        case Stage::MojangProfile:
            return "MojangProfile";
        case Stage::GetSkin:
            return "GetSkin";
        case Stage::OfflineComplete:
            return "OfflineComplete";
        case Stage::None:
            return "None";
    }
    return "None";
}

QString AccountTask::describeStage(Stage stage) const
{
    switch (stage)
    {
        case Stage::MSALogin:
        case Stage::MSARefresh:
            return tr("Logging in with Microsoft account.");
        case Stage::XboxUser:
            return tr("Logging in as an Xbox user.");
        case Stage::XboxAuthLive:
            return tr("Getting authorization to access %1 services.")
                .arg(u"Xbox"_s);
        case Stage::XboxAuthMojang:
            return tr("Getting authorization to access %1 services.")
                .arg(u"Mojang"_s);
        case Stage::LauncherLogin:
            return tr("Accessing Mojang services.");
        case Stage::Entitlements:
            return tr("Determining game ownership.");
        case Stage::MinecraftProfile:
        case Stage::MojangProfile:
            return tr("Fetching the Minecraft profile.");
        case Stage::AuthlibDiscover:
            return tr("Fetching authlib injector API URL");
        case Stage::YggdrasilAuth:
            return tr("Logging in with %1 account.")
                .arg(m_data->authlibInjectorBaseUrl);
        case Stage::GetSkin:
            return tr("Getting skin.");
        case Stage::OfflineComplete:
            return tr("Creating offline account.");
        case Stage::None:
            return tr("Working");
    }
    return tr("Working");
}

QString AccountTask::stateMessage() const
{
    switch (m_task_state)
    {
        case AccountTaskState::STATE_CREATED:
            return tr("Waiting");
        case AccountTaskState::STATE_WORKING:
            return describeStage(m_current_stage);
        case AccountTaskState::STATE_SUCCEEDED:
            return tr("Authentication task succeeded.");
        case AccountTaskState::STATE_OFFLINE:
            return tr("Failed to contact the authentication server.");
        case AccountTaskState::STATE_DISABLED:
            return tr(
                "Client ID has changed. New session needs to be created.");
        case AccountTaskState::STATE_FAILED_SOFT:
            return tr("Encountered an error during authentication.");
        case AccountTaskState::STATE_FAILED_HARD:
            return tr("Failed to authenticate. The session has expired.");
        case AccountTaskState::STATE_FAILED_GONE:
            return tr("Failed to authenticate. The account no longer exists.");
    }
    return {};
}

bool AccountTask::changeState(AccountTaskState state, QString reason)
{
    m_task_state = state;
    setStatus(stateMessage());
    switch (state)
    {
        case AccountTaskState::STATE_CREATED:
            return true;
        case AccountTaskState::STATE_WORKING:
            m_data->accountState = AccountState::Working;
            return true;
        case AccountTaskState::STATE_SUCCEEDED:
            m_data->accountState = AccountState::Online;
            emitSucceeded();
            return false;
        case AccountTaskState::STATE_OFFLINE:
            m_data->accountState = AccountState::Offline;
            emitFailed(reason);
            return false;
        case AccountTaskState::STATE_DISABLED:
            m_data->accountState = AccountState::Disabled;
            emitFailed(reason);
            return false;
        case AccountTaskState::STATE_FAILED_SOFT:
            m_data->accountState = AccountState::Errored;
            emitFailed(reason);
            return false;
        case AccountTaskState::STATE_FAILED_HARD:
            m_data->accountState = AccountState::Expired;
            emitFailed(reason);
            return false;
        case AccountTaskState::STATE_FAILED_GONE:
            m_data->accountState = AccountState::Gone;
            emitFailed(reason);
            return false;
    }
    return false;
}

void AccountTask::finishStage(AccountTaskState state, QString message)
{
    if (state == AccountTaskState::STATE_SUCCEEDED)
    {
        m_data->validity_ = Validity::Certain;
    }
    if (state != AccountTaskState::STATE_CREATED &&
        state != AccountTaskState::STATE_WORKING)
    {
        stopActiveRequest();
        m_current_stage = Stage::None;
        m_stages.clear();
    }
    if (changeState(state, std::move(message)))
    {
        nextStage();
    }
}

void AccountTask::nextStage()
{
    if (m_stages.empty())
    {
        m_current_stage = Stage::None;
        m_data->validity_ = Validity::Certain;
        changeState(AccountTaskState::STATE_SUCCEEDED);
        return;
    }

    m_current_stage = m_stages.front();
    m_stages.pop_front();
    setStatus(describeStage(m_current_stage));
    qCDebug(lcAuth) << "AccountTask:" << stageName(m_current_stage);
    startStage(m_current_stage);
}

void AccountTask::startStage(Stage stage)
{
    switch (stage)
    {
        case Stage::MSALogin:
        case Stage::MSARefresh:
        {
            stopActiveRequest();
            m_msa_oauth = new MSAOAuth(m_data, this);
            connect(m_msa_oauth, &MSAOAuth::finished, this,
                    &AccountTask::onMsaFinished);
            connect(m_msa_oauth, &MSAOAuth::showVerificationUriAndCode, this,
                    &AccountTask::showVerificationUriAndCode);
            connect(m_msa_oauth, &MSAOAuth::hideVerificationUriAndCode, this,
                    &AccountTask::hideVerificationUriAndCode);
            if (stage == Stage::MSALogin)
            {
                m_msa_oauth->startLogin();
            }
            else
            {
                m_msa_oauth->startRefresh();
            }
            return;
        }
        case Stage::XboxUser:
            startXboxUser();
            return;
        case Stage::XboxAuthLive:
            startXboxAuth(u"http://xboxlive.com"_s);
            return;
        case Stage::XboxAuthMojang:
            startXboxAuth(u"rp://api.minecraftservices.com/"_s);
            return;
        case Stage::LauncherLogin:
            startLauncherLogin();
            return;
        case Stage::Entitlements:
            startEntitlements();
            return;
        case Stage::MinecraftProfile:
            startMinecraftProfile();
            return;
        case Stage::AuthlibDiscover:
            startAuthlibDiscover();
            return;
        case Stage::YggdrasilAuth:
            startYggdrasilAuth();
            return;
        case Stage::MojangProfile:
            startMojangProfile();
            return;
        case Stage::GetSkin:
            startGetSkin();
            return;
        case Stage::OfflineComplete:
            finishStage(AccountTaskState::STATE_WORKING);
            return;
        case Stage::None:
            return;
    }
}

void AccountTask::onMsaFinished(AccountTaskState state, QString message)
{
    if (m_msa_oauth)
    {
        MSAOAuth* oauth = m_msa_oauth;
        m_msa_oauth = nullptr;
        oauth->disconnect(this);
        oauth->deleteLater();
    }
    finishStage(state, std::move(message));
}

void AccountTask::sendGet(const QNetworkRequest& request)
{
    stopActiveRequest();
    m_request = new AuthRequest(this);
    connect(m_request, &AuthRequest::finished, this,
            &AccountTask::onRequestDone);
    m_request->get(request);
}

void AccountTask::sendPost(const QNetworkRequest& request,
                           const QByteArray& body)
{
    stopActiveRequest();
    m_request = new AuthRequest(this);
    connect(m_request, &AuthRequest::finished, this,
            &AccountTask::onRequestDone);
    m_request->post(request, body);
}

void AccountTask::onRequestDone(QNetworkReply::NetworkError error,
                                QByteArray data,
                                QList<QNetworkReply::RawHeaderPair> headers)
{
    auto* requestor = qobject_cast<AuthRequest*>(sender());
    if (!requestor || requestor != m_request)
    {
        return;
    }
    const int http_status = requestor->httpStatus_;
    const QString error_string = requestor->errorString_;
    const QUrl effective_url = requestor->url();
    m_request = nullptr;
    requestor->disconnect(this);
    requestor->deleteLater();

    switch (m_current_stage)
    {
        case Stage::XboxUser:
            handleXboxUser(error, data, error_string);
            return;
        case Stage::XboxAuthLive:
            handleXboxAuth(error, data, error_string, m_data->xboxApiToken,
                           u"Xbox"_s);
            return;
        case Stage::XboxAuthMojang:
            handleXboxAuth(error, data, error_string,
                           m_data->mojangservicesToken, u"Mojang"_s);
            return;
        case Stage::LauncherLogin:
            handleLauncherLogin(error, data, error_string);
            return;
        case Stage::Entitlements:
            handleEntitlements(error, data, error_string);
            return;
        case Stage::MinecraftProfile:
            handleMinecraftProfile(error, data, http_status, error_string,
                                   false);
            return;
        case Stage::AuthlibDiscover:
            handleAuthlibDiscover(headers, effective_url);
            return;
        case Stage::YggdrasilAuth:
            handleYggdrasil(error, data, http_status, error_string);
            return;
        case Stage::MojangProfile:
            handleMinecraftProfile(error, data, http_status, error_string,
                                   true);
            return;
        case Stage::GetSkin:
            handleGetSkin(error, data);
            return;
        case Stage::None:
        case Stage::MSALogin:
        case Stage::MSARefresh:
        case Stage::OfflineComplete:
            return;
    }
}

void AccountTask::startXboxUser()
{
    const QJsonObject properties{
        {u"AuthMethod"_s, u"RPS"_s},
        {u"SiteName"_s, u"user.auth.xboxlive.com"_s},
        {u"RpsTicket"_s, u"d=%1"_s.arg(m_data->msaToken.token)},
    };
    const QJsonObject payload{
        {u"Properties"_s, properties},
        {u"RelyingParty"_s, u"http://auth.xboxlive.com"_s},
        {u"TokenType"_s, u"JWT"_s},
    };
    QNetworkRequest request(
        QUrl(u"https://user.auth.xboxlive.com/user/authenticate"_s));
    request.setHeader(QNetworkRequest::ContentTypeHeader,
                      u"application/json"_s);
    request.setRawHeader("Accept", "application/json");
    qCDebug(lcAuth) << "First layer of XBox auth ... commencing.";
    sendPost(request, QJsonDocument(payload).toJson(QJsonDocument::Compact));
}

void AccountTask::handleXboxUser(QNetworkReply::NetworkError error,
                                 const QByteArray& data,
                                 const QString& errorstring)
{
    if (error != QNetworkReply::NoError)
    {
        qCWarning(lcAuth) << "Reply error:" << error;
        finishStage(
            errorStateFor(error),
            tr("XBox user authentication failed: %1").arg(errorstring));
        return;
    }

    auto parsed = Parsers::parseXTokenResponse(data, u"UToken"_s);
    if (!parsed)
    {
        qCWarning(lcAuth) << parsed.error();
        finishStage(AccountTaskState::STATE_FAILED_SOFT,
                    tr("XBox user authentication response could not be "
                       "understood: %1")
                        .arg(parsed.error()));
        return;
    }
    m_data->userToken = std::move(parsed).value();
    finishStage(AccountTaskState::STATE_WORKING);
}

void AccountTask::startXboxAuth(const QString& party)
{
    const QJsonObject properties{
        {u"SandboxId"_s, u"RETAIL"_s},
        {u"UserTokens"_s, QJsonArray{m_data->userToken.token}},
    };
    const QJsonObject payload{
        {u"Properties"_s, properties},
        {u"RelyingParty"_s, party},
        {u"TokenType"_s, u"JWT"_s},
    };
    QNetworkRequest request(
        QUrl(u"https://xsts.auth.xboxlive.com/xsts/authorize"_s));
    request.setHeader(QNetworkRequest::ContentTypeHeader,
                      u"application/json"_s);
    request.setRawHeader("Accept", "application/json");
    qCDebug(lcAuth) << "Getting authorization token for " << party;
    sendPost(request, QJsonDocument(payload).toJson(QJsonDocument::Compact));
}

bool AccountTask::handleXboxStsError(QNetworkReply::NetworkError error,
                                     const QByteArray& data,
                                     const QString& kind)
{
    if (error != QNetworkReply::AuthenticationRequiredError)
    {
        return false;
    }

    QJsonParseError json_error;
    const QJsonDocument doc = QJsonDocument::fromJson(data, &json_error);
    if (json_error.error)
    {
        qCWarning(lcAuth) << "Cannot parse error XSTS response as JSON: "
                          << json_error.errorString();
        finishStage(
            AccountTaskState::STATE_FAILED_SOFT,
            tr("Cannot parse %1 authorization error response as JSON: %2")
                .arg(kind, json_error.errorString()));
        return true;
    }

    int64_t error_code = -1;
    if (!Parsers::getNumber(doc.object().value("XErr"_L1), error_code))
    {
        finishStage(AccountTaskState::STATE_FAILED_SOFT,
                    tr("XErr element is missing from %1 authorization "
                       "error response.")
                        .arg(kind));
        return true;
    }

    switch (error_code)
    {
        case 2148916233:
            finishStage(
                AccountTaskState::STATE_FAILED_SOFT,
                tr("This Microsoft account does not have an Xbox Live "
                   "profile. Buy the game at %1 first.")
                    .arg(u"https://www.minecraft.net/en-us/store/"
                         "minecraft-java-edition"_s));
            return true;
        case 2148916235:
            finishStage(AccountTaskState::STATE_FAILED_SOFT,
                        tr("Xbox Live is not available in your country. "
                           "You've been blocked."));
            return true;
        case 2148916238:
            finishStage(
                AccountTaskState::STATE_FAILED_SOFT,
                tr("This Microsoft account is underaged and is not linked "
                   "to a family.\n\nPlease set up your account according "
                   "to %1.")
                    .arg(u"https://help.minecraft.net/hc/en-us/"
                         "articles/4403181904525"_s));
            return true;
        default:
            finishStage(AccountTaskState::STATE_FAILED_SOFT,
                        tr("XSTS authentication ended with unrecognized "
                           "error(s):\n\n%1")
                            .arg(error_code));
            return true;
    }
}

void AccountTask::handleXboxAuth(QNetworkReply::NetworkError error,
                                 const QByteArray& data,
                                 const QString& errorstring, Token& target,
                                 const QString& kind)
{
    if (error != QNetworkReply::NoError)
    {
        qCWarning(lcAuth) << "Reply error:" << error;
        if (Net::isApplicationError(error))
        {
            if (!handleXboxStsError(error, data, kind))
            {
                finishStage(
                    AccountTaskState::STATE_FAILED_SOFT,
                    tr("Failed to get authorization for %1 services. Error %2.")
                        .arg(kind, QString::number(error)));
            }
        }
        else
        {
            finishStage(AccountTaskState::STATE_OFFLINE,
                        tr("Failed to get authorization for %1 services: %2")
                            .arg(kind, errorstring));
        }
        return;
    }

    auto parsed = Parsers::parseXTokenResponse(data, kind);
    if (!parsed)
    {
        qCWarning(lcAuth) << parsed.error();
        finishStage(AccountTaskState::STATE_FAILED_SOFT,
                    tr("Could not parse authorization response for access to "
                       "%1 services: %2")
                        .arg(kind, parsed.error()));
        return;
    }
    Token token = std::move(parsed).value();
    if (token.extra[u"uhs"_s] != m_data->userToken.extra[u"uhs"_s])
    {
        finishStage(AccountTaskState::STATE_FAILED_SOFT,
                    tr("Server has changed %1 authorization user hash in the "
                       "reply. Something is wrong.")
                        .arg(kind));
        return;
    }
    target = token;
    finishStage(AccountTaskState::STATE_WORKING);
}

void AccountTask::startLauncherLogin()
{
    const QString uhs = m_data->mojangservicesToken.extra[u"uhs"_s].toString();
    const QJsonObject payload{
        {u"xtoken"_s,
         u"XBL3.0 x=%1;%2"_s.arg(uhs, m_data->mojangservicesToken.token)},
        {u"platform"_s, u"PC_LAUNCHER"_s},
    };
    QNetworkRequest request(
        QUrl(u"https://api.minecraftservices.com/launcher/login"_s));
    request.setHeader(QNetworkRequest::ContentTypeHeader,
                      u"application/json"_s);
    request.setRawHeader("Accept", "application/json");
    qCDebug(lcAuth) << "Getting Minecraft access token...";
    sendPost(request, QJsonDocument(payload).toJson(QJsonDocument::Compact));
}

void AccountTask::handleLauncherLogin(QNetworkReply::NetworkError error,
                                      const QByteArray& data,
                                      const QString& errorstring)
{
    if (error != QNetworkReply::NoError)
    {
        qCWarning(lcAuth) << "Reply error:" << error;
        finishStage(
            errorStateFor(error),
            tr("Failed to get Minecraft access token: %1").arg(errorstring));
        return;
    }

    auto parsed = Parsers::parseMojangResponse(data);
    if (!parsed)
    {
        qCWarning(lcAuth) << parsed.error();
        finishStage(AccountTaskState::STATE_FAILED_SOFT,
                    tr("Failed to parse the Minecraft access token response: %1")
                        .arg(parsed.error()));
        return;
    }
    m_data->yggdrasilToken = std::move(parsed).value();
    finishStage(AccountTaskState::STATE_WORKING);
}

void AccountTask::startEntitlements()
{
    const QString request_id =
        QUuid::createUuid().toString(QUuid::WithoutBraces);
    QNetworkRequest request(QUrl(
        u"https://api.minecraftservices.com/entitlements/license?requestId="_s +
        request_id));
    request.setHeader(QNetworkRequest::ContentTypeHeader,
                      u"application/json"_s);
    request.setRawHeader("Accept", "application/json");
    request.setRawHeader(
        "Authorization",
        u"Bearer %1"_s.arg(m_data->yggdrasilToken.token).toUtf8());
    qCDebug(lcAuth) << "Getting entitlements...";
    sendGet(request);
}

void AccountTask::handleEntitlements(QNetworkReply::NetworkError error,
                                     const QByteArray& data,
                                     const QString& errorstring)
{
    // Preserve prior entitlement state on error instead of overwriting with
    // "doesn't own the game".
    if (error != QNetworkReply::NoError)
    {
        qCWarning(lcAuth) << "Error getting entitlements:" << error
                          << errorstring;
        finishStage(AccountTaskState::STATE_WORKING);
        return;
    }

    if (auto parsed = Parsers::parseMinecraftEntitlements(data); parsed)
    {
        m_data->minecraftEntitlement = std::move(parsed).value();
        finishStage(AccountTaskState::STATE_WORKING);
    }
    else
    {
        qCWarning(lcAuth) << parsed.error();
        finishStage(AccountTaskState::STATE_WORKING);
    }
}

void AccountTask::startMinecraftProfile()
{
    QNetworkRequest request(
        QUrl(u"https://api.minecraftservices.com/minecraft/profile"_s));
    request.setHeader(QNetworkRequest::ContentTypeHeader,
                      u"application/json"_s);
    request.setRawHeader(
        "Authorization",
        u"Bearer %1"_s.arg(m_data->yggdrasilToken.token).toUtf8());
    sendGet(request);
}

void AccountTask::startMojangProfile()
{
    if (m_data->minecraftProfile.id.isEmpty())
    {
        finishStage(AccountTaskState::STATE_FAILED_HARD,
                    tr("A UUID is required to get the profile."));
        return;
    }
    const QUrl url(m_data->authlibInjectorApiLocation +
                   u"/sessionserver/session/minecraft/profile/"_s +
                   m_data->minecraftProfile.id);
    sendGet(QNetworkRequest(url));
}

void AccountTask::handleMinecraftProfile(QNetworkReply::NetworkError error,
                                         const QByteArray& data, int httpstatus,
                                         const QString& errorstring,
                                         bool mojang)
{
    if (error == QNetworkReply::ContentNotFoundError)
    {
        // Succeed even without a Minecraft profile (valid account state).
        m_data->minecraftProfile = MinecraftProfile();
        finishStage(AccountTaskState::STATE_SUCCEEDED);
        return;
    }
    if (error != QNetworkReply::NoError)
    {
        qCWarning(lcAuth) << "Error getting profile:";
        qCWarning(lcAuth) << " HTTP Status:        " << httpstatus;
        qCWarning(lcAuth) << " Internal error no.: " << error;
        qCWarning(lcAuth) << " Error string:       " << errorstring;
        qCWarning(lcAuth) << " Response:";
        qCWarning(lcAuth) << QString::fromUtf8(data);
        finishStage(errorStateFor(error),
                    tr("Minecraft Java profile acquisition failed: %1")
                        .arg(errorstring));
        return;
    }

    auto parsed = mojang ? Parsers::parseMinecraftProfileMojang(data)
                         : Parsers::parseMinecraftProfile(data);
    if (!parsed)
    {
        qCWarning(lcAuth) << parsed.error();
        m_data->minecraftProfile = MinecraftProfile();
        finishStage(AccountTaskState::STATE_FAILED_SOFT,
                    tr("Minecraft Java profile response could not be parsed: %1")
                        .arg(parsed.error()));
        return;
    }
    m_data->minecraftProfile = std::move(parsed).value();

    finishStage(AccountTaskState::STATE_WORKING);
}

void AccountTask::startAuthlibDiscover()
{
    QString base = m_data->authlibInjectorBaseUrl.trimmed();
    QUrl url(base);
    if (url.scheme() != "http"_L1 && url.scheme() != "https"_L1)
    {
        qsizetype separator_index = base.indexOf(u'/');
        for (const QChar separator : {u'?', u'#'})
        {
            const qsizetype index = base.indexOf(separator);
            if (index != -1 &&
                (separator_index == -1 || index < separator_index))
            {
                separator_index = index;
            }
        }
        const QString host_part =
            separator_index == -1 ? base : base.left(separator_index);
        const QString suffix =
            separator_index == -1 ? QString() : base.mid(separator_index);
        QHostAddress literal;
        if (literal.setAddress(host_part) &&
            literal.protocol() == QAbstractSocket::IPv6Protocol)
        {
            base = u'[' + host_part + u']' + suffix;
        }
        url = QUrl(u"https://"_s + base);
    }
    if (!url.isValid() || url.host().isEmpty())
    {
        finishStage(AccountTaskState::STATE_FAILED_HARD,
                    tr("Invalid authlib injector API URL"));
        return;
    }

    m_data->authlibInjectorApiLocation = stripTrailingSlashes(url.toString());
    qCDebug(lcAuth) << "Fetching authlib injector API URL:" << url;
    sendGet(QNetworkRequest(url));
}

void AccountTask::handleAuthlibDiscover(
    const QList<QNetworkReply::RawHeaderPair>& headers,
    const QUrl& effectiveurl)
{
    for (const auto& header : headers)
    {
        if (header.first.compare("x-authlib-injector-api-location",
                                 Qt::CaseInsensitive) != 0)
        {
            continue;
        }
        const QString value = QString::fromUtf8(header.second).trimmed();
        const QUrl header_url(value);
        const QUrl resolved =
            header_url.isValid() ? effectiveurl.resolved(header_url) : QUrl();
        if (!resolved.isValid() ||
            (resolved.scheme() != "http"_L1 &&
             resolved.scheme() != "https"_L1) ||
            resolved.host().isEmpty())
        {
            qCDebug(lcAuth)
                << "Invalid Authlib Injector API URL specified by server:"
                << value;
            finishStage(AccountTaskState::STATE_FAILED_HARD,
                        tr("Invalid authlib injector API URL"));
            return;
        }
        m_data->authlibInjectorApiLocation =
            stripTrailingSlashes(resolved.toString());
        qCDebug(lcAuth) << "Authlib injector API URL:"
                        << m_data->authlibInjectorApiLocation;
        finishStage(AccountTaskState::STATE_WORKING);
        return;
    }

    qCDebug(lcAuth) << "Authlib injector API URL not found, using base URL";
    finishStage(AccountTaskState::STATE_WORKING);
}

void AccountTask::startYggdrasilAuth()
{
    QJsonObject payload;
    QUrl endpoint;
    if (!m_password.isEmpty())
    {
        payload.insert(
            u"agent"_s,
            QJsonObject{{u"name"_s, u"Minecraft"_s}, {u"version"_s, 1}});
        payload.insert(u"username"_s, m_data->userName());
        payload.insert(u"password"_s, m_password);
        payload.insert(u"requestUser"_s, false);
        m_data->generateClientTokenIfMissing();
        payload.insert(u"clientToken"_s, m_data->clientToken());
        endpoint = QUrl(m_data->authlibInjectorApiLocation +
                        u"/authserver/authenticate"_s);
    }
    else
    {
        payload.insert(u"clientToken"_s, m_data->clientToken());
        payload.insert(u"accessToken"_s, m_data->accessToken());
        payload.insert(u"requestUser"_s, false);
        endpoint =
            QUrl(m_data->authlibInjectorApiLocation + u"/authserver/refresh"_s);
    }

    QNetworkRequest request(endpoint);
    request.setHeader(QNetworkRequest::ContentTypeHeader,
                      u"application/json"_s);
    sendPost(request, QJsonDocument(payload).toJson());
}

void AccountTask::failYggdrasilOffline(const QString& message)
{
    if (m_data->authlibInjectorBaseUrl.isEmpty())
    {
        finishStage(AccountTaskState::STATE_OFFLINE,
                    tr("User authentication ended with a network error. "
                       "Did you specify a URL?"));
        return;
    }
    finishStage(
        AccountTaskState::STATE_OFFLINE,
        message.isEmpty()
            ? tr("%1 user authentication ended with a network error")
                  .arg(m_data->authlibInjectorBaseUrl)
            : message);
}

void AccountTask::handleYggdrasil(QNetworkReply::NetworkError error,
                                  const QByteArray& data, int httpstatus,
                                  const QString& errorstring)
{
    switch (error)
    {
        case QNetworkReply::NoError:
        case QNetworkReply::ContentAccessDenied:
        case QNetworkReply::ContentOperationNotPermittedError:
            break;
        case QNetworkReply::TimeoutError:
            failYggdrasilOffline(tr("Authentication operation timed out."));
            return;
        case QNetworkReply::OperationCanceledError:
            failYggdrasilOffline(tr("Authentication operation cancelled."));
            return;
        case QNetworkReply::SslHandshakeFailedError:
            failYggdrasilOffline(
                tr("SSL handshake failed.\nThere might be a few causes for "
                   "it:\n"
                   "- You use Windows and need to update your root "
                   "certificates; please install any outstanding updates.\n"
                   "- Some device on your network is interfering with SSL "
                   "traffic. In that case, you have bigger worries than "
                   "Minecraft not starting.\n"
                   "- Possibly something else. Check the log file for "
                   "details."));
            return;
        case QNetworkReply::ContentGoneError:
            finishStage(
                AccountTaskState::STATE_FAILED_GONE,
                tr("The account no longer exists on the authentication "
                   "server."));
            return;
        default:
            failYggdrasilOffline(
                tr("Authentication operation failed due to a network "
                   "error: %1 (%2)")
                    .arg(errorstring)
                    .arg(error));
            return;
    }

    QJsonParseError json_error;
    const QJsonDocument doc = QJsonDocument::fromJson(data, &json_error);

    if (httpstatus == 200)
    {
        if (json_error.error != QJsonParseError::NoError && !data.isEmpty())
        {
            qCCritical(lcAuth) << data;
            failYggdrasilOffline(
                tr("Failed to parse authentication server JSON response: "
                   "%1 at offset %2.")
                    .arg(json_error.errorString())
                    .arg(json_error.offset));
            return;
        }

        const QJsonObject response = doc.object();
        const QString client_token = response.value("clientToken"_L1).toString();
        if (client_token.isEmpty())
        {
            finishStage(AccountTaskState::STATE_FAILED_HARD,
                        tr("Authentication server didn't send a client token."));
            return;
        }
        if (m_data->clientToken().isEmpty())
        {
            m_data->setClientToken(client_token);
        }
        else if (client_token != m_data->clientToken())
        {
            finishStage(
                AccountTaskState::STATE_FAILED_HARD,
                tr("Authentication server attempted to change the client "
                   "token. This isn't supported."));
            return;
        }

        const QString access_token = response.value("accessToken"_L1).toString();
        if (access_token.isEmpty())
        {
            finishStage(
                AccountTaskState::STATE_FAILED_HARD,
                tr("Authentication server didn't send an access token."));
            return;
        }
        m_data->yggdrasilToken.token = access_token;
        m_data->yggdrasilToken.validity = Validity::Certain;
        m_data->yggdrasilToken.issueInstant = QDateTime::currentDateTimeUtc();

        const auto profile = response.value("selectedProfile"_L1);
        if (!profile.isObject())
        {
            finishStage(
                AccountTaskState::STATE_FAILED_HARD,
                tr("Authentication server didn't send a selected profile."));
            return;
        }
        const QJsonObject profile_object = profile.toObject();
        if (const auto name_val = profile_object.value("name"_L1);
            name_val.isString())
        {
            m_data->minecraftProfile.name = name_val.toString();
        }
        if (const auto id_val = profile_object.value("id"_L1);
            id_val.isString())
        {
            m_data->minecraftProfile.id = id_val.toString();
        }
        if (m_data->minecraftProfile.id.isEmpty())
        {
            finishStage(
                AccountTaskState::STATE_FAILED_HARD,
                tr("Authentication server didn't send a UUID in selected "
                   "profile."));
            return;
        }

        finishStage(AccountTaskState::STATE_WORKING);
        return;
    }

    if (json_error.error == QJsonParseError::NoError)
    {
        const QJsonObject response = doc.object();
        const QJsonValue error_value = response.value("error"_L1);
        const QJsonValue error_message = response.value("errorMessage"_L1);
        if (error_value.isString() && error_message.isString())
        {
            finishStage(AccountTaskState::STATE_FAILED_HARD,
                        error_message.toString());
        }
        else
        {
            finishStage(AccountTaskState::STATE_FAILED_HARD,
                        tr("An unknown Yggdrasil error occurred."));
        }
        return;
    }

    failYggdrasilOffline(
        tr("An unknown error occurred when trying to communicate "
           "with the authentication server: %1")
            .arg(errorstring));
}

void AccountTask::startGetSkin()
{
    if (m_data->minecraftProfile.skin.url.isEmpty())
    {
        finishStage(AccountTaskState::STATE_WORKING);
        return;
    }
    sendGet(QNetworkRequest(QUrl(m_data->minecraftProfile.skin.url)));
}

void AccountTask::handleGetSkin(QNetworkReply::NetworkError error,
                                const QByteArray& data)
{
    if (error == QNetworkReply::NoError)
    {
        m_data->minecraftProfile.skin.data = data;
    }
    finishStage(AccountTaskState::STATE_WORKING);
}

#include "moc_AccountTask.cpp"
