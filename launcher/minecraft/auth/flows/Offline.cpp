#include "Offline.h"

#include "minecraft/auth/steps/OfflineStep.h"
#include <utility>

OfflineRefresh::OfflineRefresh(AccountDataPtr data, QObject* parent)
    : AuthFlow(std::move(data), parent)
{
    m_steps.push_back(makeUniqueQObjectPtr<OfflineStep>(m_data));
}

OfflineLogin::OfflineLogin(AccountDataPtr data, QObject* parent)
    : AuthFlow(std::move(data), parent)
{
    m_steps.push_back(makeUniqueQObjectPtr<OfflineStep>(m_data));
}

#include "moc_Offline.cpp"
