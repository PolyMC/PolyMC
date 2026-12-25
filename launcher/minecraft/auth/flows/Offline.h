#pragma once
#include "AuthFlow.h"

class OfflineRefresh : public AuthFlow
{
    Q_OBJECT
public:
    explicit OfflineRefresh(AccountDataPtr data, QObject* parent = nullptr);
};

class OfflineLogin : public AuthFlow
{
    Q_OBJECT
public:
    explicit OfflineLogin(AccountDataPtr data, QObject* parent = nullptr);
};
