
#include "GetSkinStep.h"

#include <QNetworkRequest>
#include <QUrl>
#include <utility>

#include "minecraft/auth/AuthRequest.h"

GetSkinStep::GetSkinStep(AccountDataPtr data) : AuthStep(std::move(data))
{
}

GetSkinStep::~GetSkinStep() noexcept = default;

QString GetSkinStep::describe()
{
    return tr("Getting skin.");
}

void GetSkinStep::perform()
{
    auto url = QUrl(m_data->minecraftProfile.skin.url);
    QNetworkRequest request = QNetworkRequest(url);
    AuthRequest* requestor = new AuthRequest(this);
    connect(requestor, &AuthRequest::finished, this,
            &GetSkinStep::onRequestDone);
    requestor->get(request);
}

void GetSkinStep::onRequestDone(QNetworkReply::NetworkError error,
                                QByteArray data,
                                QList<QNetworkReply::RawHeaderPair> /*headers*/
)
{
    auto requestor = qobject_cast<AuthRequest*>(QObject::sender());
    requestor->deleteLater();

    if (error == QNetworkReply::NoError)
    {
        m_data->minecraftProfile.skin.data = data;
    }
    Q_EMIT finished(AccountTaskState::STATE_WORKING, tr("Got skin"));
}

#include "moc_GetSkinStep.cpp"
