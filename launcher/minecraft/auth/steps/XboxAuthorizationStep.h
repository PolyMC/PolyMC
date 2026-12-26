#pragma once
#include <QObject>
#include <QString>
#include <QByteArray>
#include <QList>
#include <QNetworkReply>

#include "minecraft/auth/AuthStep.h"

class XboxAuthorizationStep : public AuthStep
{
    Q_OBJECT

public:
    explicit XboxAuthorizationStep(AccountDataPtr data, Token* token,
                                   const QString& party,
                                   const QString& kind);
    virtual ~XboxAuthorizationStep() noexcept;

    void perform() override;

    QString describe() override;

private:
    bool processSTSError(QNetworkReply::NetworkError error,
                         const QByteArray& data,
                         const QList<QNetworkReply::RawHeaderPair>& headers);

private Q_SLOTS:
    void onRequestDone(QNetworkReply::NetworkError error, QByteArray data,
                       QList<QNetworkReply::RawHeaderPair> headers);

private:
    Token* m_token;
    QString m_relyingParty;
    QString m_authorizationKind;
};
