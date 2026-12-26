#include "MSA.h"

#include "minecraft/auth/steps/MSAStep.h"
#include "minecraft/auth/steps/XboxUserStep.h"
#include "minecraft/auth/steps/XboxAuthorizationStep.h"
#include "minecraft/auth/steps/LauncherLoginStep.h"
#include "minecraft/auth/steps/EntitlementsStep.h"
#include "minecraft/auth/steps/MinecraftProfileStep.h"
#include "minecraft/auth/steps/GetSkinStep.h"
#include <utility>

using namespace Qt::StringLiterals;

MSASilent::MSASilent(AccountDataPtr data, QObject* parent)
    : AuthFlow(std::move(data), parent)
{
    m_steps.push_back(
        makeUniqueQObjectPtr<MSAStep>(m_data, MSAStep::Action::Refresh));
    m_steps.push_back(makeUniqueQObjectPtr<XboxUserStep>(m_data));
    m_steps.push_back(makeUniqueQObjectPtr<XboxAuthorizationStep>(
        m_data, &m_data->xboxApiToken, u"http://xboxlive.com"_s, u"Xbox"_s));
    m_steps.push_back(makeUniqueQObjectPtr<XboxAuthorizationStep>(
        m_data, &m_data->mojangservicesToken,
        u"rp://api.minecraftservices.com/"_s, u"Mojang"_s));
    m_steps.push_back(makeUniqueQObjectPtr<LauncherLoginStep>(m_data));
    m_steps.push_back(makeUniqueQObjectPtr<EntitlementsStep>(m_data));
    m_steps.push_back(makeUniqueQObjectPtr<MinecraftProfileStep>(m_data));
    m_steps.push_back(makeUniqueQObjectPtr<GetSkinStep>(m_data));
}

MSAInteractive::MSAInteractive(AccountDataPtr data, QObject* parent)
    : AuthFlow(std::move(data), parent)
{
    m_steps.push_back(
        makeUniqueQObjectPtr<MSAStep>(m_data, MSAStep::Action::Login));
    m_steps.push_back(makeUniqueQObjectPtr<XboxUserStep>(m_data));
    m_steps.push_back(makeUniqueQObjectPtr<XboxAuthorizationStep>(
        m_data, &m_data->xboxApiToken, u"http://xboxlive.com"_s, u"Xbox"_s));
    m_steps.push_back(makeUniqueQObjectPtr<XboxAuthorizationStep>(
        m_data, &m_data->mojangservicesToken,
        u"rp://api.minecraftservices.com/"_s, u"Mojang"_s));
    m_steps.push_back(makeUniqueQObjectPtr<LauncherLoginStep>(m_data));
    m_steps.push_back(makeUniqueQObjectPtr<EntitlementsStep>(m_data));
    m_steps.push_back(makeUniqueQObjectPtr<MinecraftProfileStep>(m_data));
    m_steps.push_back(makeUniqueQObjectPtr<GetSkinStep>(m_data));
}

#include "moc_MSA.cpp"
