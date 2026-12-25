#pragma once
#include <QString>

#include "AuthFlow.h"

class AuthlibInjectorRefresh : public AuthFlow
{
    Q_OBJECT
public:
    explicit AuthlibInjectorRefresh(AccountDataPtr data,
                                    QObject* parent = nullptr);
};

class AuthlibInjectorLogin : public AuthFlow
{
    Q_OBJECT
public:
    explicit AuthlibInjectorLogin(AccountDataPtr data, QString password,
                                  QObject* parent = nullptr);

private:
    QString m_password;
};
