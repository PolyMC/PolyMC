#pragma once

#include <QByteArray>
#include <QString>

#include "QObjectPtr.h"
#include "net/NetAction.h"

using SkinUploadPtr = unique_qobject_ptr<class SkinUpload>;

class SkinUpload : public NetAction
{
    Q_OBJECT
    Q_DISABLE_COPY_MOVE(SkinUpload)

public:
    enum Model
    {
        STEVE,
        ALEX
    };
    Q_ENUM(Model)

    SkinUpload(QObject* parent, QString token, QByteArray skin,
               Model model = STEVE);
    ~SkinUpload() override = default;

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
    Model m_model;
    QByteArray m_skin;
    QString m_token;
};
