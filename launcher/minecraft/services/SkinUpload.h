#pragma once

#include <QString>
#include <QByteArray>
#include <QNetworkReply>
#include "tasks/Task.h"
#include "QObjectPtr.h"

typedef shared_qobject_ptr<class SkinUpload> SkinUploadPtr;

class SkinUpload : public Task
{
    Q_OBJECT
public:
    enum Model
    {
        STEVE,
        ALEX
    };

    // Note this class takes ownership of the file.
    SkinUpload(QObject* parent, QString token, QByteArray skin,
               Model model = STEVE);
    virtual ~SkinUpload()
    {
    }

private:
    Model m_model;
    QByteArray m_skin;
    QString m_token;
    shared_qobject_ptr<QNetworkReply> m_reply;

protected:
    virtual void executeTask();

private slots:

    void downloadError(QNetworkReply::NetworkError);

    void downloadFinished();
};
