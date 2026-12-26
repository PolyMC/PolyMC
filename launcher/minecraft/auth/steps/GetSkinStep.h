#pragma once
#include <QObject>
#include <QString>
#include <QByteArray>
#include <QList>
#include <QNetworkReply>

#include "minecraft/auth/AuthStep.h"

class GetSkinStep : public AuthStep
{
    Q_OBJECT

public:
    explicit GetSkinStep(AccountDataPtr data);
    virtual ~GetSkinStep() noexcept;

    void perform() override;

    QString describe() override;

private Q_SLOTS:
    void onRequestDone(QNetworkReply::NetworkError, QByteArray,
                       QList<QNetworkReply::RawHeaderPair>);
};
