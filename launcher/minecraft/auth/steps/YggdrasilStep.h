#pragma once
#include <QObject>
#include <QString>

#include "minecraft/auth/AuthStep.h"

class Yggdrasil;

class YggdrasilStep : public AuthStep
{
    Q_OBJECT

public:
    explicit YggdrasilStep(AccountDataPtr data, const QString& password);
    virtual ~YggdrasilStep() noexcept;

    void perform() override;
    void abort() override;

    QString describe() override;

private Q_SLOTS:
    void onAuthSucceeded();
    void onAuthFailed();

private:
    Yggdrasil* m_yggdrasil = nullptr;
    QString m_password;
};
