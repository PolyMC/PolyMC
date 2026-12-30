// SPDX-License-Identifier: GPL-3.0-only
/*
 *  PolyMC - Minecraft Launcher
 *  Copyright (C) 2022 Sefa Eyeoglu <contact@scrumplex.net>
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
 *
 * This file incorporates work covered by the following copyright and
 * permission notice:
 *
 *      Copyright 2013-2021 MultiMC Contributors
 *
 *      Licensed under the Apache License, Version 2.0 (the "License");
 *      you may not use this file except in compliance with the License.
 *      You may obtain a copy of the License at
 *
 *          http://www.apache.org/licenses/LICENSE-2.0
 *
 *      Unless required by applicable law or agreed to in writing, software
 *      distributed under the License is distributed on an "AS IS" BASIS,
 *      WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
 *      See the License for the specific language governing permissions and
 *      limitations under the License.
 */

#include "JavaChecker.h"
#include "Logging.h"

#include <QByteArray>
#include <QProcess>
#include <QProcessEnvironment>
#include <QMap>
#include <QDebug>
#include <QStringList>
#include <utility>

#include "JavaUtils.h"
#include "Commandline.h"

using namespace Qt::StringLiterals;

JavaChecker::JavaChecker(QObject* parent) : QObject(parent)
{
}

void JavaChecker::performCheck()
{
    const QString checker_jar = JavaUtils::getJavaCheckPath();

    if (checker_jar.isEmpty())
    {
        qCDebug(lcJava) << "Java checker library could not be found. Please check "
                    "your installation.";
        // Still report a result, everything waiting on this check would hang
        // otherwise. Queue it, callers don't expect to get the result before
        // performCheck() returns.
        QMetaObject::invokeMethod(this, &JavaChecker::reportMissingChecker,
                                  Qt::QueuedConnection);
        return;
    }

    QStringList args;

    if (process)
    {
        process->disconnect(this);
        process->deleteLater();
    }
    process = new QProcess(this);
    if (m_args.size())
    {
        const auto extra_args = Commandline::splitArgs(m_args);
        args.append(extra_args);
    }
    if (m_minMem != 0)
    {
        args << u"-Xms%1m"_s.arg(m_minMem);
    }
    if (m_maxMem != 0)
    {
        args << u"-Xmx%1m"_s.arg(m_maxMem);
    }
    if (m_permGen != 64)
    {
        args << u"-XX:PermSize=%1m"_s.arg(m_permGen);
    }

    args.append({u"-jar"_s, checker_jar});
    process->setArguments(args);
    process->setProgram(m_path);
    process->setProcessChannelMode(QProcess::SeparateChannels);
    process->setProcessEnvironment(CleanEnviroment());
    qCDebug(lcJava) << "Running java checker:" << m_path << args.join(u" "_s);

    connect(process, &QProcess::finished, this, &JavaChecker::finished);
    connect(process, &QProcess::errorOccurred, this, &JavaChecker::error);
    connect(process, &QProcess::readyReadStandardOutput, this,
            &JavaChecker::stdoutReady);
    connect(process, &QProcess::readyReadStandardError, this,
            &JavaChecker::stderrReady);
    connect(&killTimer, &QTimer::timeout, this, &JavaChecker::timeout);
    killTimer.setSingleShot(true);
    killTimer.start(15000);
    process->start();
}

void JavaChecker::reportMissingChecker()
{
    JavaCheckResult result;
    result.path = m_path;
    result.id = m_id;
    Q_EMIT checkFinished(result);
}

void JavaChecker::stdoutReady()
{
    const QByteArray data = process->readAllStandardOutput();
    QString added = QString::fromLocal8Bit(data);
    added.remove(u'\r');
    m_stdout += added;
}

void JavaChecker::stderrReady()
{
    const QByteArray data = process->readAllStandardError();
    QString added = QString::fromLocal8Bit(data);
    added.remove(u'\r');
    m_stderr += added;
}

