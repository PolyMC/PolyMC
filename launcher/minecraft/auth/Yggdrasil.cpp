/* Copyright 2013-2021 MultiMC Contributors
 *
 * Licensed under the Apache License, Version 2.0 (the "License");
 * you may not use this file except in compliance with the License.
 * You may obtain a copy of the License at
 *
 *     http://www.apache.org/licenses/LICENSE-2.0
 *
 * Unless required by applicable law or agreed to in writing, software
 * distributed under the License is distributed on an "AS IS" BASIS,
 * WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
 * See the License for the specific language governing permissions and
 * limitations under the License.
 */

#include "Yggdrasil.h"
#include "Logging.h"
#include "AccountData.h"

#include <QObject>
#include <QString>
#include <QJsonObject>
#include <QJsonDocument>
#include <QJsonParseError>
#include <QJsonValue>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QByteArray>
#include <QDateTime>

#include <QDebug>
#include <utility>

#include "Application.h"

using namespace Qt::StringLiterals;

QString Yggdrasil::getBaseUrl() const
{
    switch (m_data->type)
    {
        case AccountType::AuthlibInjector:
        {
            return m_data->authlibInjectorApiLocation + u"/authserver"_s;
        }
        // Silence warnings about unhandled enum values for values we know
        // shouldn't be handled.
        case AccountType::MSA:
        case AccountType::Offline:
            break;
    }
    return u""_s;
}

Yggdrasil::Yggdrasil(AccountDataPtr data, QObject* parent)
    : AccountTask(std::move(data), parent)
{
    changeState(AccountTaskState::STATE_CREATED);
}

Yggdrasil::~Yggdrasil()
{
    if (m_netReply)
    {
        m_netReply->disconnect(this);
        m_netReply->abort();
        m_netReply->deleteLater();
        m_netReply = nullptr;
    }
}

void Yggdrasil::sendRequest(const QUrl& endpoint, const QByteArray& content)
{
    changeState(AccountTaskState::STATE_WORKING);

    QNetworkRequest network_request(endpoint);
    network_request.setTransferTimeout(timeout_max);
    network_request.setHeader(QNetworkRequest::ContentTypeHeader,
                              u"application/json"_s);
    m_netReply = APPLICATION->network()->post(network_request, content);
    connect(m_netReply.data(), &QNetworkReply::finished, this,
            &Yggdrasil::processReply);
    connect(m_netReply.data(), &QNetworkReply::sslErrors, this,
            &Yggdrasil::sslErrors);
}

void Yggdrasil::executeTask()
{
}

void Yggdrasil::refresh()
{
    start();
    /*
     * {
     *  "clientToken": "client identifier"
     *  "accessToken": "current access token to be refreshed"
     *  "selectedProfile":                      // specifying this causes errors
     *  {
     *   "id": "profile ID"
     *   "name": "profile name"
     *  }
     *  "requestUser": true/false               // request the user structure
     * }
     */
    QJsonObject request;
    request.insert(u"clientToken"_s, m_data->clientToken());
    request.insert(u"accessToken"_s, m_data->accessToken());
    /*
    {
        auto currentProfile = m_account->currentProfile();
        QJsonObject profile;
        profile.insert("id", currentProfile->id());
        profile.insert("name", currentProfile->name());
        request.insert("selectedProfile", profile);
    }
    */
    request.insert(u"requestUser"_s, false);
    const QJsonDocument doc(request);

    const QUrl request_url(getBaseUrl() + u"/refresh"_s);
    const QByteArray request_data = doc.toJson();

    sendRequest(request_url, request_data);
}

void Yggdrasil::login(const QString& password)
{
    start();
    /*
     * {
     *   "agent": {                              // optional
     *   "name": "Minecraft",                    // So far this is the only
     * encountered value "version": 1                            // This number
     * might be increased
     *                                           // by the vanilla client in the
     * future
     *   },
     *   "username": "mojang account name",      // Can be an email address or
     * player name for
     *                                           // unmigrated accounts
     *   "password": "mojang account password",
     *   "clientToken": "client identifier",     // optional
     *   "requestUser": true/false               // request the user structure
     * }
     */
    QJsonObject request;

    {
        QJsonObject agent;
        agent.insert(u"name"_s, QLatin1String("Minecraft"));
        agent.insert(u"version"_s, 1);
        request.insert(u"agent"_s, agent);
    }

    request.insert(u"username"_s, m_data->userName());
    request.insert(u"password"_s, password);
    request.insert(u"requestUser"_s, false);

    // If we already have a client token, give it to the server.
    // Otherwise, let the server give us one.

    m_data->generateClientTokenIfMissing();
    request.insert(u"clientToken"_s, m_data->clientToken());

    const QJsonDocument doc(request);

    const QUrl request_url(getBaseUrl() + u"/authenticate"_s);
    qCDebug(lcAuth) << "baseurl = " << getBaseUrl()
                    << "requrl = " << request_url;
    const QByteArray request_data = doc.toJson();

    sendRequest(request_url, request_data);
}

