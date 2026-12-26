#pragma once

#include "BaseProfiler.h"

class JProfilerFactory : public BaseProfilerFactory
{
public:
    QString name() const override
    {
        return QStringLiteral("JProfiler");
    }
    void registerSettings(SettingsObjectPtr settings) override;
    BaseExternalTool* createTool(InstancePtr instance,
                                 QObject* parent = nullptr) override;
    bool check(QString* error) override;
    bool check(const QString& path, QString* error) override;
};
