#include "JVisualVM.h"

#include <QFileInfo>
#include <QProcess>
#include <QStandardPaths>
#include <QString>
#include <QStringList>

#include "settings/SettingsObject.h"
#include "launch/LaunchTask.h"
#include "BaseInstance.h"

using namespace Qt::StringLiterals;

class JVisualVM : public BaseProfiler
{
    Q_OBJECT
public:
    JVisualVM(SettingsObjectPtr settings, InstancePtr instance,
              QObject* parent = nullptr);

private Q_SLOTS:
    void profilerStarted();
    void profilerFinished(int exit, QProcess::ExitStatus status);
    void profilerError(QProcess::ProcessError error);

protected:
    void beginProfilingImpl(LaunchTask* process) override;
};

JVisualVM::JVisualVM(SettingsObjectPtr settings, InstancePtr instance,
                     QObject* parent)
    : BaseProfiler(settings, instance, parent)
{
}

void JVisualVM::profilerStarted()
{
    Q_EMIT readyToLaunch(tr("JVisualVM started"));
}

void JVisualVM::profilerFinished(int /*exit*/, QProcess::ExitStatus status)
{
    if (status == QProcess::CrashExit)
    {
        Q_EMIT abortLaunch(tr("Profiler aborted"));
    }
    if (m_profilerProcess)
    {
        m_profilerProcess->disconnect(this);
        m_profilerProcess->deleteLater();
        m_profilerProcess = nullptr;
    }
}

void JVisualVM::profilerError(QProcess::ProcessError error)
{
    if (error != QProcess::FailedToStart)
    {
        return;
    }
    const QString errorString = m_profilerProcess->errorString();
    m_profilerProcess->disconnect(this);
    m_profilerProcess->deleteLater();
    m_profilerProcess = nullptr;
    Q_EMIT abortLaunch(tr("Profiler failed to start: %1").arg(errorString));
}

void JVisualVM::beginProfilingImpl(LaunchTask* process)
{
    QProcess* profiler = new QProcess(this);
    QStringList profilerArgs = {u"--openpid"_s, QString::number(process->pid())};
    auto programPath = globalSettings->get(u"JVisualVMPath"_s).toString();

    profiler->setArguments(profilerArgs);
    profiler->setProgram(programPath);

    connect(profiler, &QProcess::started, this, &JVisualVM::profilerStarted);
    connect(profiler, &QProcess::finished, this, &JVisualVM::profilerFinished);
    connect(profiler, &QProcess::errorOccurred, this,
            &JVisualVM::profilerError);

    m_profilerProcess = profiler;
    profiler->start();
}

void JVisualVMFactory::registerSettings(SettingsObjectPtr settings)
{
    QString defaultValue = QStandardPaths::findExecutable(u"jvisualvm"_s);
    if (defaultValue.isNull())
    {
        defaultValue = QStandardPaths::findExecutable(u"visualvm"_s);
    }
    settings->registerSetting(u"JVisualVMPath"_s, defaultValue);
    globalSettings = settings;
}

BaseExternalTool* JVisualVMFactory::createTool(InstancePtr instance,
                                               QObject* parent)
{
    return new JVisualVM(globalSettings, instance, parent);
}

bool JVisualVMFactory::check(QString* error)
{
    return check(globalSettings->get(u"JVisualVMPath"_s).toString(), error);
}

bool JVisualVMFactory::check(const QString& path, QString* error)
{
    if (path.isEmpty())
    {
        if (error)
        {
            *error = QObject::tr("Empty path");
        }
        return false;
    }
    QFileInfo finfo(path);
    if (!finfo.isExecutable() || !finfo.fileName().contains(u"visualvm"_s))
    {
        if (error)
        {
            *error = QObject::tr("Invalid path to JVisualVM");
        }
        return false;
    }
    return true;
}

#include "JVisualVM.moc"
