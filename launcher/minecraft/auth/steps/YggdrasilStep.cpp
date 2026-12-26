#include "YggdrasilStep.h"

#include "minecraft/auth/AccountData.h"
#include "minecraft/auth/Yggdrasil.h"
#include "tasks/Task.h"
#include <utility>

YggdrasilStep::YggdrasilStep(AccountDataPtr data, const QString& password)
    : AuthStep(std::move(data)), m_password(password)
{
    m_yggdrasil = new Yggdrasil(m_data, this);

    connect(m_yggdrasil, &Task::failed, this, &YggdrasilStep::onAuthFailed);
    connect(m_yggdrasil, &Task::succeeded, this,
            &YggdrasilStep::onAuthSucceeded);
    connect(m_yggdrasil, &Task::aborted, this, &YggdrasilStep::onAuthFailed);
}

YggdrasilStep::~YggdrasilStep() noexcept = default;

QString YggdrasilStep::describe()
{
    return tr("Logging in with %1 account.")
        .arg(m_data->authlibInjectorBaseUrl);
}

void YggdrasilStep::abort()
{
    disconnect(m_yggdrasil, nullptr, this, nullptr);
    m_yggdrasil->abort();
}

void YggdrasilStep::perform()
{
    if (m_password.size())
    {
        m_yggdrasil->login(m_password);
    }
    else
    {
        m_yggdrasil->refresh();
    }
}

void YggdrasilStep::onAuthSucceeded()
{
    Q_EMIT finished(AccountTaskState::STATE_WORKING,
                  tr("Logged in with %1").arg(m_data->authlibInjectorBaseUrl));
}

void YggdrasilStep::onAuthFailed()
{
    auto state = m_yggdrasil->taskState();
    const QString reason = m_yggdrasil->failReason();
    QString error_message = reason.isEmpty()
                                ? tr("%1 user authentication failed")
                                      .arg(m_data->authlibInjectorBaseUrl)
                                : reason;

    // NOTE: soft error in the first step means 'offline'
    if (state == AccountTaskState::STATE_FAILED_SOFT)
    {
        state = AccountTaskState::STATE_OFFLINE;
        if (m_data->type == AccountType::AuthlibInjector)
        {
            if (m_data->authlibInjectorBaseUrl.isEmpty())
            {
                error_message =
                    tr("User authentication ended with a network error, "
                       "did specify a url?");
            }
            else if (reason.isEmpty())
            {
                error_message =
                    tr("%1 user authentication ended with a network error")
                        .arg(m_data->authlibInjectorBaseUrl);
            }
        }
    }
    Q_EMIT finished(state, error_message);
}

#include "moc_YggdrasilStep.cpp"
