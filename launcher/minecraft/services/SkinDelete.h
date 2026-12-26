#pragma once

#include <QString>

#include "QObjectPtr.h"
#include "net/NetAction.h"

typedef shared_qobject_ptr<class SkinDelete> SkinDeletePtr;

class SkinDelete : public NetAction
{
    Q_OBJECT
    Q_DISABLE_COPY_MOVE(SkinDelete)

public:
    SkinDelete(QObject* parent, QString token);
    ~SkinDelete() override = default;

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
    QString m_token;
};
