#include "MinecraftProfileStep.h"
#include "Logging.h"

#include <QNetworkRequest>
#include <QUrl>
#include <QDebug>
#include <utility>

#include "minecraft/auth/AccountData.h"
#include "minecraft/auth/AuthRequest.h"
#include "minecraft/auth/Parsers.h"
#include "net/NetUtils.h"

using namespace Qt::StringLiterals;

MinecraftProfileStep::MinecraftProfileStep(AccountDataPtr data)
    : AuthStep(std::move(data))
{
}

MinecraftProfileStep::~MinecraftProfileStep() noexcept = default;

QString MinecraftProfileStep::describe()
{
    return tr("Fetching the Minecraft profile.");
}

void MinecraftProfileStep::perform()
{
    auto url = QUrl(u"https://api.minecraftservices.com/minecraft/profile"_s);
    QNetworkRequest request = QNetworkRequest(url);
    request.setHeader(QNetworkRequest::ContentTypeHeader, u"application/json"_s);
    request.setRawHeader(
        "Authorization",
        u"Bearer %1"_s.arg(m_data->yggdrasilToken.token).toUtf8());

    AuthRequest* requestor = new AuthRequest(this);
    connect(requestor, &AuthRequest::finished, this,
            &MinecraftProfileStep::onRequestDone);
    requestor->get(request);
}

void MinecraftProfileStep::onRequestDone(
    QNetworkReply::NetworkError error, QByteArray data,
    QList<QNetworkReply::RawHeaderPair> /*headers*/
)
{
    auto requestor = qobject_cast<AuthRequest*>(QObject::sender());
    requestor->deleteLater();

#ifndef NDEBUG
    qCDebug(lcAuth) << data;
#endif
    if (error == QNetworkReply::ContentNotFoundError)
    {
        // NOTE: Succeed even if we do not have a profile. This is a valid
        // account state.
        m_data->minecraftProfile = MinecraftProfile();
        Q_EMIT finished(AccountTaskState::STATE_SUCCEEDED,
                      tr("Account has no Minecraft profile."));
        return;
    }
    if (error != QNetworkReply::NoError)
    {
        qCWarning(lcAuth) << "Error getting profile:";
        qCWarning(lcAuth) << " HTTP Status:        " << requestor->httpStatus_;
        qCWarning(lcAuth) << " Internal error no.: " << error;
        qCWarning(lcAuth) << " Error string:       " << requestor->errorString_;

        qCWarning(lcAuth) << " Response:";
        qCWarning(lcAuth) << QString::fromUtf8(data);

        if (Net::isApplicationError(error))
        {
            Q_EMIT finished(AccountTaskState::STATE_FAILED_SOFT,
                          tr("Minecraft Java profile acquisition failed: %1")
                              .arg(requestor->errorString_));
        }
        else
        {
            Q_EMIT finished(AccountTaskState::STATE_OFFLINE,
                          tr("Minecraft Java profile acquisition failed: %1")
                              .arg(requestor->errorString_));
        }
        return;
    }
    if (!Parsers::parseMinecraftProfile(data, m_data->minecraftProfile))
    {
        m_data->minecraftProfile = MinecraftProfile();
        Q_EMIT finished(
            AccountTaskState::STATE_FAILED_SOFT,
            tr("Minecraft Java profile response could not be parsed"));
        return;
    }

    Q_EMIT finished(AccountTaskState::STATE_WORKING,
                  tr("Minecraft Java profile acquisition succeeded."));
}

#include "moc_MinecraftProfileStep.cpp"
