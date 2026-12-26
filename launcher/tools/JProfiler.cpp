#include "JProfiler.h"

#include <QDir>
#include <QProcess>
#include <QString>
#include <QStringList>

#include "settings/SettingsObject.h"
#include "launch/LaunchTask.h"
#include "minecraft/MinecraftInstance.h"

using namespace Qt::StringLiterals;

class JProfiler : public BaseProfiler
{
    Q_OBJECT
public:
    JProfiler(SettingsObjectPtr settings, InstancePtr instance,
              QObject* parent = nullptr);

private Q_SLOTS:
    void profilerStarted();
    void profilerFinished(int exit, QProcess::ExitStatus status);
    void profilerError(QProcess::ProcessError error);

protected:
    void beginProfilingImpl(LaunchTask* process) override;

private:
    int listeningPort = 0;
};

JProfiler::JProfiler(SettingsObjectPtr settings, InstancePtr instance,
                     QObject* parent)
    : BaseProfiler(settings, instance, parent)
{
}

void JProfiler::profilerStarted()
{
    Q_EMIT readyToLaunch(tr("Listening on port: %1").arg(listeningPort));
}

void JProfiler::profilerFinished(int /*exit*/, QProcess::ExitStatus status)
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

void JProfiler::profilerError(QProcess::ProcessError error)
{
    if (error != QProcess::FailedToStart)
    {
        return;
    }
    const QString error_string = m_profilerProcess->errorString();
    m_profilerProcess->disconnect(this);
    m_profilerProcess->deleteLater();
    m_profilerProcess = nullptr;
    Q_EMIT abortLaunch(tr("Profiler failed to start: %1").arg(error_string));
}

void JProfiler::beginProfilingImpl(LaunchTask* process)
{
    listeningPort = globalSettings->get(u"JProfilerPort"_s).toInt();
    QProcess* profiler = new QProcess(this);
    const QStringList profiler_args = {u"-d"_s, QString::number(process->pid()),
                                       u"--gui"_s, u"-p"_s,
                                       QString::number(listeningPort)};
    const QString base_path =
        globalSettings->get(u"JProfilerPath"_s).toString();

#ifdef Q_OS_WIN
    const QString profiler_program =
        QDir(base_path).absoluteFilePath(u"bin/jpenable.exe"_s);
#else
    const QString profiler_program =
        QDir(base_path).absoluteFilePath(u"bin/jpenable"_s);
#endif

    profiler->setArguments(profiler_args);
    profiler->setProgram(profiler_program);

    connect(profiler, &QProcess::started, this, &JProfiler::profilerStarted);
    connect(profiler, &QProcess::finished, this, &JProfiler::profilerFinished);
    connect(profiler, &QProcess::errorOccurred, this,
            &JProfiler::profilerError);

    m_profilerProcess = profiler;
    profiler->start();
}

void JProfilerFactory::registerSettings(SettingsObjectPtr settings)
{
    settings->registerSetting(u"JProfilerPath"_s);
    settings->registerSetting(u"JProfilerPort"_s, 42042);
    globalSettings = settings;
}

BaseExternalTool* JProfilerFactory::createTool(InstancePtr instance,
                                               QObject* parent)
{
    return new JProfiler(globalSettings, instance, parent);
}

bool JProfilerFactory::check(QString* error)
{
    return check(globalSettings->get(u"JProfilerPath"_s).toString(), error);
}

bool JProfilerFactory::check(const QString& path, QString* error)
{
    if (path.isEmpty())
    {
        if (error)
        {
            *error = QObject::tr("Empty path");
        }
        return false;
    }
    const QDir dir(path);
    if (!dir.exists())
    {
        if (error)
        {
            *error = QObject::tr("Path does not exist");
        }
        return false;
    }
    if (!dir.exists(u"bin"_s) ||
        !(dir.exists(u"bin/jprofiler"_s) || dir.exists(u"bin/jprofiler.exe"_s)) ||
        !dir.exists(u"bin/agent.jar"_s))
    {
        if (error)
        {
            *error = QObject::tr("Invalid JProfiler install");
        }
        return false;
    }
    return true;
}

#include "JProfiler.moc"
