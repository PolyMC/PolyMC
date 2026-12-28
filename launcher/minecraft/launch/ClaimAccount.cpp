#include "ClaimAccount.h"
#include <launch/LaunchTask.h>

#include "Application.h"
#include "minecraft/auth/AccountList.h"

ClaimAccount::ClaimAccount(LaunchTask* parent, AuthSessionPtr session)
    : LaunchStep(parent)
{
    if (session->status == AuthSession::Status::PlayableOnline &&
        !session->demo)
    {
        auto accounts = APPLICATION->accounts();
        m_account = accounts->getAccountByProfileId(session->uuid);
    }
}

ClaimAccount::~ClaimAccount()
{
    finalize();
}

void ClaimAccount::executeTask()
{
    if (m_account && !m_claimed)
    {
        m_account->incrementUses();
        m_claimed = true;
    }
    emitSucceeded();
}

void ClaimAccount::finalize()
{
    if (m_claimed && m_account)
    {
        m_claimed = false;
        m_account->decrementUses();
    }
}

#include "moc_ClaimAccount.cpp"
