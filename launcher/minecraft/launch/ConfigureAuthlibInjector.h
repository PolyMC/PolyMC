#pragma once

#include <QString>
#include <memory>

#include "ConfigureYggdrasilAgent.h"

class ConfigureAuthlibInjector : public ConfigureYggdrasilAgent
{
    Q_OBJECT
public:
    explicit ConfigureAuthlibInjector(LaunchTask* parent, QString server,
                                      QString* argument);

protected:
    QString agentName() const override
    {
        return QStringLiteral("authlib-injector");
    }
    QString cacheBase() const override
    {
        return QStringLiteral("authlibinjector");
    }
    QList<Source> sources() const override;
};
