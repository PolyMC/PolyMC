#pragma once
#include "AuthFlow.h"

class MSAInteractive : public AuthFlow
{
    Q_OBJECT
public:
    explicit MSAInteractive(AccountDataPtr data, QObject* parent = nullptr);
};

class MSASilent : public AuthFlow
{
    Q_OBJECT
public:
    explicit MSASilent(AccountDataPtr data, QObject* parent = nullptr);
};