void JavaChecker::finished(int exitcode, QProcess::ExitStatus status)
{
    killTimer.stop();
    if (process)
    {
        process->disconnect(this);
        process->deleteLater();
        process = nullptr;
    }

    JavaCheckResult result;
    result.path = m_path;
    result.id = m_id;
    result.errorLog = m_stderr;
    result.outLog = m_stdout;
    qCDebug(lcJava) << "STDOUT" << m_stdout;
    qCWarning(lcJava) << "STDERR" << m_stderr;
    qCDebug(lcJava) << "Java checker finished with status " << status << " exit code "
             << exitcode;

    if (status == QProcess::CrashExit || exitcode != 0)
    {
        result.validity = JavaCheckResult::Validity::Errored;
        Q_EMIT checkFinished(result);
        return;
    }

    QMap<QString, QString> results;

    for (const QStringView raw_line :
         QStringView(m_stdout).tokenize(u'\n', Qt::SkipEmptyParts))
    {
        const QStringView line = raw_line.trimmed();
        // NOTE: workaround for GH-4125, where garbage is getting printed into
        // stdout on bedrock linux
        if (line.contains("/bedrock/strata"_L1))
        {
            continue;
        }

        QStringView key;
        QStringView value;
        int part_count = 0;
        for (const QStringView part : line.tokenize(u'=', Qt::SkipEmptyParts))
        {
            if (part_count == 0)
            {
                key = part;
            }
            else if (part_count == 1)
            {
                value = part;
            }
            ++part_count;
            if (part_count > 2)
            {
                break;
            }
        }
        if (part_count != 2 || key.isEmpty() || value.isEmpty())
        {
            continue;
        }
        results.insert(key.toString(), value.toString());
    }

    if (!results.contains(u"os.arch"_s) || !results.contains(u"java.version"_s) ||
        !results.contains(u"java.vendor"_s))
    {
        result.validity = JavaCheckResult::Validity::ReturnedInvalidData;
        Q_EMIT checkFinished(result);
        return;
    }

    const auto os_arch = results[u"os.arch"_s];
    const auto java_version = results[u"java.version"_s];
    const auto java_vendor = results[u"java.vendor"_s];
    const auto data_model = results.value(u"sun.arch.data.model"_s);
    bool is_64bit = false;
    if (data_model == "64"_L1)
    {
        is_64bit = true;
    }
    else if (data_model == "32"_L1)
    {
        is_64bit = false;
    }
    else
    {
        is_64bit = os_arch == "x86_64"_L1 || os_arch == "amd64"_L1 ||
                   os_arch == "aarch64"_L1 || os_arch == "aarch64_be"_L1 ||
                   os_arch == "arm64"_L1 || os_arch == "ppc64le"_L1 ||
                   os_arch == "ppc64"_L1 || os_arch == "riscv64"_L1 ||
                   os_arch == "riscv64be"_L1 || os_arch == "sparc64"_L1 ||
                   os_arch == "sparcv9"_L1 || os_arch == "mips64el"_L1 ||
                   os_arch == "mips64"_L1 || os_arch == "loongarch64"_L1 ||
                   os_arch == "loongarch64_be"_L1 || os_arch == "s390x"_L1 ||
                   os_arch == "alpha"_L1 || os_arch == "ia64"_L1;
    }

    result.validity = JavaCheckResult::Validity::Valid;
    result.is_64bit = is_64bit;
    result.mojangPlatform = is_64bit ? u"64"_s : u"32"_s;
    result.realPlatform = os_arch;
    result.javaVersion = java_version;
    result.javaVendor = java_vendor;
    qCDebug(lcJava) << "Java checker succeeded.";
    Q_EMIT checkFinished(result);
}

void JavaChecker::error(QProcess::ProcessError err)
{
    if (err == QProcess::FailedToStart)
    {
        qCDebug(lcJava) << "Java checker has failed to start.";
        qCDebug(lcJava) << "Process environment:";
        qCDebug(lcJava) << process->environment();
        qCDebug(lcJava) << "Native environment:";
        qCDebug(lcJava) << QProcessEnvironment::systemEnvironment().toStringList();
        killTimer.stop();
        JavaCheckResult result;
        result.path = m_path;
        result.id = m_id;

        Q_EMIT checkFinished(result);
        return;
    }
}

void JavaChecker::timeout()
{
    // NO MERCY. NO ABUSE.
    if (process)
    {
        qCDebug(lcJava) << "Java checker has been killed by timeout.";
        process->kill();
    }
}

#include "moc_JavaChecker.cpp"
