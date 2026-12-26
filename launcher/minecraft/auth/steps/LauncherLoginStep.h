#pragma once
#include <QObject>
#include <QString>
#include <QByteArray>
#include <QList>
#include <QNetworkReply>

#include "minecraft/auth/AuthStep.h"

class LauncherLoginStep : public AuthStep
{
    Q_OBJECT

public:
    explicit LauncherLoginStep(AccountDataPtr data);
    virtual ~LauncherLoginStep() noexcept;

    void perform() override;

    QString describe() override;

private Q_SLOTS:
    void onRequestDone(QNetworkReply::NetworkError error, QByteArray data,
                       QList<QNetworkReply::RawHeaderPair> headers);
};
