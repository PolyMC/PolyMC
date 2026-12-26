/* Copyright 2013-2021 MultiMC Contributors
 *
 * Licensed under the Apache License, Version 2.0 (the "License");
 * you may not use this file except in compliance with the License.
 * You may obtain a copy of the License at
 *
 *     http://www.apache.org/licenses/LICENSE-2.0
 *
 * Unless required by applicable law or agreed to in writing, software
 * distributed under the License is distributed on an "AS IS" BASIS,
 * WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
 * See the License for the specific language governing permissions and
 * limitations under the License.
 */

#include "PrintInstanceInfo.h"

#include <QByteArray>
#include <QByteArrayView>
#include <QFile>
#include <QIODevice>
#include <QTimer>

#include <utility>

#include <launch/LaunchTask.h>

namespace
{
constexpr int k_probe_timeout_ms = 5000;

#if defined(Q_OS_LINUX) || defined(Q_OS_FREEBSD)
bool nextLineView(QByteArrayView& remaining, QByteArrayView& line) noexcept
{
    if (remaining.isEmpty())
    {
        return false;
    }
    const qsizetype newline = remaining.indexOf('\n');
    if (newline < 0)
    {
        line = remaining;
        remaining = {};
    }
    else
    {
        line = remaining.first(newline);
        remaining = remaining.sliced(newline + 1);
    }
    if (line.endsWith('\r'))
    {
        line.chop(1);
    }
    return true;
}
#endif

#if defined(Q_OS_LINUX)
void probeProcCpuinfo(QStringList& log)
{
    QFile file(QStringLiteral("/proc/cpuinfo"));
    if (!file.open(QIODevice::ReadOnly | QIODevice::Text))
    {
        return;
    }

    while (!file.atEnd())
    {
        const QByteArray raw_line = file.readLine();
        QByteArrayView line(raw_line);
        if (line.startsWith("model name"))
        {
            while (line.endsWith('\n') || line.endsWith('\r'))
            {
                line.chop(1);
            }
            if (line.size() > 13)
            {
                log << QString::fromUtf8(line.sliced(13));
            }
            break;
        }
    }
}

void parseLspci(const QByteArray& output, QStringList& log)
{
    int gpu_line = -1;
    int current_line = 0;
    QByteArrayView remaining(output);
    QByteArrayView line;
    while (nextLineView(remaining, line))
    {
        if (line.size() < 9)
        {
            continue;
        }
        if (line.size() >= 11 && line.sliced(8, 3) == "VGA")
        {
            gpu_line = current_line;
            log << QString::fromUtf8(line.size() > 35 ? line.sliced(35) : line);
        }
        if (gpu_line > -1 && gpu_line != current_line)
        {
            if (current_line - gpu_line < 3)
            {
                log << QString::fromUtf8(line.sliced(1));
            }
        }
        current_line++;
    }
}
#elif defined(Q_OS_FREEBSD)
void parseSysctlHwModel(const QByteArray& output, QStringList& log)
{
    QByteArrayView remaining(output);
    QByteArrayView line;
    while (nextLineView(remaining, line))
    {
        if (!line.isEmpty())
        {
            log << QString::fromUtf8(line);
            break;
        }
    }
}

void parsePciconf(const QByteArray& output, QStringList& log)
{
    QString card;
    QByteArrayView remaining(output);
    QByteArrayView line;
    while (nextLineView(remaining, line))
    {
        if (line.startsWith("    vendor") || line.startsWith("    device"))
        {
            const qsizetype start = line.indexOf('\'');
            const qsizetype end = line.lastIndexOf('\'');
            if (start >= 0 && end > start + 1)
            {
                if (!card.isEmpty())
                {
                    card.append(QLatin1Char(' '));
                }
                card.append(QString::fromUtf8(
                    line.sliced(start + 1, end - start - 1)));
            }
        }
    }
    if (!card.isEmpty())
    {
        log << card;
    }
}
#endif

#if defined(Q_OS_LINUX) || defined(Q_OS_FREEBSD)
void parseGlxinfo(const QByteArray& output, QStringList& log)
{
    QByteArrayView remaining(output);
    QByteArrayView line;
    while (nextLineView(remaining, line))
    {
        if (line.startsWith("OpenGL version string:"))
        {
            log << QString::fromUtf8(line);
            break;
        }
    }
}
#endif
}  // namespace