bool Yggdrasil::abort()
{
    if (m_netReply)
    {
        m_netReply->abort();
    }
    return true;
}

void Yggdrasil::sslErrors(QList<QSslError> errors)
{
    int index = 1;
    for (const auto& error : errors)
    {
        qCCritical(lcAuth) << "LOGIN SSL Error #" << index << " : "
                           << error.errorString();
        const auto certificate = error.certificate();
        qCCritical(lcAuth) << "Certificate in question:\n"
                           << certificate.toText();
        index++;
    }
}

void Yggdrasil::processResponse(const QJsonObject& response)
{
    // Read the response data. We need to get the client token, access token,
    // and the selected profile.
    qCDebug(lcAuth) << "Processing authentication response.";

    // qDebug() << response;
    // If we already have a client token, make sure the one the server gave us
    // matches our existing one.
    const QString client_token = response.value(u"clientToken"_s).toString(u""_s);
    if (client_token.isEmpty())
    {
        // Fail if the server gave us an empty client token
        changeState(AccountTaskState::STATE_FAILED_HARD,
                    tr("Authentication server didn't send a client token."));
        return;
    }
    if (m_data->clientToken().isEmpty())
    {
        m_data->setClientToken(client_token);
    }
    else if (client_token != m_data->clientToken())
    {
        changeState(AccountTaskState::STATE_FAILED_HARD,
                    tr("Authentication server attempted to change the client "
                       "token. This isn't supported."));
        return;
    }

    // Now, we set the access token.
    qCDebug(lcAuth) << "Getting access token.";
    const QString access_token = response.value(u"accessToken"_s).toString(u""_s);
    if (access_token.isEmpty())
    {
        // Fail if the server didn't give us an access token.
        changeState(AccountTaskState::STATE_FAILED_HARD,
                    tr("Authentication server didn't send an access token."));
        return;
    }
    // Set the access token.
    m_data->yggdrasilToken.token = access_token;
    m_data->yggdrasilToken.validity = Validity::Certain;
    m_data->yggdrasilToken.issueInstant = QDateTime::currentDateTimeUtc();

    // Get UUID here since we need it for later
    const auto profile = response.value(u"selectedProfile"_s);
    if (!profile.isObject())
    {
        changeState(
            AccountTaskState::STATE_FAILED_HARD,
            tr("Authentication server didn't send a selected profile."));
        return;
    }

    const auto profile_object = profile.toObject();
    for (auto it = profile_object.constBegin();
         it != profile_object.constEnd(); ++it)
    {
        if (it.key() == "name"_L1 && it.value().isString())
        {
            m_data->minecraftProfile.name = it->toString();
        }
        else if (it.key() == "id"_L1 && it.value().isString())
        {
            m_data->minecraftProfile.id = it->toString();
        }
    }

    if (m_data->minecraftProfile.id.isEmpty())
    {
        changeState(AccountTaskState::STATE_FAILED_HARD,
                    tr("Authentication server didn't send a UUID in selected "
                       "profile."));
        return;
    }

    // We've made it through the minefield of possible errors. Return true to
    // indicate that we've succeeded.
    qCDebug(lcAuth) << "Finished reading authentication response.";
    changeState(AccountTaskState::STATE_SUCCEEDED);
}

