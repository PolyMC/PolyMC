#include "XboxUserStep.h"
#include "Logging.h"

#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkRequest>
#include <QUrl>
#include <QDebug>
#include <utility>

#include "minecraft/auth/AuthRequest.h"
#include "minecraft/auth/Parsers.h"
#include "net/NetUtils.h"

XboxUserStep::XboxUserStep(AccountDataPtr data) : AuthStep(std::move(data))
{
}

XboxUserStep::~XboxUserStep() noexcept = default;

QString XboxUserStep::describe()
{
    return tr("Logging in as an Xbox user.");
}

void XboxUserStep::perform()
{
    QJsonObject properties{
        {"AuthMethod", QStringLiteral("RPS")},
        {"SiteName", QStringLiteral("user.auth.xboxlive.com")},
        {"RpsTicket", QStringLiteral("d=%1").arg(m_data->msaToken.token)},
    };
    QJsonObject payload{
        {"Properties", properties},
        {"RelyingParty", QStringLiteral("http://auth.xboxlive.com")},
        {"TokenType", QStringLiteral("JWT")},
    };
    auto xbox_auth_data = QJsonDocument(payload).toJson(QJsonDocument::Compact);

    QNetworkRequest request = QNetworkRequest(
        QUrl("https://user.auth.xboxlive.com/user/authenticate"));
    request.setHeader(QNetworkRequest::ContentTypeHeader, "application/json");
    request.setRawHeader("Accept", "application/json");
    auto* requestor = new AuthRequest(this);
    connect(requestor, &AuthRequest::finished, this,
            &XboxUserStep::onRequestDone);
    requestor->post(request, xbox_auth_data);
    qCDebug(lcAuth) << "First layer of XBox auth ... commencing.";
}

void XboxUserStep::onRequestDone(QNetworkReply::NetworkError error,
                                 QByteArray data,
                                 QList<QNetworkReply::RawHeaderPair> /*headers*/
)
{
    auto requestor = qobject_cast<AuthRequest*>(QObject::sender());
    requestor->deleteLater();

    if (error != QNetworkReply::NoError)
    {
        qCWarning(lcAuth) << "Reply error:" << error;
        if (Net::isApplicationError(error))
        {
            Q_EMIT finished(AccountTaskState::STATE_FAILED_SOFT,
                          tr("XBox user authentication failed: %1")
                              .arg(requestor->errorString_));
        }
        else
        {
            Q_EMIT finished(AccountTaskState::STATE_OFFLINE,
                          tr("XBox user authentication failed: %1")
                              .arg(requestor->errorString_));
        }
        return;
    }

    Token temp;
    if (!Parsers::parseXTokenResponse(data, temp, "UToken"))
    {
        qCWarning(lcAuth) << "Could not parse user authentication response...";
        Q_EMIT finished(
            AccountTaskState::STATE_FAILED_SOFT,
            tr("XBox user authentication response could not be understood."));
        return;
    }
    m_data->userToken = temp;
    Q_EMIT finished(AccountTaskState::STATE_WORKING, tr("Got Xbox user token"));
}

#include "moc_XboxUserStep.cpp"
