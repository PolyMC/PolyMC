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

BaseInstance::BaseInstance(SettingsObjectPtr globalSettings,
                           SettingsObjectPtr settings, const QString& rootDir)
    : QObject()
{
    m_settings = settings;
    m_global_settings = globalSettings;
    m_rootDir = rootDir;
    m_id = QFileInfo(m_rootDir).fileName();

    m_settings->registerSetting(u"name"_s, u"Unnamed Instance"_s);
    m_settings->registerSetting(u"iconKey"_s, u"default"_s);
    m_settings->registerSetting(u"notes"_s, u""_s);

    m_settings->registerSetting(u"lastLaunchTime"_s, 0);
    m_settings->registerSetting(u"totalTimePlayed"_s, 0);
    m_settings->registerSetting(u"lastTimePlayed"_s, 0);

    // Game time override
    auto gameTimeOverride =
        m_settings->registerSetting(u"OverrideGameTime"_s, false);
    m_settings->registerOverride(globalSettings->getSetting(u"ShowGameTime"_s),
                                 gameTimeOverride);
    m_settings->registerOverride(globalSettings->getSetting(u"RecordGameTime"_s),
                                 gameTimeOverride);

    // NOTE: Sometimees InstanceType is already registered, as it was used to
    // identify the type of a locally stored instance
    if (!m_settings->getSetting(u"InstanceType"_s))
    {
        m_settings->registerSetting(u"InstanceType"_s, u""_s);
    }

    // Custom Commands
    auto commandSetting = m_settings->registerSetting(
        {u"OverrideCommands"_s, u"OverrideLaunchCmd"_s}, false);
    m_settings->registerOverride(globalSettings->getSetting(u"PreLaunchCommand"_s),
                                 commandSetting);
    m_settings->registerOverride(globalSettings->getSetting(u"WrapperCommand"_s),
                                 commandSetting);
    m_settings->registerOverride(globalSettings->getSetting(u"PostExitCommand"_s),
                                 commandSetting);

    // Console
    auto consoleSetting = m_settings->registerSetting(u"OverrideConsole"_s, false);
    m_settings->registerOverride(globalSettings->getSetting(u"ShowConsole"_s),
                                 consoleSetting);
    m_settings->registerOverride(globalSettings->getSetting(u"AutoCloseConsole"_s),
                                 consoleSetting);
    m_settings->registerOverride(
        globalSettings->getSetting(u"ShowConsoleOnError"_s), consoleSetting);
    m_settings->registerOverride(globalSettings->getSetting(u"LogPrePostOutput"_s),
                                 consoleSetting);

    m_settings->registerPassthrough(
        globalSettings->getSetting(u"ConsoleMaxLines"_s), nullptr);
    m_settings->registerPassthrough(
        globalSettings->getSetting(u"ConsoleOverflowStop"_s), nullptr);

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
                                  const QString& name, const QString& versionId,
                                  const QString& version)
{
    SettingsObject::Lock lock(m_settings);
    m_settings->set(u"ManagedPack"_s, true);
    m_settings->set(u"ManagedPackType"_s, type);
    m_settings->set(u"ManagedPackID"_s, id);
    m_settings->set(u"ManagedPackName"_s, name);
    m_settings->set(u"ManagedPackVersionID"_s, versionId);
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
    auto lineSetting = m_settings->getSetting(u"ConsoleMaxLines"_s);
    bool conversionOk = false;
    int maxLines = lineSetting->get().toInt(&conversionOk);
    if (!conversionOk || maxLines < 1)
    {
        maxLines = lineSetting->defValue().toInt();
        qCWarning(lcLauncher) << "ConsoleMaxLines has nonsensical value, defaulting to"
                   << maxLines;
    }
    return maxLines;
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

void BaseInstance::changeStatus(BaseInstance::Status newStatus)
{
    Status status = currentStatus();
    if (status != newStatus)
    {
        m_status = newStatus;
        Q_EMIT statusChanged(status, newStatus);
    }
}

BaseInstance::Status BaseInstance::currentStatus() const
{
    return m_status;
}

QString BaseInstance::id() const
{
    return m_id;
}

bool BaseInstance::isRunning() const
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
        QDateTime timeEnded = QDateTime::currentDateTime();

        auto s = settings();
        {
            SettingsObject::Lock lock(s);
            qint64 current = s->get(u"totalTimePlayed"_s).toLongLong();
            qint64 elapsed = m_timeStarted.secsTo(timeEnded);
            s->set(u"totalTimePlayed"_s, current + elapsed);
            s->set(u"lastTimePlayed"_s, elapsed);
        }

        Q_EMIT propertiesChanged(this);
    }

    Q_EMIT runningStatusChanged(running);
}

