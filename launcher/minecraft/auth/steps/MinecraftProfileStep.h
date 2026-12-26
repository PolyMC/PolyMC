#pragma once
#include <QObject>
#include <QString>
#include <QByteArray>
#include <QList>
#include <QNetworkReply>

#include "minecraft/auth/AuthStep.h"

class MinecraftProfileStep : public AuthStep
{
    Q_OBJECT

public:
    explicit MinecraftProfileStep(AccountDataPtr data);
    virtual ~MinecraftProfileStep() noexcept;

    void perform() override;

    QString describe() override;

private Q_SLOTS:
    void onRequestDone(QNetworkReply::NetworkError, QByteArray,
                       QList<QNetworkReply::RawHeaderPair>);

private:
    QString baseUrl;
};
