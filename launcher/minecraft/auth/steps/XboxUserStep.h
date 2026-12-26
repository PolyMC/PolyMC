#pragma once
#include <QObject>
#include <QString>
#include <QByteArray>
#include <QList>
#include <QNetworkReply>

#include "minecraft/auth/AuthStep.h"

class XboxUserStep : public AuthStep
{
    Q_OBJECT

public:
    explicit XboxUserStep(AccountDataPtr data);
    virtual ~XboxUserStep() noexcept;

    void perform() override;

    QString describe() override;

private Q_SLOTS:
    void onRequestDone(QNetworkReply::NetworkError, QByteArray,
                       QList<QNetworkReply::RawHeaderPair>);
};
