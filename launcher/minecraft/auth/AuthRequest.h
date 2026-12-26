#pragma once
#include <QByteArray>
#include <QList>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QObject>
#include <QPointer>
#include <QSslError>
#include <QString>
#include <QUrl>

/// Makes authentication requests.
class AuthRequest : public QObject
{
    Q_OBJECT

public:
    explicit AuthRequest(QObject* parent = nullptr);
    ~AuthRequest() override;

public Q_SLOTS:
    void get(const QNetworkRequest& req, int timeout = 60 * 1000);
    void post(const QNetworkRequest& req, const QByteArray& data,
              int timeout = 60 * 1000);
    void abort();

Q_SIGNALS:

    /// Emitted when a request has been completed or failed.
    void finished(QNetworkReply::NetworkError error, QByteArray data,
                  QList<QNetworkReply::RawHeaderPair> headers);

protected Q_SLOTS:

    /// Handle request finished.
    void onRequestFinished();

    /// Handle request error.
    void onRequestError(QNetworkReply::NetworkError error);

    /// Handle ssl errors.
    void onSslErrors(QList<QSslError> errors);

public:
    QUrl url() const
    {
        return url_;
    }

    QNetworkReply::NetworkError error_ = QNetworkReply::NoError;
    int httpStatus_ = 0;
    QString errorString_;

protected:
    QNetworkRequest prepareRequest(const QNetworkRequest& req, int timeout);
    void attachReply(QNetworkReply* reply);

    enum Status
    {
        Idle,
        Requesting
    };

    QPointer<QNetworkReply> reply_;
    Status status_ = Idle;
    QUrl url_;
};
