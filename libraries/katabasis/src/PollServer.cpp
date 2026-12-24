#include <algorithm>

#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QScopedPointer>

#include "katabasis/PollServer.h"
#include "JsonResponse.h"

namespace {
QMap<QString, QString> toVerificationParams(const QVariantMap &map)
{
    QMap<QString, QString> params;
    for (QVariantMap::const_iterator i = map.constBegin();
         i != map.constEnd(); ++i)
    {
        params[i.key()] = i.value().toString();
    }
    return params;
}
}

namespace Katabasis {

PollServer::PollServer(QNetworkAccessManager *manager, const QNetworkRequest &request, const QByteArray &payload, int expiresIn, QObject *parent)
    : QObject(parent)
    , manager_(manager)
    , request_(request)
    , payload_(payload)
    , expiresIn_(std::clamp(expiresIn, 1, 86400))
{
    expirationTimer.setTimerType(Qt::VeryCoarseTimer);
    expirationTimer.setInterval(expiresIn_ * 1000);
    expirationTimer.setSingleShot(true);
    connect(&expirationTimer, &QTimer::timeout, this, &PollServer::onExpiration);
    expirationTimer.start();

    pollTimer.setTimerType(Qt::VeryCoarseTimer);
    pollTimer.setInterval(5 * 1000);
    pollTimer.setSingleShot(true);
    connect(&pollTimer, &QTimer::timeout, this, &PollServer::onPollTimeout);
}

PollServer::~PollServer()
{
    stop();
}

void PollServer::stop()
{
    expired_ = true;
    expirationTimer.stop();
    pollTimer.stop();
    abortActiveReply();
}

void PollServer::abortActiveReply()
{
    if (activeReply_) {
        activeReply_->disconnect(this);
        activeReply_->abort();
        activeReply_->deleteLater();
        activeReply_.clear();
    }
}

int PollServer::interval() const
{
    return pollTimer.interval() / 1000;
}

void PollServer::setInterval(int interval)
{
    pollTimer.setInterval(std::clamp(interval, 1, 300) * 1000);
}

void PollServer::startPolling()
{
    if (expirationTimer.isActive()) {
        pollTimer.start();
    }
}

void PollServer::onPollTimeout()
{
    if (expired_ || !expirationTimer.isActive()) {
        return;
    }
    qDebug() << "PollServer::onPollTimeout: retrying";
    abortActiveReply();
    QNetworkReply *reply = manager_->post(request_, payload_);
    activeReply_ = reply;
    connect(reply, &QNetworkReply::finished, this, &PollServer::onReplyFinished, Qt::QueuedConnection);
}

void PollServer::onExpiration()
{
    if (expired_) {
        return;
    }
    stop();
    emit expired();
}

void PollServer::onReplyFinished()
{
    QNetworkReply *reply = qobject_cast<QNetworkReply *>(sender());

    if (!reply) {
        qDebug() << "PollServer::onReplyFinished: reply is null";
        return;
    }
    QScopedPointer<QNetworkReply, QScopedPointerDeleteLater> replyGuard(reply);
    if (reply == activeReply_) {
        activeReply_.clear();
    }
    if (expired_ || !expirationTimer.isActive()) {
        return;
    }

    QByteArray replyData = reply->readAll();
    QMap<QString, QString> params = toVerificationParams(parseJsonResponse(replyData));

    // Dump replyData
    // SENSITIVE DATA in RelWithDebInfo or Debug builds
    // qDebug() << "PollServer::onReplyFinished: replyData\n";
    // qDebug() << QString( replyData );

    if (reply->error() == QNetworkReply::TimeoutError ||
        reply->error() == QNetworkReply::OperationCanceledError) {
        // rfc8628#section-3.2
        // "On encountering a connection timeout, clients MUST unilaterally
        // reduce their polling frequency before retrying.  The use of an
        // exponential backoff algorithm to achieve this, such as doubling the
        // polling interval on each such connection timeout, is RECOMMENDED."
        setInterval(interval() * 2);
        pollTimer.start();
    }
    else {
        QString error = params.value("error");
        if (error == "slow_down") {
            // rfc8628#section-3.2
            // "A variant of 'authorization_pending', the authorization request is
            // still pending and polling should continue, but the interval MUST
            // be increased by 5 seconds for this and all subsequent requests."
            setInterval(interval() + 5);
            pollTimer.start();
        }
        else if (error == "authorization_pending") {
            // keep trying - rfc8628#section-3.2
            // "The authorization request is still pending as the end user hasn't
            // yet completed the user-interaction steps (Section 3.3)."
            pollTimer.start();
        }
        else {
            stop();
            // let DeviceFlow handle the terminal response
            emit verificationReceived(params);
        }
    }
}

}
