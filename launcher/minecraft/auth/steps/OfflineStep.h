#pragma once
#include <QObject>
#include <QString>

#include "minecraft/auth/AuthStep.h"

class OfflineStep : public AuthStep
{
    Q_OBJECT
public:
    explicit OfflineStep(AccountDataPtr data);
    virtual ~OfflineStep() noexcept;

    void perform() override;

    QString describe() override;
};
