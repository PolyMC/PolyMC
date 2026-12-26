#include <QDebug>
#include "Logging.h"
#include <utility>

#include "AuthFlow.h"

AuthFlow::AuthFlow(AccountDataPtr data, QObject* parent)
    : AccountTask(std::move(data), parent)
{
    setAbortable(true);
}

bool AuthFlow::abort()
{
    if (!isRunning())
    {
        return false;
    }
    if (m_currentStep)
    {
        disconnect(m_currentStep.get(), nullptr, this, nullptr);
        m_currentStep->abort();
        m_currentStep.reset();
    }
    m_steps.clear();
    Q_EMIT hideVerificationUriAndCode();
    emitAborted();
    return true;
}

void AuthFlow::succeed()
{
    m_data->validity_ = Validity::Certain;
    changeState(AccountTaskState::STATE_SUCCEEDED,
                tr("Finished all authentication steps"));
}

void AuthFlow::executeTask()
{
    if (m_currentStep)
    {
        return;
    }
    changeState(AccountTaskState::STATE_WORKING, tr("Initializing"));
    nextStep();
}

void AuthFlow::nextStep()
{
    if (m_steps.empty())
    {
        // we got to the end without an incident... assume this is all.
        m_currentStep.reset();
        succeed();
        return;
    }
    m_currentStep = std::move(m_steps.front());
    qCDebug(lcAuth) << "AuthFlow:" << m_currentStep->describe();
    m_steps.pop_front();
    connect(m_currentStep.get(), &AuthStep::finished, this,
            &AuthFlow::stepFinished);
    connect(m_currentStep.get(), &AuthStep::showVerificationUriAndCode, this,
            &AuthFlow::showVerificationUriAndCode);
    connect(m_currentStep.get(), &AuthStep::hideVerificationUriAndCode, this,
            &AuthFlow::hideVerificationUriAndCode);

    m_currentStep->perform();
}

QString AuthFlow::getStateMessage() const
{
    switch (m_taskState)
    {
        case AccountTaskState::STATE_WORKING:
        {
            if (m_currentStep)
            {
                return m_currentStep->describe();
            }
            else
            {
                return tr("Working");
            }
        }
        default:
        {
            return AccountTask::getStateMessage();
        }
    }
}

void AuthFlow::stepFinished(AccountTaskState resultingState, QString message)
{
    if (m_currentStep)
    {
        disconnect(m_currentStep.get(), nullptr, this, nullptr);
    }
    if (resultingState == AccountTaskState::STATE_SUCCEEDED)
    {
        m_currentStep.reset();
        m_data->validity_ = Validity::Certain;
    }
    if (changeState(resultingState, message))
    {
        nextStep();
    }
    else
    {
        m_currentStep.reset();
        m_steps.clear();
    }
}

#include "moc_AuthFlow.cpp"
