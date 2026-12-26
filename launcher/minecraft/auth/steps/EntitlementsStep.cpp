#include "EntitlementsStep.h"
#include "Logging.h"

#include <QNetworkRequest>
#include <QUuid>
#include <QDebug>
#include <utility>

#include "minecraft/auth/AuthRequest.h"
#include "minecraft/auth/Parsers.h"

using namespace Qt::StringLiterals;

EntitlementsStep::EntitlementsStep(AccountDataPtr data)
    : AuthStep(std::move(data))
{
}

EntitlementsStep::~EntitlementsStep() noexcept = default;

QString EntitlementsStep::describe()
{
    return tr("Determining game ownership.");
}

void EntitlementsStep::perform()
{
    m_entitlementsRequestId =
        QUuid::createUuid().toString(QUuid::WithoutBraces);
    const QString url =
        u"https://api.minecraftservices.com/entitlements/license?requestId="_s +
        m_entitlementsRequestId;
    QNetworkRequest request = QNetworkRequest(QUrl(url));
    request.setHeader(QNetworkRequest::ContentTypeHeader, u"application/json"_s);
    request.setRawHeader("Accept", "application/json");
    request.setRawHeader(
        "Authorization",
        u"Bearer %1"_s.arg(m_data->yggdrasilToken.token).toUtf8());
    AuthRequest* requestor = new AuthRequest(this);
    connect(requestor, &AuthRequest::finished, this,
            &EntitlementsStep::onRequestDone);
    requestor->get(request);
    qCDebug(lcAuth) << "Getting entitlements...";
}

void EntitlementsStep::onRequestDone(
    QNetworkReply::NetworkError error, QByteArray data,
    QList<QNetworkReply::RawHeaderPair> /*headers*/
)
{
    auto requestor = qobject_cast<AuthRequest*>(QObject::sender());
    requestor->deleteLater();

#ifndef NDEBUG
    qCDebug(lcAuth) << data;
#endif

    // An error response would be parsed as "doesn't own the game", so keep what
    // we knew before instead
    if (error != QNetworkReply::NoError)
    {
        qCWarning(lcAuth) << "Error getting entitlements:" << error
                   << requestor->errorString_;
        Q_EMIT finished(AccountTaskState::STATE_WORKING,
                      tr("Couldn't get entitlements"));
        return;
    }

    // TODO: check presence of same entitlementsRequestId?
    // TODO: validate JWTs?
    Parsers::parseMinecraftEntitlements(data, m_data->minecraftEntitlement);

    Q_EMIT finished(AccountTaskState::STATE_WORKING, tr("Got entitlements"));
}

#include "moc_EntitlementsStep.cpp"
