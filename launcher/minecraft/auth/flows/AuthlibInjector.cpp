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
    m_steps.append(new AuthlibInjectorStep(m_data));
    m_steps.append(new YggdrasilStep(m_data, QString()));
    m_steps.append(new MinecraftProfileStepMojang(m_data));
    m_steps.append(new GetSkinStep(m_data));
}

AuthlibInjectorLogin::AuthlibInjectorLogin(AccountDataPtr data,
                                           QString password, QObject* parent)
    : AuthFlow(std::move(data), parent), m_password(password)
{
    m_steps.append(new AuthlibInjectorStep(m_data));
    m_steps.append(new YggdrasilStep(m_data, m_password));
    m_steps.append(new MinecraftProfileStepMojang(m_data));
    m_steps.append(new GetSkinStep(m_data));
}

#include "moc_AuthlibInjector.cpp"
