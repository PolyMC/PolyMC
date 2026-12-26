#pragma once

#include <QObject>
#include <QString>
#include "minecraft/MinecraftInstance.h"
#include <settings/SettingsObject.h>

class SettingsObject;

class BaseExternalTool : public QObject
{
    Q_OBJECT
public:
    explicit BaseExternalTool(SettingsObjectPtr settings, InstancePtr instance,
                              QObject* parent = nullptr);
    virtual ~BaseExternalTool();

protected:
    InstancePtr m_instance;
    SettingsObjectPtr globalSettings;
};

class BaseExternalToolFactory
{
public:
    virtual ~BaseExternalToolFactory();

    virtual QString name() const = 0;

    virtual void registerSettings(SettingsObjectPtr settings) = 0;

    virtual BaseExternalTool* createTool(InstancePtr instance,
                                         QObject* parent = nullptr) = 0;

    virtual bool check(QString* error) = 0;
    virtual bool check(const QString& path, QString* error) = 0;

protected:
    SettingsObjectPtr globalSettings;
};
