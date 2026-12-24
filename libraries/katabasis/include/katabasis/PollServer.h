#pragma once

#include <QByteArray>
#include <QMap>
#include <QNetworkRequest>
#include <QObject>
#include <QPointer>
#include <QString>
#include <QTimer>

class QNetworkAccessManager;
class QNetworkReply;

namespace Katabasis {

/// Poll an authorization server for token
class PollServer : public QObject
{
    Q_OBJECT

public:
    explicit PollServer(QNetworkAccessManager *manager, const QNetworkRequest &request, const QByteArray &payload, int expiresIn, QObject *parent = nullptr);
    ~PollServer() override;

    /// Seconds to wait between polling requests
    Q_PROPERTY(int interval READ interval WRITE setInterval)
    int interval() const;
    void setInterval(int interval);

signals:
    void verificationReceived(QMap<QString, QString>);
    void expired();

public slots:
    void startPolling();
    void stop();

protected slots:
    void onPollTimeout();
    void onExpiration();
    void onReplyFinished();

protected:
    void abortActiveReply();

    QNetworkAccessManager *manager_;
    const QNetworkRequest request_;
    const QByteArray payload_;
    const int expiresIn_;
    QTimer expirationTimer;
    QTimer pollTimer;
    QPointer<QNetworkReply> activeReply_;
    bool expired_ = false;
};

}
