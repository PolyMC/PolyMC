#pragma once

#include <QString>

#include "net/NetAction.h"

class CapeChange : public NetAction
{
    Q_OBJECT
    Q_DISABLE_COPY_MOVE(CapeChange)

public:
    CapeChange(QObject* parent, QString token, QString cape);
    ~CapeChange() override = default;

protected:
    QString initialStatus() const override;
    bool usesUploadProgress() const override
    {
        return true;
    }
    void prepareRequest(QNetworkRequest& request) override;
    QNetworkReply* sendRequest(QNetworkAccessManager& network,
                               QNetworkRequest& request) override;

private:
    QString m_cape_id;
    QString m_token;
};
