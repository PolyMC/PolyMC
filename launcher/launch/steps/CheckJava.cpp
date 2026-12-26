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

#include "CheckJava.h"
#include "java/JavaUtils.h"
#include <launch/LaunchTask.h>
#include <FileSystem.h>
#include <QStandardPaths>
#include <QFileInfo>

using namespace Qt::StringLiterals;

void CheckJava::executeTask()
{
    auto instance = m_parent->instance();
    auto settings = instance->settings();
    m_javaPath = FS::resolveExecutable(instance->javaPath());

    const QString real_java_path = QStandardPaths::findExecutable(m_javaPath);
    if (real_java_path.isEmpty())
    {
        if (settings->get(u"OverrideJava"_s).toBool() ||
            settings->get(u"OverrideJavaLocation"_s).toBool())
        {
            Q_EMIT logLine(
                u"The java binary \"%1\" couldn't be found. Please fix "
                        "the java path "
                        "override in the instance's settings or disable it."_s
                    .arg(m_javaPath),
                MessageLevel::Warning);
        }
        else
        {
            Q_EMIT logLine(u"The java binary \"%1\" couldn't be found. "
                                 "Please set up java in "
                                 "the settings."_s
                             .arg(m_javaPath),
                         MessageLevel::Warning);
        }
        emitFailed(u"Java path is not valid."_s);
        return;
    }
    else
    {
        Q_EMIT logLine(u"Java path is:\n"_s + m_javaPath + u"\n\n"_s,
                     MessageLevel::Launcher);
    }

    if (JavaUtils::getJavaCheckPath().isEmpty())
    {
        const char* reason = QT_TR_NOOP(
            "Java checker library could not be found. Please check your "
            "installation.");
        Q_EMIT logLine(tr(reason), MessageLevel::Fatal);
        emitFailed(tr(reason));
        return;
    }

    const QFileInfo java_info(real_java_path);
    const qlonglong java_unix_time =
        java_info.lastModified().toMSecsSinceEpoch();
    const auto stored_unix_time =
        settings->get(u"JavaTimestamp"_s).toLongLong();
    const auto stored_architecture =
        settings->get(u"JavaArchitecture"_s).toString();
    const auto stored_real_architecture =
        settings->get(u"JavaRealArchitecture"_s).toString();
    const auto stored_version = settings->get(u"JavaVersion"_s).toString();
    const auto stored_vendor = settings->get(u"JavaVendor"_s).toString();
    m_javaUnixTime = java_unix_time;
    // if timestamps are not the same, or something is missing, check!
    if (java_unix_time != stored_unix_time || stored_version.isEmpty() ||
        stored_architecture.isEmpty() || stored_real_architecture.isEmpty() ||
        stored_vendor.isEmpty())
    {
        m_JavaChecker.reset(new JavaChecker());
        Q_EMIT logLine(u"Checking Java version..."_s,
                     MessageLevel::Launcher);
        connect(m_JavaChecker.get(), &JavaChecker::checkFinished, this,
                &CheckJava::checkJavaFinished);
        m_JavaChecker->m_path = real_java_path;
        m_JavaChecker->performCheck();
        return;
    }
    else
    {
        printJavaInfo(stored_version, stored_architecture,
                      stored_real_architecture, stored_vendor);
    }
    emitSucceeded();
}

void CheckJava::checkJavaFinished(const JavaCheckResult& result)
{
    switch (result.validity)
    {
        case JavaCheckResult::Validity::Errored:
        {
            // Error message displayed if java can't start
            Q_EMIT logLine(u"Could not start java:"_s, MessageLevel::Error);
            Q_EMIT logLines(result.errorLog.split(u'\n'), MessageLevel::Error);
            Q_EMIT logLine(u"\nCheck your Java settings."_s,
                         MessageLevel::Launcher);
            emitFailed(u"Could not start java!"_s);
            return;
        }
        case JavaCheckResult::Validity::ReturnedInvalidData:
        {
            Q_EMIT logLine(u"Java checker returned some invalid data we "
                                 "don't understand:"_s,
                         MessageLevel::Error);
            Q_EMIT logLines(result.outLog.split(u'\n'), MessageLevel::Warning);
            Q_EMIT logLine(u"\nMinecraft might not start properly."_s,
                         MessageLevel::Launcher);
            emitSucceeded();
            return;
        }
        case JavaCheckResult::Validity::Valid:
        {
            auto instance = m_parent->instance();
            printJavaInfo(result.javaVersion.toString(), result.mojangPlatform,
                          result.realPlatform, result.javaVendor);
            instance->settings()->set(u"JavaVersion"_s,
                                      result.javaVersion.toString());
            instance->settings()->set(u"JavaArchitecture"_s,
                                      result.mojangPlatform);
            instance->settings()->set(u"JavaRealArchitecture"_s,
                                      result.realPlatform);
            instance->settings()->set(u"JavaVendor"_s, result.javaVendor);
            instance->settings()->set(u"JavaTimestamp"_s, m_javaUnixTime);
            // the libraries are picked for this architecture after this step
            instance->updateRuntimeContext();
            emitSucceeded();
            return;
        }
    }
}

void CheckJava::printJavaInfo(const QString& version,
                              const QString& architecture,
                              const QString& platform, const QString& vendor)
{
    Q_EMIT logLine(
        u"Java is version %1, using %2 (%3) architecture, from %4.\n\n"_s
            .arg(version, architecture, platform, vendor),
        MessageLevel::Launcher);
}

#include "moc_CheckJava.cpp"