void Yggdrasil::processReply()
{
    QPointer<QNetworkReply> reply = m_netReply;
    m_netReply = nullptr;
    if (!reply)
    {
        return;
    }

    const auto error = reply->error();
    const QString error_string = reply->errorString();
    const QByteArray reply_data = reply->readAll();
    const int response_code =
        reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
    reply->disconnect(this);
    reply->deleteLater();

    changeState(AccountTaskState::STATE_WORKING);

    switch (error)
    {
        case QNetworkReply::NoError:
            break;
        case QNetworkReply::TimeoutError:
            changeState(AccountTaskState::STATE_FAILED_SOFT,
                        tr("Authentication operation timed out."));
            return;
        case QNetworkReply::OperationCanceledError:
            changeState(AccountTaskState::STATE_FAILED_SOFT,
                        tr("Authentication operation cancelled."));
            return;
        case QNetworkReply::SslHandshakeFailedError:
            changeState(
                AccountTaskState::STATE_FAILED_SOFT,
                tr("<b>SSL Handshake failed.</b><br/>There might be a few "
                   "causes for it:<br/>"
                   "<ul>"
                   "<li>You use Windows and need to update your root "
                   "certificates, please install any outstanding updates.</li>"
                   "<li>Some device on your network is interfering with SSL "
                   "traffic. In that case, "
                   "you have bigger worries than Minecraft not starting.</li>"
                   "<li>Possibly something else. Check the log file for "
                   "details</li>"
                   "</ul>"));
            return;
        // used for invalid credentials and similar errors. Fall through.
        case QNetworkReply::ContentAccessDenied:
        case QNetworkReply::ContentOperationNotPermittedError:
            break;
        case QNetworkReply::ContentGoneError:
        {
            changeState(AccountTaskState::STATE_FAILED_GONE,
                        tr("The Mojang account no longer exists. It may have "
                           "been migrated to a Microsoft account."));
            // Don't parse the response, processing the error would overwrite
            // the state we just set
            return;
        }
        default:
            changeState(AccountTaskState::STATE_FAILED_SOFT,
                        tr("Authentication operation failed due to a network "
                           "error: %1 (%2)")
                            .arg(error_string)
                            .arg(error));
            return;
    }

    // Try to parse the response regardless of the response code.
    // Sometimes the auth server will give more information and an error code.
    QJsonParseError json_error;
    const QJsonDocument doc = QJsonDocument::fromJson(reply_data, &json_error);

    if (response_code == 200)
    {
        // If the response code was 200, then there shouldn't be an error. Make
        // sure anyways. Also, sometimes an empty reply indicates success. If
        // there was no data received, pass an empty json object to the
        // processResponse function.
        if (json_error.error == QJsonParseError::NoError ||
            reply_data.isEmpty())
        {
            processResponse(doc.object());
            return;
        }
        else
        {
            changeState(AccountTaskState::STATE_FAILED_SOFT,
                        tr("Failed to parse authentication server response "
                           "JSON response: %1 at offset %2.")
                            .arg(json_error.errorString())
                            .arg(json_error.offset));
            qCCritical(lcAuth) << reply_data;
        }
        return;
    }

    // If the response code was not 200, then Yggdrasil may have given us
    // information about the error. If we can parse the response, then get
    // information from it. Otherwise just say there was an unknown error.
    if (json_error.error == QJsonParseError::NoError)
    {
        // We were able to parse the server's response. Woo!
        // Call processError. If a subclass has overridden it then they'll
        // handle their stuff there.
        qCDebug(lcAuth) << "The request failed, but the server gave us an error "
                           "message. Processing error.";
        processError(doc.object());
    }
    else
    {
        // The server didn't say anything regarding the error. Give the user an
        // unknown error.
        qCDebug(lcAuth) << "The request failed and the server gave no error "
                           "message. Unknown error.";
        changeState(AccountTaskState::STATE_FAILED_SOFT,
                    tr("An unknown error occurred when trying to communicate "
                       "with the authentication server: %1")
                        .arg(error_string));
    }
}

void Yggdrasil::processError(QJsonObject response)
{
    const QJsonValue error_value = response.value(u"error"_s);
    const QJsonValue error_message_value = response.value(u"errorMessage"_s);
    const QJsonValue cause_value = response.value(u"cause"_s);

    if (error_value.isString() && error_message_value.isString())
    {
        m_error = std::shared_ptr<Error>(
            new Error{error_value.toString(u""_s),
                      error_message_value.toString(u""_s),
                      cause_value.toString(u""_s)});
        changeState(AccountTaskState::STATE_FAILED_HARD,
                    m_error->m_errorMessageVerbose);
    }
    else
    {
        // Error is not in standard format. Don't set m_error and return unknown
        // error.
        changeState(AccountTaskState::STATE_FAILED_HARD,
                    tr("An unknown Yggdrasil error occurred."));
    }
}

#include "moc_Yggdrasil.cpp"
