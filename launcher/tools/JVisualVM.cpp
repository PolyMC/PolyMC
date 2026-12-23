#include "JVisualVM.h"

#include <QFileInfo>
#include <QProcess>
#include <QStandardPaths>
#include <QString>
#include <QStringList>

#include "settings/SettingsObject.h"
#include "launch/LaunchTask.h"
#include "BaseInstance.h"

class JVisualVM : public BaseProfiler
{
    Q_OBJECT
public:
    JVisualVM(SettingsObjectPtr settings, InstancePtr instance,
              QObject* parent = 0);

private slots:
    void profilerStarted();
    void profilerFinished(int exit, QProcess::ExitStatus status);
    void profilerError(QProcess::ProcessError error);

protected:
    void beginProfilingImpl(shared_qobject_ptr<LaunchTask> process);
};

JVisualVM::JVisualVM(SettingsObjectPtr settings, InstancePtr instance,
                     QObject* parent)
    : BaseProfiler(settings, instance, parent)
{
}

void JVisualVM::profilerStarted()
{
    emit readyToLaunch(tr("JVisualVM started"));
}

void JVisualVM::profilerFinished(int /*exit*/, QProcess::ExitStatus status)
{
    if (status == QProcess::CrashExit)
    {
        emit abortLaunch(tr("Profiler aborted"));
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
    const QString errorString =
        m_profilerProcess ? m_profilerProcess->errorString() : QString();
    if (m_profilerProcess)
    {
        m_profilerProcess->disconnect(this);
        m_profilerProcess->deleteLater();
        m_profilerProcess = nullptr;
    }
    emit abortLaunch(tr("Profiler failed to start: %1").arg(errorString));
}

void JVisualVM::beginProfilingImpl(shared_qobject_ptr<LaunchTask> process)
{
    QProcess* profiler = new QProcess(this);
    QStringList profilerArgs = {"--openpid", QString::number(process->pid())};
    auto programPath = globalSettings->get("JVisualVMPath").toString();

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
    QString defaultValue = QStandardPaths::findExecutable("jvisualvm");
    if (defaultValue.isNull())
    {
        defaultValue = QStandardPaths::findExecutable("visualvm");
    }
    settings->registerSetting("JVisualVMPath", defaultValue);
    globalSettings = settings;
}

BaseExternalTool* JVisualVMFactory::createTool(InstancePtr instance,
                                               QObject* parent)
{
    return new JVisualVM(globalSettings, instance, parent);
}

bool JVisualVMFactory::check(QString* error)
{
    return check(globalSettings->get("JVisualVMPath").toString(), error);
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
    if (!finfo.isExecutable() || !finfo.fileName().contains("visualvm"))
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
