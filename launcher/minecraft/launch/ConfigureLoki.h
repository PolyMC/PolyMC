#pragma once

#include <QString>
#include <memory>

#include "ConfigureYggdrasilAgent.h"

class ConfigureLoki : public ConfigureYggdrasilAgent
{
    Q_OBJECT
public:
    explicit ConfigureLoki(LaunchTask* parent, QString server,
                           QString* argument);

protected:
    QString agentName() const override
    {
        return QStringLiteral("Loki");
    }
    QString cacheBase() const override
    {
        return QStringLiteral("loki");
    }
    QList<Source> sources() const override;
};
