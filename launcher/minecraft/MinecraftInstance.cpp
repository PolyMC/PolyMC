// SPDX-License-Identifier: GPL-3.0-only
/*
 *  PolyMC - Minecraft Launcher
 *  Copyright (C) 2022 Sefa Eyeoglu <contact@scrumplex.net>
 *  Copyright (C) 2022 Jamie Mansfield <jmansfield@cadixdev.org>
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

#include "MinecraftInstance.h"
#include "Logging.h"

#include <QDateTime>
#include <QDebug>
#include <QDir>
#include <QFileInfo>
#include <QProcessEnvironment>
#include <QRegularExpression>
#include <QTimeZone>
#include <QVariant>

#include <utility>

#include "Application.h"
#include "BuildConfig.h"
#include "FileSystem.h"
#include "MMCTime.h"
#include "PathMatcher.h"
#include "Version.h"
#include "java/JavaVersion.h"
#include "launch/LaunchTask.h"
#include "minecraft/Component.h"
#include "minecraft/LaunchProfile.h"
#include "minecraft/MinecraftLogParser.h"
#include "minecraft/MinecraftUpdate.h"
#include "minecraft/PackProfile.h"
#include "minecraft/WorldList.h"
#include "minecraft/launch/MinecraftLaunchBuilder.h"
#include "minecraft/mod/Mod.h"
#include "minecraft/mod/ResourceFolderModel.h"
#include "settings/SettingsObject.h"

using namespace Qt::StringLiterals;

InstancePtr MinecraftInstance::createInvalid(SettingsObjectPtr global,
                                             SettingsObjectPtr settings,
                                             const QString& root)
{
    return std::make_shared<MinecraftInstance>(
        std::move(global), std::move(settings), root, false);
}

MinecraftInstance::MinecraftInstance(SettingsObjectPtr global,
                                     SettingsObjectPtr settings,
                                     const QString& root, bool valid)
    : QObject(),
      m_root_dir(root),
      m_id(QFileInfo(root).fileName()),
      m_settings(std::move(settings)),
      m_global_settings(global),
      m_valid(valid),
      m_has_broken_version(!valid),
      m_specific_settings_loaded(!valid)
{
    m_settings->registerSetting(u"name"_s, u"Unnamed Instance"_s);
    m_settings->registerSetting(u"iconKey"_s, u"default"_s);
    m_settings->registerSetting(u"notes"_s, u""_s);

    m_settings->registerSetting(u"lastLaunchTime"_s, 0);
    m_settings->registerSetting(u"totalTimePlayed"_s, 0);
    m_settings->registerSetting(u"lastTimePlayed"_s, 0);

    // Game time override
    m_settings->registerSetting(u"OverrideGameTime"_s, false);
    m_settings->registerOverride(global, u"ShowGameTime"_s,
                                 u"OverrideGameTime"_s);
    m_settings->registerOverride(global, u"RecordGameTime"_s,
                                 u"OverrideGameTime"_s);

    if (!m_settings->contains(u"InstanceType"_s))
    {
        m_settings->registerSetting(u"InstanceType"_s, u""_s);
    }

    // Custom Commands
    m_settings->registerSetting({u"OverrideCommands"_s, u"OverrideLaunchCmd"_s},
                                false);
    m_settings->registerOverride(global, u"PreLaunchCommand"_s,
                                 u"OverrideCommands"_s);
    m_settings->registerOverride(global, u"WrapperCommand"_s,
                                 u"OverrideCommands"_s);
    m_settings->registerOverride(global, u"PostExitCommand"_s,
                                 u"OverrideCommands"_s);

    // Console
    m_settings->registerSetting(u"OverrideConsole"_s, false);
    m_settings->registerOverride(global, u"ShowConsole"_s,
                                 u"OverrideConsole"_s);
    m_settings->registerOverride(global, u"AutoCloseConsole"_s,
                                 u"OverrideConsole"_s);
    m_settings->registerOverride(global, u"ShowConsoleOnError"_s,
                                 u"OverrideConsole"_s);
    m_settings->registerOverride(global, u"LogPrePostOutput"_s,
                                 u"OverrideConsole"_s);

    m_settings->registerPassthrough(global, u"ConsoleMaxLines"_s);
    m_settings->registerPassthrough(global, u"ConsoleOverflowStop"_s);

    // Managed Packs
    m_settings->registerSetting(u"ManagedPack"_s, false);
    m_settings->registerSetting(u"ManagedPackType"_s, u""_s);
    m_settings->registerSetting(u"ManagedPackID"_s, u""_s);
    m_settings->registerSetting(u"ManagedPackName"_s, u""_s);
    m_settings->registerSetting(u"ManagedPackVersionID"_s, u""_s);
    m_settings->registerSetting(u"ManagedPackVersionName"_s, u""_s);
    m_settings->registerSetting(u"ManagedPackSource"_s, u""_s);

    if (m_valid)
    {
        m_components = std::make_unique<PackProfile>(this);
    }
}

MinecraftInstance::~MinecraftInstance() = default;

void MinecraftInstance::saveNow()
{
    if (m_components)
    {
        m_components->saveNow();
    }
}

void MinecraftInstance::invalidate()
{
    changeStatus(Status::Gone);
    qCDebug(lcLauncher) << "Instance" << id() << "has been invalidated.";
}

void MinecraftInstance::changeStatus(Status status)
{
    const Status previous_status = currentStatus();
    if (previous_status != status)
    {
        m_status = status;
        Q_EMIT statusChanged(previous_status, status);
    }
}

MinecraftInstance::Status MinecraftInstance::currentStatus() const noexcept
{
    return m_status;
}

QString MinecraftInstance::id() const
{
    return m_id;
}

bool MinecraftInstance::isRunning() const noexcept
{
    return m_is_running;
}

void MinecraftInstance::setRunning(bool running)
{
    if (running == m_is_running)
    {
        return;
    }

    m_is_running = running;

    if (!m_settings->get(u"RecordGameTime"_s).toBool())
    {
        if (running)
        {
            m_time_started = QDateTime();
        }
        Q_EMIT runningStatusChanged(running);
        return;
    }

    if (running)
    {
        m_time_started = QDateTime::currentDateTime();
    }
    else
    {
        const QDateTime time_ended = QDateTime::currentDateTime();
        const auto instance_settings = settings();
        {
            SettingsObject::Lock lock(instance_settings);
            const qint64 current =
                instance_settings->get(u"totalTimePlayed"_s).toLongLong();
            const qint64 elapsed = m_time_started.secsTo(time_ended);
            instance_settings->set(u"totalTimePlayed"_s, current + elapsed);
            instance_settings->set(u"lastTimePlayed"_s, elapsed);
        }

        Q_EMIT propertiesChanged(this);
    }

    Q_EMIT runningStatusChanged(running);
}

void MinecraftInstance::setSuspendState(bool suspendable, bool suspended)
{
    if (suspendable == m_can_suspend && suspended == m_is_suspended)
    {
        return;
    }

    m_can_suspend = suspendable;
    m_is_suspended = suspended;
    Q_EMIT suspendStatusChanged();
}

bool MinecraftInstance::canSuspend() const noexcept
{
    return m_can_suspend;
}

bool MinecraftInstance::isSuspended() const noexcept
{
    return m_is_suspended;
}

int64_t MinecraftInstance::totalTimePlayed() const
{
    const qint64 current = m_settings->get(u"totalTimePlayed"_s).toLongLong();
    if (m_is_running)
    {
        const QDateTime time_now = QDateTime::currentDateTime();
        return current + m_time_started.secsTo(time_now);
    }
    return current;
}

int64_t MinecraftInstance::lastTimePlayed() const
{
    if (m_is_running)
    {
        const QDateTime time_now = QDateTime::currentDateTime();
        return m_time_started.secsTo(time_now);
    }
    return m_settings->get(u"lastTimePlayed"_s).toLongLong();
}

void MinecraftInstance::resetTimePlayed()
{
    const auto instance_settings = settings();
    SettingsObject::Lock lock(instance_settings);
    instance_settings->reset(u"totalTimePlayed"_s);
    instance_settings->reset(u"lastTimePlayed"_s);
}

QString MinecraftInstance::typeName() const
{
    return m_valid ? u"Minecraft"_s : u"Null"_s;
}

QString MinecraftInstance::instanceRoot() const noexcept
{
    return m_root_dir;
}

QString MinecraftInstance::gameRoot() const
{
    if (!m_valid)
    {
        return instanceRoot();
    }
    const QFileInfo minecraft_dir(
        FS::pathCombine(instanceRoot(), u"minecraft"_s));
    const QFileInfo dot_minecraft_dir(
        FS::pathCombine(instanceRoot(), u".minecraft"_s));

    if (minecraft_dir.exists() && !dot_minecraft_dir.exists())
    {
        return minecraft_dir.filePath();
    }
    return dot_minecraft_dir.filePath();
}

QString MinecraftInstance::binRoot() const
{
    return FS::pathCombine(gameRoot(), u"bin"_s);
}

QString MinecraftInstance::getNativePath() const
{
    return QDir(FS::pathCombine(instanceRoot(), u"natives/"_s)).absolutePath();
}

QString MinecraftInstance::getLocalLibraryPath() const
{
    return QDir(FS::pathCombine(instanceRoot(), u"libraries/"_s))
        .absolutePath();
}

QString MinecraftInstance::jarModsDir() const
{
    return QDir(FS::pathCombine(instanceRoot(), u"jarmods/"_s)).absolutePath();
}

QString MinecraftInstance::modsRoot() const
{
    return m_valid ? FS::pathCombine(gameRoot(), u"mods"_s) : QString();
}

QString MinecraftInstance::coreModsDir() const
{
    return FS::pathCombine(gameRoot(), u"coremods"_s);
}

QString MinecraftInstance::resourcePacksDir() const
{
    return FS::pathCombine(gameRoot(), u"resourcepacks"_s);
}

QString MinecraftInstance::texturePacksDir() const
{
    return FS::pathCombine(gameRoot(), u"texturepacks"_s);
}

QString MinecraftInstance::shaderPacksDir() const
{
    return FS::pathCombine(gameRoot(), u"shaderpacks"_s);
}

QString MinecraftInstance::instanceConfigFolder() const
{
    return m_valid ? FS::pathCombine(gameRoot(), u"config"_s) : instanceRoot();
}

QString MinecraftInstance::libDir() const
{
    return FS::pathCombine(gameRoot(), u"lib"_s);
}

QString MinecraftInstance::worldDir() const
{
    return FS::pathCombine(gameRoot(), u"saves"_s);
}

QString MinecraftInstance::resourcesDir() const
{
    return FS::pathCombine(gameRoot(), u"resources"_s);
}

QDir MinecraftInstance::jarmodsPath() const
{
    return QDir(jarModsDir());
}

QString MinecraftInstance::name() const
{
    return m_settings->get(u"name"_s).toString();
}

bool MinecraftInstance::setName(const QString& value)
{
    const bool saved = m_settings->set(u"name"_s, value);
    Q_EMIT propertiesChanged(this);
    return saved;
}

QString MinecraftInstance::windowTitle() const
{
    static const QRegularExpression whitespace_regex(u"\\s+"_s);
    return BuildConfig.LAUNCHER_NAME + u": "_s +
           name().replace(whitespace_regex, u" "_s);
}

QString MinecraftInstance::iconKey() const
{
    return m_settings->get(u"iconKey"_s).toString();
}

bool MinecraftInstance::setIconKey(const QString& value)
{
    const bool saved = m_settings->set(u"iconKey"_s, value);
    Q_EMIT propertiesChanged(this);
    return saved;
}

QString MinecraftInstance::notes() const
{
    return m_settings->get(u"notes"_s).toString();
}

bool MinecraftInstance::setNotes(const QString& value)
{
    return m_settings->set(u"notes"_s, value);
}

QString MinecraftInstance::getPreLaunchCommand()
{
    return settings()->get(u"PreLaunchCommand"_s).toString();
}

QString MinecraftInstance::getWrapperCommand()
{
    return settings()->get(u"WrapperCommand"_s).toString();
}

QString MinecraftInstance::getPostExitCommand()
{
    return settings()->get(u"PostExitCommand"_s).toString();
}

bool MinecraftInstance::isManagedPack() const
{
    return m_settings->get(u"ManagedPack"_s).toBool();
}

QString MinecraftInstance::getManagedPackType() const
{
    return m_settings->get(u"ManagedPackType"_s).toString();
}

QString MinecraftInstance::getManagedPackID() const
{
    return m_settings->get(u"ManagedPackID"_s).toString();
}

QString MinecraftInstance::getManagedPackName() const
{
    return m_settings->get(u"ManagedPackName"_s).toString();
}

QString MinecraftInstance::getManagedPackVersionID() const
{
    return m_settings->get(u"ManagedPackVersionID"_s).toString();
}

QString MinecraftInstance::getManagedPackVersionName() const
{
    return m_settings->get(u"ManagedPackVersionName"_s).toString();
}

void MinecraftInstance::setManagedPack(const QString& type, const QString& id,
                                       const QString& name,
                                       const QString& versionid,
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

QString MinecraftInstance::getManagedPackSource() const
{
    return m_settings->get(u"ManagedPackSource"_s).toString();
}

void MinecraftInstance::setManagedPackSource(const QString& url)
{
    m_settings->set(u"ManagedPackSource"_s, url);
}

QSet<QString> MinecraftInstance::traits() const
{
    return m_components ? m_components->getProfile()->getTraits()
                        : QSet<QString>{};
}

bool MinecraftInstance::supportsDemo() const
{
    if (!m_components)
    {
        return false;
    }
    if (const auto res = m_components->ensureLoaded(); !res)
    {
        qCWarning(lcMinecraft) << res.error();
    }
    QString mc_version = m_components->getComponentVersion(u"net.minecraft"_s);
    if (mc_version.isEmpty())
    {
        if (const auto* component =
                m_components->getComponent(u"net.minecraft"_s))
        {
            mc_version = component->m_version;
        }
    }
    if (mc_version.isEmpty())
    {
        return false;
    }
    const Version instance_version{mc_version};
    return instance_version >= Version(u"1.3.1"_s);
}

bool MinecraftInstance::supportsQuickPlay() const
{
    if (!m_components)
    {
        return false;
    }
    static const QDateTime quick_play_introduced(QDate(2023, 4, 5), QTime(0, 0),
                                                 QTimeZone::UTC);
    const auto* component = m_components->getComponent(u"net.minecraft"_s);
    if (!component)
    {
        return false;
    }
    const QDateTime release = component->getReleaseDateTime();
    return release.isValid() && release >= quick_play_introduced;
}

qint64 MinecraftInstance::lastLaunch() const
{
    return m_settings->get(u"lastLaunchTime"_s).value<qint64>();
}

void MinecraftInstance::setLastLaunch(qint64 value)
{
    m_settings->set(u"lastLaunchTime"_s, value);
    Q_EMIT propertiesChanged(this);
}

SettingsObjectPtr MinecraftInstance::settings()
{
    loadSpecificSettings();
    return m_settings;
}

bool MinecraftInstance::reloadSettings()
{
    return m_settings->reload();
}

void MinecraftInstance::loadSpecificSettings()
{
    if (!m_valid || m_specific_settings_loaded)
    {
        return;
    }

    // Java Settings
    m_settings->registerSetting(u"OverrideJava"_s, false);
    m_settings->registerSetting(u"OverrideJavaLocation"_s, false);
    m_settings->registerSetting(u"OverrideJavaArgs"_s, false);

    const QStringList java_or_location = {u"OverrideJava"_s,
                                          u"OverrideJavaLocation"_s};
    const QStringList java_or_args = {u"OverrideJava"_s, u"OverrideJavaArgs"_s};

    if (const auto global_settings = globalSettings())
    {
        m_settings->registerOverride(global_settings, u"JavaPath"_s,
                                     java_or_location);
        m_settings->registerOverride(global_settings, u"JvmArgs"_s,
                                     java_or_args);
        m_settings->registerOverride(
            global_settings, u"IgnoreJavaCompatibility"_s, java_or_location);
        m_settings->registerOverride(global_settings, u"IgnoreJavaSecWarn"_s,
                                     java_or_location);

        m_settings->registerPassthrough(global_settings, u"JavaTimestamp"_s,
                                        java_or_location);
        m_settings->registerPassthrough(global_settings, u"JavaVersion"_s,
                                        java_or_location);
        m_settings->registerPassthrough(global_settings, u"JavaArchitecture"_s,
                                        java_or_location);
        m_settings->registerPassthrough(
            global_settings, u"JavaRealArchitecture"_s, java_or_location);
        m_settings->registerPassthrough(global_settings, u"JavaVendor"_s,
                                        java_or_location);

        // Window Size
        m_settings->registerSetting(u"OverrideWindow"_s, false);
        m_settings->registerOverride(global_settings, u"LaunchMaximized"_s,
                                     u"OverrideWindow"_s);
        m_settings->registerOverride(global_settings, u"MinecraftWinWidth"_s,
                                     u"OverrideWindow"_s);
        m_settings->registerOverride(global_settings, u"MinecraftWinHeight"_s,
                                     u"OverrideWindow"_s);

        // Memory
        m_settings->registerSetting(u"OverrideMemory"_s, false);
        m_settings->registerOverride(global_settings, u"MinMemAlloc"_s,
                                     u"OverrideMemory"_s);
        m_settings->registerOverride(global_settings, u"MaxMemAlloc"_s,
                                     u"OverrideMemory"_s);
        m_settings->registerOverride(global_settings, u"PermGen"_s,
                                     u"OverrideMemory"_s);

        // Minecraft launch method
        m_settings->registerSetting(u"OverrideMCLaunchMethod"_s, false);
        m_settings->registerOverride(global_settings, u"MCLaunchMethod"_s,
                                     u"OverrideMCLaunchMethod"_s);

        // Native library workarounds
        m_settings->registerSetting(u"OverrideNativeWorkarounds"_s, false);
        m_settings->registerOverride(global_settings, u"UseNativeOpenAL"_s,
                                     u"OverrideNativeWorkarounds"_s);
        m_settings->registerOverride(global_settings, u"CustomOpenALPath"_s,
                                     u"OverrideNativeWorkarounds"_s);
        m_settings->registerOverride(global_settings, u"UseNativeGLFW"_s,
                                     u"OverrideNativeWorkarounds"_s);
        m_settings->registerOverride(global_settings, u"CustomGLFWPath"_s,
                                     u"OverrideNativeWorkarounds"_s);
        m_settings->registerOverride(global_settings, u"UseNativeSDL"_s,
                                     u"OverrideNativeWorkarounds"_s);
        m_settings->registerOverride(global_settings, u"CustomSDLPath"_s,
                                     u"OverrideNativeWorkarounds"_s);

        // Performance related options
        m_settings->registerSetting(u"OverridePerformance"_s, false);
        m_settings->registerOverride(global_settings, u"EnableFeralGamemode"_s,
                                     u"OverridePerformance"_s);
        m_settings->registerOverride(global_settings, u"EnableMangoHud"_s,
                                     u"OverridePerformance"_s);
        m_settings->registerOverride(global_settings, u"UseDiscreteGpu"_s,
                                     u"OverridePerformance"_s);
        m_settings->registerOverride(global_settings, u"UseZink"_s,
                                     u"OverridePerformance"_s);

        // Miscellaneous
        m_settings->registerSetting(u"OverrideMiscellaneous"_s, false);
        m_settings->registerOverride(global_settings, u"CloseAfterLaunch"_s,
                                     u"OverrideMiscellaneous"_s);
        m_settings->registerOverride(global_settings, u"QuitAfterGameStop"_s,
                                     u"OverrideMiscellaneous"_s);

        // Alternative Yggdrasil agent
        m_settings->registerSetting(u"OverrideAgent"_s, false);
        m_settings->registerOverride(global_settings, u"UseLoki"_s,
                                     u"OverrideAgent"_s);

        m_settings->set(u"InstanceType"_s, u"OneSix"_s);
    }

    // Join server on launch, this does not have a global override
    m_settings->registerSetting(u"JoinServerOnLaunch"_s, false);
    m_settings->registerSetting(u"JoinServerOnLaunchAddress"_s, u""_s);

    // Account override
    m_settings->registerSetting(u"OverrideAccount"_s, false);
    m_settings->registerSetting(u"OverrideAccountProfileId"_s, u""_s);

    qCDebug(lcMinecraft) << "Instance-type specific settings were loaded!";
    m_specific_settings_loaded = true;
    updateRuntimeContext();
}

QString MinecraftInstance::javaPath()
{
    if (!m_runtime_java_path.isEmpty())
    {
        return m_runtime_java_path;
    }
    return settings()->get(u"JavaPath"_s).toString();
}

JavaVersion MinecraftInstance::getJavaVersion()
{
    return JavaVersion(settings()->get(u"JavaVersion"_s).toString());
}

void MinecraftInstance::updateRuntimeContext()
{
    if (!m_valid)
    {
        return;
    }
    m_runtime_context.updateFromInstanceSettings(m_settings);
    if (m_components)
    {
        m_components->invalidateLaunchProfile();
    }
}

bool MinecraftInstance::canLaunch() const noexcept
{
    return m_valid && !hasVersionBroken() && !isRunning();
}

int MinecraftInstance::getConsoleMaxLines() const
{
    bool conversion_ok = false;
    int max_lines = m_settings->get(u"ConsoleMaxLines"_s).toInt(&conversion_ok);
    if (!conversion_ok || max_lines < 1)
    {
        max_lines = m_settings->defaultValue(u"ConsoleMaxLines"_s).toInt();
        qCWarning(lcLauncher)
            << "ConsoleMaxLines has nonsensical value, defaulting to"
            << max_lines;
    }
    return max_lines;
}

bool MinecraftInstance::shouldStopOnConsoleOverflow() const
{
    return m_settings->get(u"ConsoleOverflowStop"_s).toBool();
}

void MinecraftInstance::iconUpdated(const QString& key)
{
    if (iconKey() == key)
    {
        Q_EMIT propertiesChanged(this);
    }
}

QStringList MinecraftInstance::getClassPath()
{
    if (!m_components)
    {
        return {};
    }
    QStringList jars;
    QStringList native_jars;
    const auto profile = m_components->getProfile();
    profile->getLibraryFiles(runtimeContext(), jars, native_jars,
                             getLocalLibraryPath(), binRoot());
    return jars;
}

QString MinecraftInstance::getMainClass() const
{
    return m_components ? m_components->getProfile()->getMainClass()
                        : QString();
}

QStringList MinecraftInstance::getNativeJars()
{
    if (!m_components)
    {
        return {};
    }
    QStringList jars;
    QStringList native_jars;
    const auto profile = m_components->getProfile();
    profile->getLibraryFiles(runtimeContext(), jars, native_jars,
                             getLocalLibraryPath(), binRoot());
    return native_jars;
}

QStringList MinecraftInstance::javaArguments()
{
    return m_valid ? MinecraftLaunchBuilder::javaArguments(
                         *this, m_yggdrasil_javaagent)
                   : QStringList{};
}

QProcessEnvironment MinecraftInstance::createEnvironment()
{
    return m_valid ? MinecraftLaunchBuilder::createEnvironment(*this)
                   : QProcessEnvironment{};
}

QProcessEnvironment MinecraftInstance::createLaunchEnvironment()
{
    return m_valid ? MinecraftLaunchBuilder::createLaunchEnvironment(*this)
                   : QProcessEnvironment{};
}

QStringList MinecraftInstance::processMinecraftArgs(
    AuthSessionPtr session, MinecraftServerTargetPtr target) const
{
    return m_valid ? MinecraftLaunchBuilder::processMinecraftArgs(
                         *this, std::move(session), std::move(target))
                   : QStringList{};
}

QString MinecraftInstance::createLaunchScript(AuthSessionPtr session,
                                              MinecraftServerTargetPtr target)
{
    return m_valid ? MinecraftLaunchBuilder::createLaunchScript(
                         *this, std::move(session), std::move(target))
                   : QString{};
}

QStringList MinecraftInstance::verboseDescription(
    MinecraftServerTargetPtr target)
{
    if (!m_valid)
    {
        return {u"Null instance - placeholder."_s};
    }
    return MinecraftLaunchBuilder::verboseDescription(*this, std::move(target));
}

PathMatcher MinecraftInstance::getLogFileMatcher()
{
    return m_valid ? MinecraftLogParser::logFileMatcher() : PathMatcher{};
}

QString MinecraftInstance::getLogFileRoot()
{
    return m_valid ? gameRoot() : instanceRoot();
}

QString MinecraftInstance::getStatusbarDescription()
{
    if (!m_valid)
    {
        return tr("Unknown instance type");
    }

    if (const auto res = m_components->ensureLoaded(); !res)
    {
        qCWarning(lcMinecraft) << res.error();
    }
    const QString minecraft_version =
        m_components->getComponentVersion(u"net.minecraft"_s);

    QString description;
    description.append(tr("Minecraft %1").arg(minecraft_version));
    if (m_settings->get(u"ShowGameTime"_s).toBool())
    {
        if (lastTimePlayed() > 0)
        {
            description.append(
                tr(", last played for %1")
                    .arg(Time::prettifyDuration(lastTimePlayed())));
        }

        if (totalTimePlayed() > 0)
        {
            description.append(
                tr(", total played for %1")
                    .arg(Time::prettifyDuration(totalTimePlayed())));
        }
    }
    if (hasCrashed())
    {
        description.append(tr(", has crashed."));
    }
    return description;
}

Task::Ptr MinecraftInstance::createUpdateTask(Net::Mode mode)
{
    if (!m_valid)
    {
        return nullptr;
    }
    updateRuntimeContext();
    switch (mode)
    {
        case Net::Mode::Offline:
            return Task::Ptr(
                new MinecraftUpdate(this, MinecraftUpdate::Part::Components,
                                    MinecraftUpdate::ComponentMode::Offline));
        case Net::Mode::Online:
            return Task::Ptr(new MinecraftUpdate(this));
    }
    return nullptr;
}

LaunchTask* MinecraftInstance::createLaunchTask(AuthSessionPtr session,
                                                MinecraftServerTargetPtr target)
{
    if (!m_valid)
    {
        return nullptr;
    }
    m_launch_process = MinecraftLaunchBuilder::buildLaunchTask(
        *this, std::move(session), std::move(target), m_yggdrasil_javaagent);
    Q_EMIT launchTaskChanged(m_launch_process.get());
    return m_launch_process.get();
}

LaunchTask* MinecraftInstance::getLaunchTask() const noexcept
{
    return m_launch_process.get();
}

void MinecraftInstance::clearLaunchTask()
{
    if (isRunning() || !m_launch_process)
    {
        return;
    }
    auto old_task = std::move(m_launch_process);
    Q_EMIT launchTaskChanged(nullptr);
    old_task->clearLog();
}

ResourceFolderModel* MinecraftInstance::loaderModList() const
{
    if (!m_loader_mod_list)
    {
        const bool is_indexed =
            !APPLICATION->settings()->get(u"ModMetadataDisabled"_s).toBool();
        const bool read_only = m_settings && m_settings->isReadOnly();
        m_loader_mod_list = std::make_unique<ResourceFolderModel>(
            modsRoot(), ResourceFolderModel::Kind::Mod, is_indexed, nullptr,
            read_only);
        m_loader_mod_list->disableInteraction(isRunning());
        connect(this, &MinecraftInstance::runningStatusChanged,
                m_loader_mod_list.get(),
                &ResourceFolderModel::disableInteraction);
    }
    return m_loader_mod_list.get();
}

ResourceFolderModel* MinecraftInstance::coreModList() const
{
    if (!m_core_mod_list)
    {
        const bool is_indexed =
            !APPLICATION->settings()->get(u"ModMetadataDisabled"_s).toBool();
        const bool read_only = m_settings && m_settings->isReadOnly();
        m_core_mod_list = std::make_unique<ResourceFolderModel>(
            coreModsDir(), ResourceFolderModel::Kind::Mod, is_indexed, nullptr,
            read_only);
        m_core_mod_list->disableInteraction(isRunning());
        connect(this, &MinecraftInstance::runningStatusChanged,
                m_core_mod_list.get(),
                &ResourceFolderModel::disableInteraction);
    }
    return m_core_mod_list.get();
}

ResourceFolderModel* MinecraftInstance::resourcePackList() const
{
    if (!m_resource_pack_list)
    {
        const bool read_only = m_settings && m_settings->isReadOnly();
        m_resource_pack_list = std::make_unique<ResourceFolderModel>(
            resourcePacksDir(), ResourceFolderModel::Kind::ResourcePack, true,
            nullptr, read_only);
        m_resource_pack_list->enableAdding(true);
        m_resource_pack_list->disableInteraction(isRunning());
        connect(this, &MinecraftInstance::runningStatusChanged,
                m_resource_pack_list.get(),
                &ResourceFolderModel::disableInteraction);
    }
    return m_resource_pack_list.get();
}

ResourceFolderModel* MinecraftInstance::texturePackList() const
{
    if (!m_texture_pack_list)
    {
        const bool read_only = m_settings && m_settings->isReadOnly();
        m_texture_pack_list = std::make_unique<ResourceFolderModel>(
            texturePacksDir(), ResourceFolderModel::Kind::TexturePack, false,
            nullptr, read_only);
        m_texture_pack_list->enableAdding(true);
        m_texture_pack_list->disableInteraction(isRunning());
        connect(this, &MinecraftInstance::runningStatusChanged,
                m_texture_pack_list.get(),
                &ResourceFolderModel::disableInteraction);
    }
    return m_texture_pack_list.get();
}

ResourceFolderModel* MinecraftInstance::shaderPackList() const
{
    if (!m_shader_pack_list)
    {
        const bool read_only = m_settings && m_settings->isReadOnly();
        m_shader_pack_list = std::make_unique<ResourceFolderModel>(
            shaderPacksDir(), ResourceFolderModel::Kind::ShaderPack, true,
            nullptr, read_only);
        m_shader_pack_list->enableAdding(true);
        m_shader_pack_list->disableInteraction(isRunning());
        connect(this, &MinecraftInstance::runningStatusChanged,
                m_shader_pack_list.get(),
                &ResourceFolderModel::disableInteraction);
    }
    return m_shader_pack_list.get();
}

WorldList* MinecraftInstance::worldList() const
{
    if (!m_world_list)
    {
        const bool read_only = m_settings && m_settings->isReadOnly();
        m_world_list = std::make_unique<WorldList>(worldDir(), read_only);
    }
    return m_world_list.get();
}

bool MinecraftInstance::hasJarMods() const
{
    if (!m_components)
    {
        return false;
    }
    const auto profile = m_components->getProfile();
    for (const auto& jar_mod : profile->getJarMods())
    {
        QStringList jar;
        QStringList temp1;
        QStringList temp2;
        QStringList temp3;
        jar_mod->getApplicableFiles(runtimeContext(), jar, temp1, temp2, temp3,
                                    jarmodsPath().absolutePath());
        if (!jar.isEmpty())
        {
            return true;
        }
    }
    return false;
}

std::vector<unique_qobject_ptr<Mod>> MinecraftInstance::getJarMods() const
{
    std::vector<unique_qobject_ptr<Mod>> mods;
    if (!m_components)
    {
        return mods;
    }
    const auto profile = m_components->getProfile();
    for (const auto& jar_mod : profile->getJarMods())
    {
        QStringList jar;
        QStringList temp1;
        QStringList temp2;
        QStringList temp3;
        jar_mod->getApplicableFiles(runtimeContext(), jar, temp1, temp2, temp3,
                                    jarmodsPath().absolutePath());
        if (jar.isEmpty())
        {
            continue;
        }
        mods.push_back(makeUniqueQObjectPtr<Mod>(QFileInfo(jar[0])));
    }
    return mods;
}

#include "moc_MinecraftInstance.cpp"
