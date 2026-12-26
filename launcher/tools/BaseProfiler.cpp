#include "BaseProfiler.h"

#include "launch/LaunchTask.h"

#include <QProcess>
#include <QTimer>

BaseProfiler::BaseProfiler(SettingsObjectPtr settings, InstancePtr instance,
                           QObject* parent)
    : BaseExternalTool(settings, instance, parent)
{
}

void BaseProfiler::beginProfiling(LaunchTask* process)
{
    beginProfilingImpl(process);
}

void BaseProfiler::abortProfiling()
{
    abortProfilingImpl();
}

void BaseProfiler::abortProfilingImpl()
{
    if (!m_profilerProcess)
    {
        return;
    }
    QProcess* process = m_profilerProcess;
    m_profilerProcess = nullptr;
    process->disconnect(this);
    if (process->state() == QProcess::NotRunning)
    {
        process->deleteLater();
    }
    else
    {
        connect(process, &QProcess::finished, process, &QObject::deleteLater);
        QTimer::singleShot(3000, process, &QProcess::kill);
        process->terminate();
    }
    Q_EMIT abortLaunch(tr("Profiler aborted"));
}

BaseProfiler* BaseProfilerFactory::createProfiler(InstancePtr instance,
                                                  QObject* parent)
{
    return qobject_cast<BaseProfiler*>(createTool(instance, parent));
}

#include "moc_BaseProfiler.cpp"
