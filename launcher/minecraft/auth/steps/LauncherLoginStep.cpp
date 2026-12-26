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

using namespace Qt::StringLiterals;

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
    const QString request_url =
        u"https://api.minecraftservices.com/launcher/login"_s;
    const QString uhs = m_data->mojangservicesToken.extra[u"uhs"_s].toString();
    const QString x_token = m_data->mojangservicesToken.token;

    const QJsonObject payload{
        {u"xtoken"_s, QStringLiteral("XBL3.0 x=%1;%2").arg(uhs, x_token)},
        {u"platform"_s, QStringLiteral("PC_LAUNCHER")},
    };
    const QByteArray request_body =
        QJsonDocument(payload).toJson(QJsonDocument::Compact);

    QNetworkRequest request{QUrl(request_url)};
    request.setHeader(QNetworkRequest::ContentTypeHeader, u"application/json"_s);
    request.setRawHeader("Accept", "application/json");
    auto* requestor = new AuthRequest(this);
    connect(requestor, &AuthRequest::finished, this,
            &LauncherLoginStep::onRequestDone);
    requestor->post(request, request_body);
    qCDebug(lcAuth) << "Getting Minecraft access token...";
}

void LauncherLoginStep::onRequestDone(
    QNetworkReply::NetworkError error, QByteArray data,
    QList<QNetworkReply::RawHeaderPair> /*headers*/
)
{
    auto* requestor = qobject_cast<AuthRequest*>(QObject::sender());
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
