#pragma once

#include <QObject>
#include <QString>

#include "BaseExternalTool.h"
#include "BaseInstance.h"
#include "settings/SettingsObject.h"

class BaseInstance;
class SettingsObject;
class LaunchTask;
class QProcess;

class BaseProfiler : public BaseExternalTool
{
    Q_OBJECT
public:
    explicit BaseProfiler(SettingsObjectPtr settings, InstancePtr instance,
                          QObject* parent = nullptr);

public Q_SLOTS:
    void beginProfiling(LaunchTask* process);
    void abortProfiling();

protected:
    QProcess* m_profilerProcess = nullptr;

    virtual void beginProfilingImpl(LaunchTask* process) = 0;
    virtual void abortProfilingImpl();

Q_SIGNALS:
    void readyToLaunch(const QString& message);
    void abortLaunch(const QString& message);
};

class BaseProfilerFactory : public BaseExternalToolFactory
{
public:
    virtual BaseProfiler* createProfiler(InstancePtr instance,
                                         QObject* parent = nullptr);
};
