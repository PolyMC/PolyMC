#pragma once
#include <QByteArray>
#include <QList>
#include <QNetworkReply>
#include <QObject>
#include <QString>

#include "minecraft/auth/AuthStep.h"

class AuthlibInjectorStep : public AuthStep
{
    Q_OBJECT

public:
    explicit AuthlibInjectorStep(AccountDataPtr data);
    virtual ~AuthlibInjectorStep() noexcept;

    void perform() override;

    QString describe() override;

private Q_SLOTS:
    void onRequestDone(QNetworkReply::NetworkError error, QByteArray data,
                       QList<QNetworkReply::RawHeaderPair> headers);
};