PrintInstanceInfo::PrintInstanceInfo(LaunchTask* parent,
                                     MinecraftServerTargetPtr server)
    : LaunchStep(parent), m_server_to_join(std::move(server))
{
}

PrintInstanceInfo::~PrintInstanceInfo()
{
    stopProbeProcess();
}

void PrintInstanceInfo::executeTask()
{
    stopProbeProcess();
    m_log.clear();
    m_probes.clear();
    m_probe_index = 0;

#if defined(Q_OS_LINUX)
    probeProcCpuinfo(m_log);
    m_probes.append(
        {QStringLiteral("lspci"), {QStringLiteral("-k")}, &parseLspci});
    m_probes.append({QStringLiteral("glxinfo"), {}, &parseGlxinfo});
#elif defined(Q_OS_FREEBSD)
    m_probes.append({QStringLiteral("sysctl"),
                     {QStringLiteral("hw.model")},
                     &parseSysctlHwModel});
    m_probes.append({QStringLiteral("pciconf"),
                     {QStringLiteral("-lv"), QStringLiteral("-a"),
                      QStringLiteral("vgapci0")},
                     &parsePciconf});
    m_probes.append({QStringLiteral("glxinfo"), {}, &parseGlxinfo});
#endif

    runNextProbe();
}

bool PrintInstanceInfo::abort()
{
    if (!isRunning())
    {
        return false;
    }
    stopProbeProcess();
    m_probes.clear();
    emitAborted();
    return true;
}

void PrintInstanceInfo::runNextProbe()
{
    if (m_probe_index >= m_probes.size())
    {
        finishTask();
        return;
    }

    if (!m_timeout)
    {
        m_timeout = new QTimer(this);
        m_timeout->setSingleShot(true);
        connect(m_timeout, &QTimer::timeout, this,
                &PrintInstanceInfo::onProbeTimeout);
    }

    const ProbeCommand& probe = m_probes.at(m_probe_index);
    m_process = new QProcess(this);
    connect(m_process, &QProcess::finished, this,
            &PrintInstanceInfo::onProbeFinished);
    connect(m_process, &QProcess::errorOccurred, this,
            &PrintInstanceInfo::onProbeError);

    m_timeout->start(k_probe_timeout_ms);
    m_process->start(probe.program, probe.arguments, QIODevice::ReadOnly);
}

void PrintInstanceInfo::stopProbeProcess()
{
    if (m_timeout)
    {
        m_timeout->stop();
    }
    if (m_process)
    {
        disconnect(m_process, nullptr, this, nullptr);
        if (m_process->state() != QProcess::NotRunning)
        {
            m_process->kill();
            m_process->waitForFinished(1000);
        }
        m_process->deleteLater();
        m_process = nullptr;
    }
}

void PrintInstanceInfo::onProbeFinished(int /* code */,
                                        QProcess::ExitStatus /* status */)
{
    if (!m_process)
    {
        return;
    }
    if (m_timeout)
    {
        m_timeout->stop();
    }

    const QByteArray output = m_process->readAllStandardOutput();
    disconnect(m_process, nullptr, this, nullptr);
    m_process->deleteLater();
    m_process = nullptr;

    const ProbeCommand& probe = m_probes.at(m_probe_index);
    if (probe.parse)
    {
        probe.parse(output, m_log);
    }

    m_probe_index++;
    runNextProbe();
}

void PrintInstanceInfo::onProbeError(QProcess::ProcessError error)
{
    if (error != QProcess::FailedToStart || !m_process)
    {
        return;
    }
    if (m_timeout)
    {
        m_timeout->stop();
    }

    disconnect(m_process, nullptr, this, nullptr);
    m_process->deleteLater();
    m_process = nullptr;

    m_probe_index++;
    runNextProbe();
}

void PrintInstanceInfo::onProbeTimeout()
{
    if (!m_process)
    {
        return;
    }
    stopProbeProcess();
    m_probe_index++;
    runNextProbe();
}

void PrintInstanceInfo::finishTask()
{
    auto instance = m_parent->instance();
    logLines(m_log, MessageLevel::Launcher);
    logLines(instance->verboseDescription(m_server_to_join),
             MessageLevel::Launcher);
    emitSucceeded();
}

#include "moc_PrintInstanceInfo.cpp"
