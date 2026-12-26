#pragma once

#include <deque>
#include <QObject>
#include <QString>

#include "minecraft/auth/AccountData.h"
#include "minecraft/auth/AccountTask.h"
#include "minecraft/auth/AuthStep.h"

class AuthFlow : public AccountTask
{
    Q_OBJECT

public:
    explicit AuthFlow(AccountDataPtr data, QObject* parent = nullptr);

    Validity validity()
    {
        return m_data->validity_;
    };

    QString getStateMessage() const override;

    void executeTask() override;
    bool abort() override;

private Q_SLOTS:
    void stepFinished(AccountTaskState resultingState, QString message);

protected:
    void succeed();
    void nextStep();

protected:
    std::deque<AuthStep::Ptr> m_steps;
    AuthStep::Ptr m_currentStep;
};