void BaseInstance::setSuspendState(bool can_suspend, bool suspended)
{
    if (can_suspend == m_canSuspend && suspended == m_isSuspended)
    {
        return;
    }

    m_canSuspend = can_suspend;
    m_isSuspended = suspended;
    Q_EMIT suspendStatusChanged();
}

bool BaseInstance::canSuspend() const
{
    return m_canSuspend;
}

bool BaseInstance::isSuspended() const
{
    return m_isSuspended;
}

int64_t BaseInstance::totalTimePlayed() const
{
    qint64 current = m_settings->get(u"totalTimePlayed"_s).toLongLong();
    if (m_isRunning)
    {
        QDateTime timeNow = QDateTime::currentDateTime();
        return current + m_timeStarted.secsTo(timeNow);
    }
    return current;
}

int64_t BaseInstance::lastTimePlayed() const
{
    if (m_isRunning)
    {
        QDateTime timeNow = QDateTime::currentDateTime();
        return m_timeStarted.secsTo(timeNow);
    }
    return m_settings->get(u"lastTimePlayed"_s).toLongLong();
}

void BaseInstance::resetTimePlayed()
{
    auto s = settings();
    SettingsObject::Lock lock(s);
    s->reset(u"totalTimePlayed"_s);
    s->reset(u"lastTimePlayed"_s);
}

QString BaseInstance::instanceType() const
{
    return m_settings->get(u"InstanceType"_s).toString();
}

QString BaseInstance::instanceRoot() const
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

void BaseInstance::setLastLaunch(qint64 val)
{
    // FIXME: if no change, do not set. setting involves saving a file.
    m_settings->set(u"lastLaunchTime"_s, val);
    Q_EMIT propertiesChanged(this);
}

void BaseInstance::setNotes(QString val)
{
    // FIXME: if no change, do not set. setting involves saving a file.
    m_settings->set(u"notes"_s, val);
}

QString BaseInstance::notes() const
{
    return m_settings->get(u"notes"_s).toString();
}

void BaseInstance::setIconKey(QString val)
{
    // FIXME: if no change, do not set. setting involves saving a file.
    m_settings->set(u"iconKey"_s, val);
    Q_EMIT propertiesChanged(this);
}

QString BaseInstance::iconKey() const
{
    return m_settings->get(u"iconKey"_s).toString();
}

void BaseInstance::setName(QString val)
{
    // FIXME: if no change, do not set. setting involves saving a file.
    m_settings->set(u"name"_s, val);
    Q_EMIT propertiesChanged(this);
}

QString BaseInstance::name() const
{
    return m_settings->get(u"name"_s).toString();
}

QString BaseInstance::windowTitle() const
{
    static const QRegularExpression whitespaceRegex(u"\\s+"_s);
    return BuildConfig.LAUNCHER_NAME + u": "_s +
           name().replace(whitespaceRegex, u" "_s);
}

// FIXME: why is this here? move it to MinecraftInstance!!!
QStringList BaseInstance::extraArguments()
{
    return Commandline::splitArgs(settings()->get(u"JvmArgs"_s).toString());
}

LaunchTask* BaseInstance::getLaunchTask() const
{
    return m_launchProcess.get();
}

void BaseInstance::updateRuntimeContext()
{
    // NOOP
}

#include "moc_BaseInstance.cpp"
