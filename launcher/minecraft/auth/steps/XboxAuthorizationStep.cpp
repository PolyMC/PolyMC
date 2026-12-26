#include "XboxAuthorizationStep.h"
#include "Logging.h"

#include <QNetworkRequest>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonParseError>
#include <QUrl>
#include <QDebug>

#include <cstdint>
#include <utility>

#include "minecraft/auth/AuthRequest.h"
#include "minecraft/auth/Parsers.h"
#include "net/NetUtils.h"

using namespace Qt::StringLiterals;

XboxAuthorizationStep::XboxAuthorizationStep(AccountDataPtr data,
                                             Token* token,
                                             QString relyingParty,
                                             QString authorizationKind)
    : AuthStep(std::move(data)),
      m_token(token),
      m_relyingParty(relyingParty),
      m_authorizationKind(authorizationKind)
{
}

XboxAuthorizationStep::~XboxAuthorizationStep() noexcept = default;

QString XboxAuthorizationStep::describe()
{
    return tr("Getting authorization to access %1 services.")
        .arg(m_authorizationKind);
}

void XboxAuthorizationStep::perform()
{
    QJsonObject properties{
        {u"SandboxId"_s, QStringLiteral("RETAIL")},
        {u"UserTokens"_s, QJsonArray{m_data->userToken.token}},
    };
    QJsonObject payload{
        {u"Properties"_s, properties},
        {u"RelyingParty"_s, m_relyingParty},
        {u"TokenType"_s, QStringLiteral("JWT")},
    };
    auto xbox_auth_data = QJsonDocument(payload).toJson(QJsonDocument::Compact);
    // http://xboxlive.com
    QNetworkRequest request =
        QNetworkRequest(QUrl(u"https://xsts.auth.xboxlive.com/xsts/authorize"_s));
    request.setHeader(QNetworkRequest::ContentTypeHeader, u"application/json"_s);
    request.setRawHeader("Accept", "application/json");
    AuthRequest* requestor = new AuthRequest(this);
    connect(requestor, &AuthRequest::finished, this,
            &XboxAuthorizationStep::onRequestDone);
    requestor->post(request, xbox_auth_data);
    qCDebug(lcAuth) << "Getting authorization token for " << m_relyingParty;
}

void XboxAuthorizationStep::onRequestDone(
    QNetworkReply::NetworkError error, QByteArray data,
    QList<QNetworkReply::RawHeaderPair> headers)
{
    auto requestor = qobject_cast<AuthRequest*>(QObject::sender());
    requestor->deleteLater();

#ifndef NDEBUG
    qCDebug(lcAuth) << data;
#endif
    if (error != QNetworkReply::NoError)
    {
        qCWarning(lcAuth) << "Reply error:" << error;
        if (Net::isApplicationError(error))
        {
            // processSTSError() already reports the error when it knows about
            // it
            if (!processSTSError(error, data, headers))
            {
                Q_EMIT finished(
                    AccountTaskState::STATE_FAILED_SOFT,
                    tr("Failed to get authorization for %1 services. Error %2.")
                        .arg(m_authorizationKind, QString::number(error)));
            }
        }
        else
        {
            Q_EMIT finished(
                AccountTaskState::STATE_OFFLINE,
                tr("Failed to get authorization for %1 services: %2")
                    .arg(m_authorizationKind, requestor->errorString_));
        }
        return;
    }

    Token temp;
    if (!Parsers::parseXTokenResponse(data, temp, m_authorizationKind))
    {
        Q_EMIT finished(AccountTaskState::STATE_FAILED_SOFT,
                      tr("Could not parse authorization response for access to "
                         "%1 services.")
                          .arg(m_authorizationKind));
        return;
    }

    if (temp.extra[u"uhs"_s] != m_data->userToken.extra[u"uhs"_s])
    {
        Q_EMIT finished(AccountTaskState::STATE_FAILED_SOFT,
                      tr("Server has changed %1 authorization user hash in the "
                         "reply. Something is wrong.")
                          .arg(m_authorizationKind));
        return;
    }
    auto& token = *m_token;
    token = temp;

    Q_EMIT finished(AccountTaskState::STATE_WORKING,
                  tr("Got authorization to access %1").arg(m_relyingParty));
}

bool XboxAuthorizationStep::processSTSError(
    QNetworkReply::NetworkError error, QByteArray data,
    QList<QNetworkReply::RawHeaderPair> /*headers*/
)
{
    if (error == QNetworkReply::AuthenticationRequiredError)
    {
        QJsonParseError jsonError;
        QJsonDocument doc = QJsonDocument::fromJson(data, &jsonError);
        if (jsonError.error)
        {
            qCWarning(lcAuth) << "Cannot parse error XSTS response as JSON: "
                       << jsonError.errorString();
            Q_EMIT finished(
                AccountTaskState::STATE_FAILED_SOFT,
                tr("Cannot parse %1 authorization error response as JSON: %2")
                    .arg(m_authorizationKind, jsonError.errorString()));
            return true;
        }

        int64_t errorCode = -1;
        auto obj = doc.object();
        if (!Parsers::getNumber(obj.value(u"XErr"_s), errorCode))
        {
            Q_EMIT finished(AccountTaskState::STATE_FAILED_SOFT,
                          tr("XErr element is missing from %1 authorization "
                             "error response.")
                              .arg(m_authorizationKind));
            return true;
        }
        switch (errorCode)
        {
            case 2148916233:
            {
                Q_EMIT finished(
                    AccountTaskState::STATE_FAILED_SOFT,
                    tr("This Microsoft account does not have an XBox Live "
                       "profile. Buy the game on %1 first.")
                        .arg("<a "
                             "href=\"https://www.minecraft.net/en-us/store/"
                             "minecraft-java-edition\">minecraft.net</a>"));
                return true;
            }
            case 2148916235:
            {
                // NOTE: this is the Grulovia error
                Q_EMIT finished(AccountTaskState::STATE_FAILED_SOFT,
                              tr("XBox Live is not available in your country. "
                                 "You've been blocked."));
                return true;
            }
            case 2148916238:
            {
                Q_EMIT finished(
                    AccountTaskState::STATE_FAILED_SOFT,
                    tr("This Microsoft account is underaged and is not linked "
                       "to a family.\n\nPlease set up your account according "
                       "to %1.")
                        .arg(
                            "<a "
                            "href=\"https://help.minecraft.net/hc/en-us/"
                            "articles/4403181904525\">help.minecraft.net</a>"));
                return true;
            }
            default:
            {
                Q_EMIT finished(AccountTaskState::STATE_FAILED_SOFT,
                              tr("XSTS authentication ended with unrecognized "
                                 "error(s):\n\n%1")
                                  .arg(errorCode));
                return true;
            }
        }
    }
    return false;
}

#include "moc_XboxAuthorizationStep.cpp"
