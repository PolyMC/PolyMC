#include "LauncherLoginStep.h"
#include "Logging.h"

#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkRequest>
#include <QUrl>
#include <QDebug>
#include <utility>

#include "minecraft/auth/AuthRequest.h"
#include "minecraft/auth/Parsers.h"
#include "minecraft/auth/AccountTask.h"
#include "net/NetUtils.h"

LauncherLoginStep::LauncherLoginStep(AccountDataPtr data)
    : AuthStep(std::move(data))
{
}

LauncherLoginStep::~LauncherLoginStep() noexcept = default;

QString LauncherLoginStep::describe()
{
    return tr("Accessing Mojang services.");
}

void LauncherLoginStep::perform()
{
    auto requestURL = "https://api.minecraftservices.com/launcher/login";
    auto uhs = m_data->mojangservicesToken.extra["uhs"].toString();
    auto xToken = m_data->mojangservicesToken.token;

    QJsonObject payload{
        {"xtoken", QStringLiteral("XBL3.0 x=%1;%2").arg(uhs, xToken)},
        {"platform", QStringLiteral("PC_LAUNCHER")},
    };
    auto requestBody = QJsonDocument(payload).toJson(QJsonDocument::Compact);

    QNetworkRequest request = QNetworkRequest(QUrl(requestURL));
    request.setHeader(QNetworkRequest::ContentTypeHeader, "application/json");
    request.setRawHeader("Accept", "application/json");
    AuthRequest* requestor = new AuthRequest(this);
    connect(requestor, &AuthRequest::finished, this,
            &LauncherLoginStep::onRequestDone);
    requestor->post(request, requestBody);
    qCDebug(lcAuth) << "Getting Minecraft access token...";
}

void LauncherLoginStep::onRequestDone(
    QNetworkReply::NetworkError error, QByteArray data,
    QList<QNetworkReply::RawHeaderPair> /*headers*/
)
{
    auto requestor = qobject_cast<AuthRequest*>(QObject::sender());
    requestor->deleteLater();

#ifndef NDEBUG
    qCDebug(lcAuth) << data;
#endif
    if (error != QNetworkReply::NoError)
    {
        qCWarning(lcAuth) << "Reply error:" << error;
#ifndef NDEBUG
        qCDebug(lcAuth) << data;
#endif
        if (Net::isApplicationError(error))
        {
            Q_EMIT finished(AccountTaskState::STATE_FAILED_SOFT,
                          tr("Failed to get Minecraft access token: %1")
                              .arg(requestor->errorString_));
        }
        else
        {
            Q_EMIT finished(AccountTaskState::STATE_OFFLINE,
                          tr("Failed to get Minecraft access token: %1")
                              .arg(requestor->errorString_));
        }
        return;
    }

    if (!Parsers::parseMojangResponse(data, m_data->yggdrasilToken))
    {
        qCWarning(lcAuth) << "Could not parse login_with_xbox response...";
#ifndef NDEBUG
        qCDebug(lcAuth) << data;
#endif
        Q_EMIT finished(
            AccountTaskState::STATE_FAILED_SOFT,
            tr("Failed to parse the Minecraft access token response."));
        return;
    }
    Q_EMIT finished(AccountTaskState::STATE_WORKING, tr(""));
}

#include "moc_LauncherLoginStep.cpp"
