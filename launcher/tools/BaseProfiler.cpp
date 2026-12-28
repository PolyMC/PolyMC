// SPDX-License-Identifier: GPL-3.0-only
/*
 *  PolyMC - Minecraft Launcher
 *
 *  This program is free software: you can redistribute it and/or modify
 *  it under the terms of the GNU General Public License as published by
 *  the Free Software Foundation, version 3.
 *
 *  This program is distributed in the hope that it will be useful,
 *  but WITHOUT ANY WARRANTY; without even the implied warranty of
 *  MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 *  GNU General Public License for more details.
 *
 *  You should have received a copy of the GNU General Public License
 *  along with this program.  If not, see <https://www.gnu.org/licenses/>.
 */

#include "BaseProfiler.h"

#include "launch/LaunchTask.h"

#include <QDir>
#include <QFileInfo>
#include <QStandardPaths>
#include <QTimer>

#include <utility>

using namespace Qt::StringLiterals;

namespace
{
ProfilerCommand buildJProfilerCommand(const SettingsObject& settings,
                                      qint64 pid)
{
    const int port = settings.get(u"JProfilerPort"_s).toInt();
    const QString base_path = settings.get(u"JProfilerPath"_s).toString();
#ifdef Q_OS_WIN
    const QString program =
        QDir(base_path).absoluteFilePath(u"bin/jpenable.exe"_s);
#else
    const QString program = QDir(base_path).absoluteFilePath(u"bin/jpenable"_s);
#endif
    return {program,
            {u"-d"_s, QString::number(pid), u"--gui"_s, u"-p"_s,
             QString::number(port)},
            BaseProfiler::tr("Listening on port: %1").arg(port)};
}

ProfilerCommand buildJVisualVMCommand(const SettingsObject& settings,
                                      qint64 pid)
{
    return {settings.get(u"JVisualVMPath"_s).toString(),
            {u"--openpid"_s, QString::number(pid)},
            BaseProfiler::tr("JVisualVM started")};
}
}  // namespace

BaseProfiler::BaseProfiler(SettingsObjectPtr settings,
                           ProfilerCommandFn builder, QObject* parent)
    : QObject(parent), m_settings(std::move(settings)), m_builder(builder)
{
}

void BaseProfiler::beginProfiling(LaunchTask* process)
{
    if (!m_builder || !m_settings || !process)
    {
        return;
    }
    const ProfilerCommand cmd = m_builder(*m_settings, process->pid());
    m_ready_message = cmd.m_ready_message;

    auto* profiler = new QProcess(this);
    profiler->setProgram(cmd.m_program);
    profiler->setArguments(cmd.m_arguments);

    connect(profiler, &QProcess::started, this, &BaseProfiler::profilerStarted);
    connect(profiler, &QProcess::finished, this,
            &BaseProfiler::profilerFinished);
    connect(profiler, &QProcess::errorOccurred, this,
            &BaseProfiler::profilerError);

    m_profiler_process = profiler;
    profiler->start();
}

void BaseProfiler::abortProfiling()
{
    if (!m_profiler_process)
    {
        return;
    }
    QProcess* process = m_profiler_process;
    m_profiler_process = nullptr;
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

void BaseProfiler::profilerStarted()
{
    Q_EMIT readyToLaunch(m_ready_message);
}

void BaseProfiler::profilerFinished(int /*exit*/, QProcess::ExitStatus status)
{
    if (status == QProcess::CrashExit)
    {
        Q_EMIT abortLaunch(tr("Profiler aborted"));
    }
    if (m_profiler_process)
    {
        m_profiler_process->disconnect(this);
        m_profiler_process->deleteLater();
        m_profiler_process = nullptr;
    }
}

void BaseProfiler::profilerError(QProcess::ProcessError error)
{
    if (error != QProcess::FailedToStart || !m_profiler_process)
    {
        return;
    }
    const QString error_string = m_profiler_process->errorString();
    m_profiler_process->disconnect(this);
    m_profiler_process->deleteLater();
    m_profiler_process = nullptr;
    Q_EMIT abortLaunch(tr("Profiler failed to start: %1").arg(error_string));
}

void JProfilerFactory::registerSettings(SettingsObjectPtr settings)
{
    settings->registerSetting(u"JProfilerPath"_s);
    settings->registerSetting(u"JProfilerPort"_s, 42042);
    m_global_settings = std::move(settings);
}

BaseProfiler* JProfilerFactory::createProfiler(InstancePtr /*instance*/,
                                               QObject* parent)
{
    return new BaseProfiler(m_global_settings, &buildJProfilerCommand, parent);
}

bool JProfilerFactory::check(QString* error)
{
    return check(m_global_settings->get(u"JProfilerPath"_s).toString(), error);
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
        !(dir.exists(u"bin/jprofiler"_s) ||
          dir.exists(u"bin/jprofiler.exe"_s)) ||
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

void JVisualVMFactory::registerSettings(SettingsObjectPtr settings)
{
    QString default_path = QStandardPaths::findExecutable(u"jvisualvm"_s);
    if (default_path.isNull())
    {
        default_path = QStandardPaths::findExecutable(u"visualvm"_s);
    }
    settings->registerSetting(u"JVisualVMPath"_s, default_path);
    m_global_settings = std::move(settings);
}

BaseProfiler* JVisualVMFactory::createProfiler(InstancePtr /*instance*/,
                                               QObject* parent)
{
    return new BaseProfiler(m_global_settings, &buildJVisualVMCommand, parent);
}

bool JVisualVMFactory::check(QString* error)
{
    return check(m_global_settings->get(u"JVisualVMPath"_s).toString(), error);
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
    const QFileInfo file_info(path);
    if (!file_info.isExecutable() ||
        !file_info.fileName().contains("visualvm"_L1))
    {
        if (error)
        {
            *error = QObject::tr("Invalid path to JVisualVM");
        }
        return false;
    }
    return true;
}

#include "moc_BaseProfiler.cpp"
