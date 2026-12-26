#include "AuthlibInjector.h"

#include "minecraft/auth/steps/AuthlibInjectorStep.h"
#include "minecraft/auth/steps/MinecraftProfileStepMojang.h"
#include "minecraft/auth/steps/YggdrasilStep.h"
#include "minecraft/auth/steps/GetSkinStep.h"
#include <utility>

AuthlibInjectorRefresh::AuthlibInjectorRefresh(AccountDataPtr data,
                                               QObject* parent)
    : AuthFlow(std::move(data), parent)
{
    m_steps.push_back(makeUniqueQObjectPtr<AuthlibInjectorStep>(m_data));
    m_steps.push_back(makeUniqueQObjectPtr<YggdrasilStep>(m_data, QString()));
    m_steps.push_back(makeUniqueQObjectPtr<MinecraftProfileStepMojang>(m_data));
    m_steps.push_back(makeUniqueQObjectPtr<GetSkinStep>(m_data));
}

AuthlibInjectorLogin::AuthlibInjectorLogin(AccountDataPtr data,
                                           QString password, QObject* parent)
    : AuthFlow(std::move(data), parent), m_password(password)
{
    m_steps.push_back(makeUniqueQObjectPtr<AuthlibInjectorStep>(m_data));
    m_steps.push_back(makeUniqueQObjectPtr<YggdrasilStep>(m_data, m_password));
    m_steps.push_back(makeUniqueQObjectPtr<MinecraftProfileStepMojang>(m_data));
    m_steps.push_back(makeUniqueQObjectPtr<GetSkinStep>(m_data));
}

#include "moc_AuthlibInjector.cpp"
