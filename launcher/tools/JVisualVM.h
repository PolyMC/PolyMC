#pragma once

#include "BaseProfiler.h"

class JVisualVMFactory : public BaseProfilerFactory
{
public:
    QString name() const override
    {
        return QStringLiteral("JVisualVM");
    }
    void registerSettings(SettingsObjectPtr settings) override;
    BaseExternalTool* createTool(InstancePtr instance,
                                 QObject* parent = nullptr) override;
    bool check(QString* error) override;
    bool check(const QString& path, QString* error) override;
};
