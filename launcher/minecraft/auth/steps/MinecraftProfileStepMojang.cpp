#include "MinecraftProfileStepMojang.h"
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

MinecraftProfileStepMojang::MinecraftProfileStepMojang(AccountDataPtr data)
    : AuthStep(std::move(data))
{
}

QString MinecraftProfileStepMojang::getBaseUrl()
{
    switch (m_data->type)
    {
        case AccountType::AuthlibInjector:
        {
            return m_data->authlibInjectorApiLocation + u"/sessionserver"_s;
        }
        // Silence warnings about unhandled enum values for values we know
        // shouldn't be handled.
        case AccountType::MSA:
        case AccountType::Offline:
            break;
    }
    return u""_s;
}

MinecraftProfileStepMojang::~MinecraftProfileStepMojang() noexcept = default;

QString MinecraftProfileStepMojang::describe()
{
    return tr("Fetching the Minecraft profile.");
}

void MinecraftProfileStepMojang::perform()
{
    if (m_data->minecraftProfile.id.isEmpty())
    {
        Q_EMIT finished(AccountTaskState::STATE_FAILED_HARD,
                      tr("A UUID is required to get the profile."));
        return;
    }

    // use session server instead of profile due to profile endpoint being
    // locked for locked Mojang accounts
    QUrl url(getBaseUrl() + u"/session/minecraft/profile/"_s +
             m_data->minecraftProfile.id);
    QNetworkRequest req = QNetworkRequest(url);
    AuthRequest* request = new AuthRequest(this);
    connect(request, &AuthRequest::finished, this,
            &MinecraftProfileStepMojang::onRequestDone);
    request->get(req);
}

void MinecraftProfileStepMojang::onRequestDone(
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
    if (!Parsers::parseMinecraftProfileMojang(data, m_data->minecraftProfile))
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

#include "moc_MinecraftProfileStepMojang.cpp"
