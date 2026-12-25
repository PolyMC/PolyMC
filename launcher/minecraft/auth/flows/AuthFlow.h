#pragma once

#include <QObject>
#include <QList>
#include <QString>

#include <katabasis/Bits.h>

#include "minecraft/auth/AccountData.h"
#include "minecraft/auth/AccountTask.h"
#include "minecraft/auth/AuthStep.h"

class AuthFlow : public AccountTask
{
    Q_OBJECT

public:
    explicit AuthFlow(AccountDataPtr data, QObject* parent = nullptr);

    Katabasis::Validity validity()
    {
        return m_data->validity_;
    };

    QString getStateMessage() const override;

    void executeTask() override;
    bool abort() override;

signals:
    void activityChanged(Katabasis::Activity activity);

private slots:
    void stepFinished(AccountTaskState resultingState, QString message);

protected:
    void succeed();
    void nextStep();

protected:
    QList<AuthStep::Ptr> m_steps;
    AuthStep::Ptr m_currentStep;
};
