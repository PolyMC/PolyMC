// SPDX-License-Identifier: GPL-3.0-only
/*
 *  PolyMC - Minecraft Launcher
 *  Copyright (C) 2022 Sefa Eyeoglu <contact@scrumplex.net>
 *  Copyright (c) 2022 Jamie Mansfield <jmansfield@cadixdev.org>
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

#include "BaseInstance.h"
#include "Logging.h"

#include <QFileInfo>
#include <QDebug>
#include <QRegularExpression>

#include "settings/Setting.h"

#include "Commandline.h"
#include "BuildConfig.h"
#include "launch/LaunchTask.h"

using namespace Qt::StringLiterals;

BaseInstance::~BaseInstance() = default;

BaseInstance::BaseInstance(SettingsObjectPtr global,
                           SettingsObjectPtr settings, const QString& root)
    : QObject()
{
    m_settings = settings;
    m_global_settings = global;
    m_rootDir = root;
    m_id = QFileInfo(m_rootDir).fileName();

    m_settings->registerSetting(u"name"_s, u"Unnamed Instance"_s);
    m_settings->registerSetting(u"iconKey"_s, u"default"_s);
    m_settings->registerSetting(u"notes"_s, u""_s);

    m_settings->registerSetting(u"lastLaunchTime"_s, 0);
    m_settings->registerSetting(u"totalTimePlayed"_s, 0);
    m_settings->registerSetting(u"lastTimePlayed"_s, 0);

    // Game time override
    const auto game_time_override =
        m_settings->registerSetting(u"OverrideGameTime"_s, false);
    m_settings->registerOverride(global->getSetting(u"ShowGameTime"_s),
                                 game_time_override);
    m_settings->registerOverride(global->getSetting(u"RecordGameTime"_s),
                                 game_time_override);

    // NOTE: Sometimees InstanceType is already registered, as it was used to
    // identify the type of a locally stored instance
    if (!m_settings->getSetting(u"InstanceType"_s))
    {
        m_settings->registerSetting(u"InstanceType"_s, u""_s);
    }

    // Custom Commands
    const auto command_setting = m_settings->registerSetting(
        {u"OverrideCommands"_s, u"OverrideLaunchCmd"_s}, false);
    m_settings->registerOverride(global->getSetting(u"PreLaunchCommand"_s),
                                 command_setting);
    m_settings->registerOverride(global->getSetting(u"WrapperCommand"_s),
                                 command_setting);
    m_settings->registerOverride(global->getSetting(u"PostExitCommand"_s),
                                 command_setting);

    // Console
    const auto console_setting =
        m_settings->registerSetting(u"OverrideConsole"_s, false);
    m_settings->registerOverride(global->getSetting(u"ShowConsole"_s),
                                 console_setting);
    m_settings->registerOverride(global->getSetting(u"AutoCloseConsole"_s),
                                 console_setting);
    m_settings->registerOverride(global->getSetting(u"ShowConsoleOnError"_s),
                                 console_setting);
    m_settings->registerOverride(global->getSetting(u"LogPrePostOutput"_s),
                                 console_setting);

    m_settings->registerPassthrough(global->getSetting(u"ConsoleMaxLines"_s),
                                    nullptr);
    m_settings->registerPassthrough(
        global->getSetting(u"ConsoleOverflowStop"_s), nullptr);

    // Managed Packs
    m_settings->registerSetting(u"ManagedPack"_s, false);
    m_settings->registerSetting(u"ManagedPackType"_s, u""_s);
    m_settings->registerSetting(u"ManagedPackID"_s, u""_s);
    m_settings->registerSetting(u"ManagedPackName"_s, u""_s);
    m_settings->registerSetting(u"ManagedPackVersionID"_s, u""_s);
    m_settings->registerSetting(u"ManagedPackVersionName"_s, u""_s);
    m_settings->registerSetting(u"ManagedPackSource"_s, u""_s);
}

QString BaseInstance::getPreLaunchCommand()
{
    return settings()->get(u"PreLaunchCommand"_s).toString();
}

QString BaseInstance::getWrapperCommand()
{
    return settings()->get(u"WrapperCommand"_s).toString();
}

QString BaseInstance::getPostExitCommand()
{
    return settings()->get(u"PostExitCommand"_s).toString();
}

bool BaseInstance::isManagedPack() const
{
    return m_settings->get(u"ManagedPack"_s).toBool();
}

QString BaseInstance::getManagedPackType() const
{
    return m_settings->get(u"ManagedPackType"_s).toString();
}

QString BaseInstance::getManagedPackID() const
{
    return m_settings->get(u"ManagedPackID"_s).toString();
}

QString BaseInstance::getManagedPackName() const
{
    return m_settings->get(u"ManagedPackName"_s).toString();
}

QString BaseInstance::getManagedPackVersionID() const
{
    return m_settings->get(u"ManagedPackVersionID"_s).toString();
}

QString BaseInstance::getManagedPackVersionName() const
{
    return m_settings->get(u"ManagedPackVersionName"_s).toString();
}

void BaseInstance::setManagedPack(const QString& type, const QString& id,
                                  const QString& name, const QString& versionid,
                                  const QString& version)
{
    SettingsObject::Lock lock(m_settings);
    m_settings->set(u"ManagedPack"_s, true);
    m_settings->set(u"ManagedPackType"_s, type);
    m_settings->set(u"ManagedPackID"_s, id);
    m_settings->set(u"ManagedPackName"_s, name);
    m_settings->set(u"ManagedPackVersionID"_s, versionid);
    m_settings->set(u"ManagedPackVersionName"_s, version);
}

QString BaseInstance::getManagedPackSource() const
{
    return m_settings->get(u"ManagedPackSource"_s).toString();
}

void BaseInstance::setManagedPackSource(const QString& url)
{
    m_settings->set(u"ManagedPackSource"_s, url);
}

int BaseInstance::getConsoleMaxLines() const
{
    const auto line_setting = m_settings->getSetting(u"ConsoleMaxLines"_s);
    bool conversion_ok = false;
    int max_lines = line_setting->get().toInt(&conversion_ok);
    if (!conversion_ok || max_lines < 1)
    {
        max_lines = line_setting->defValue().toInt();
        qCWarning(lcLauncher)
            << "ConsoleMaxLines has nonsensical value, defaulting to"
            << max_lines;
    }
    return max_lines;
}

bool BaseInstance::shouldStopOnConsoleOverflow() const
{
    return m_settings->get(u"ConsoleOverflowStop"_s).toBool();
}

void BaseInstance::iconUpdated(QString key)
{
    if (iconKey() == key)
    {
        Q_EMIT propertiesChanged(this);
    }
}

void BaseInstance::invalidate()
{
    changeStatus(Status::Gone);
    qCDebug(lcLauncher) << "Instance" << id() << "has been invalidated.";
}

void BaseInstance::changeStatus(BaseInstance::Status status)
{
    const Status previous_status = currentStatus();
    if (previous_status != status)
    {
        m_status = status;
        Q_EMIT statusChanged(previous_status, status);
    }
}

BaseInstance::Status BaseInstance::currentStatus() const noexcept
{
    return m_status;
}

QString BaseInstance::id() const
{
    return m_id;
}

bool BaseInstance::isRunning() const noexcept
{
    return m_isRunning;
}

void BaseInstance::setRunning(bool running)
{
    if (running == m_isRunning)
    {
        return;
    }

    m_isRunning = running;

    if (!m_settings->get(u"RecordGameTime"_s).toBool())
    {
        if (running)
        {
            m_timeStarted = QDateTime();
        }
        Q_EMIT runningStatusChanged(running);
        return;
    }

    if (running)
    {
        m_timeStarted = QDateTime::currentDateTime();
    }
    else
    {
        const QDateTime time_ended = QDateTime::currentDateTime();

        const auto instance_settings = settings();
        {
            SettingsObject::Lock lock(instance_settings);
            const qint64 current =
                instance_settings->get(u"totalTimePlayed"_s).toLongLong();
            const qint64 elapsed = m_timeStarted.secsTo(time_ended);
            instance_settings->set(u"totalTimePlayed"_s, current + elapsed);
            instance_settings->set(u"lastTimePlayed"_s, elapsed);
        }

        Q_EMIT propertiesChanged(this);
    }

    Q_EMIT runningStatusChanged(running);
}

void BaseInstance::setSuspendState(bool suspendable, bool suspended)
{
    if (suspendable == m_canSuspend && suspended == m_isSuspended)
    {
        return;
    }

    m_canSuspend = suspendable;
    m_isSuspended = suspended;
    Q_EMIT suspendStatusChanged();
}

bool BaseInstance::canSuspend() const noexcept
{
    return m_canSuspend;
}

bool BaseInstance::isSuspended() const noexcept
{
    return m_isSuspended;
}

int64_t BaseInstance::totalTimePlayed() const
{
    const qint64 current = m_settings->get(u"totalTimePlayed"_s).toLongLong();
    if (m_isRunning)
    {
        const QDateTime time_now = QDateTime::currentDateTime();
        return current + m_timeStarted.secsTo(time_now);
    }
    return current;
}

int64_t BaseInstance::lastTimePlayed() const
{
    if (m_isRunning)
    {
        const QDateTime time_now = QDateTime::currentDateTime();
        return m_timeStarted.secsTo(time_now);
    }
    return m_settings->get(u"lastTimePlayed"_s).toLongLong();
}

void BaseInstance::resetTimePlayed()
{
    const auto instance_settings = settings();
    SettingsObject::Lock lock(instance_settings);
    instance_settings->reset(u"totalTimePlayed"_s);
    instance_settings->reset(u"lastTimePlayed"_s);
}

QString BaseInstance::instanceType() const
{
    return m_settings->get(u"InstanceType"_s).toString();
}

QString BaseInstance::instanceRoot() const noexcept
{
    return m_rootDir;
}

SettingsObjectPtr BaseInstance::settings()
{
    loadSpecificSettings();

    return m_settings;
}

QString BaseInstance::javaPath()
{
    if (!m_runtimeJavaPath.isEmpty())
    {
        return m_runtimeJavaPath;
    }
    return settings()->get(u"JavaPath"_s).toString();
}

bool BaseInstance::canLaunch() const
{
    return (!hasVersionBroken() && !isRunning());
}

bool BaseInstance::reloadSettings()
{
    return m_settings->reload();
}

qint64 BaseInstance::lastLaunch() const
{
    return m_settings->get(u"lastLaunchTime"_s).value<qint64>();
}

void BaseInstance::setLastLaunch(qint64 value)
{
    // FIXME: if no change, do not set. setting involves saving a file.
    m_settings->set(u"lastLaunchTime"_s, value);
    Q_EMIT propertiesChanged(this);
}

void BaseInstance::setNotes(const QString& value)
{
    // FIXME: if no change, do not set. setting involves saving a file.
    m_settings->set(u"notes"_s, value);
}

QString BaseInstance::notes() const
{
    return m_settings->get(u"notes"_s).toString();
}

void BaseInstance::setIconKey(const QString& value)
{
    // FIXME: if no change, do not set. setting involves saving a file.
    m_settings->set(u"iconKey"_s, value);
    Q_EMIT propertiesChanged(this);
}

QString BaseInstance::iconKey() const
{
    return m_settings->get(u"iconKey"_s).toString();
}

void BaseInstance::setName(const QString& value)
{
    // FIXME: if no change, do not set. setting involves saving a file.
    m_settings->set(u"name"_s, value);
    Q_EMIT propertiesChanged(this);
}

QString BaseInstance::name() const
{
    return m_settings->get(u"name"_s).toString();
}

QString BaseInstance::windowTitle() const
{
    static const QRegularExpression whitespace_regex(u"\\s+"_s);
    return BuildConfig.LAUNCHER_NAME + u": "_s +
           name().replace(whitespace_regex, u" "_s);
}

// FIXME: why is this here? move it to MinecraftInstance!!!
QStringList BaseInstance::extraArguments()
{
    return Commandline::splitArgs(settings()->get(u"JvmArgs"_s).toString());
}

LaunchTask* BaseInstance::getLaunchTask() const noexcept
{
    return m_launchProcess.get();
}

void BaseInstance::updateRuntimeContext()
{
    // NOOP
}

#include "moc_BaseInstance.cpp"
