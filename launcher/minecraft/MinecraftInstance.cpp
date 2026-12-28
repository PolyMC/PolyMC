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
#include "settings/Setting.h"
#include "settings/SettingsObject.h"

using namespace Qt::StringLiterals;

// Keeps deprecated old settings compatible: resolves to true if either setting
// is true.
class OrSetting : public Setting
{
    Q_OBJECT
public:
    OrSetting(const QString& id, std::shared_ptr<Setting> a,
              std::shared_ptr<Setting> b)
        : Setting({id}, false), m_a(std::move(a)), m_b(std::move(b))
    {
    }
    QVariant get() const override
    {
        return m_a->get().toBool() || m_b->get().toBool();
    }
    void reset() override
    {
    }
    void set(const QVariant& /*value*/) override
    {
    }

private:
    std::shared_ptr<Setting> m_a;
    std::shared_ptr<Setting> m_b;
};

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
    const auto game_time_override =
        m_settings->registerSetting(u"OverrideGameTime"_s, false);
    m_settings->registerOverride(global->getSetting(u"ShowGameTime"_s),
                                 game_time_override);
    m_settings->registerOverride(global->getSetting(u"RecordGameTime"_s),
                                 game_time_override);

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

QString MinecraftInstance::instanceType() const
{
    return m_settings->get(u"InstanceType"_s).toString();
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

QString MinecraftInstance::modsCacheLocation() const
{
    return FS::pathCombine(instanceRoot(), u"mods.cache"_s);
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

QDir MinecraftInstance::librariesPath() const
{
    return QDir::current().absoluteFilePath(u"libraries"_s);
}

QDir MinecraftInstance::jarmodsPath() const
{
    return QDir(jarModsDir());
}

QDir MinecraftInstance::versionsPath() const
{
    return QDir::current().absoluteFilePath(u"versions"_s);
}

QString MinecraftInstance::name() const
{
    return m_settings->get(u"name"_s).toString();
}

void MinecraftInstance::setName(const QString& value)
{
    m_settings->set(u"name"_s, value);
    Q_EMIT propertiesChanged(this);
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

void MinecraftInstance::setIconKey(const QString& value)
{
    m_settings->set(u"iconKey"_s, value);
    Q_EMIT propertiesChanged(this);
}

QString MinecraftInstance::notes() const
{
    return m_settings->get(u"notes"_s).toString();
}

void MinecraftInstance::setNotes(const QString& value)
{
    m_settings->set(u"notes"_s, value);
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
    const Version instance_version{
        m_components->getComponentVersion(u"net.minecraft"_s)};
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
    return component &&
           component->getReleaseDateTime() >= quick_play_introduced;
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
    const auto java_override =
        m_settings->registerSetting(u"OverrideJava"_s, false);
    const auto location_override =
        m_settings->registerSetting(u"OverrideJavaLocation"_s, false);
    const auto args_override =
        m_settings->registerSetting(u"OverrideJavaArgs"_s, false);

    // combinations
    const auto java_or_location = std::make_shared<OrSetting>(
        u"JavaOrLocationOverride"_s, java_override, location_override);
    const auto java_or_args = std::make_shared<OrSetting>(
        u"JavaOrArgsOverride"_s, java_override, args_override);

    if (const auto global_settings = globalSettings())
    {
        m_settings->registerOverride(global_settings->getSetting(u"JavaPath"_s),
                                     java_or_location);
        m_settings->registerOverride(global_settings->getSetting(u"JvmArgs"_s),
                                     java_or_args);
        m_settings->registerOverride(
            global_settings->getSetting(u"IgnoreJavaCompatibility"_s),
            java_or_location);
        m_settings->registerOverride(
            global_settings->getSetting(u"IgnoreJavaSecWarn"_s),
            java_or_location);

        m_settings->registerPassthrough(
            global_settings->getSetting(u"JavaTimestamp"_s), java_or_location);
        m_settings->registerPassthrough(
            global_settings->getSetting(u"JavaVersion"_s), java_or_location);
        m_settings->registerPassthrough(
            global_settings->getSetting(u"JavaArchitecture"_s),
            java_or_location);
        m_settings->registerPassthrough(
            global_settings->getSetting(u"JavaRealArchitecture"_s),
            java_or_location);
        m_settings->registerPassthrough(
            global_settings->getSetting(u"JavaVendor"_s), java_or_location);

        // Window Size
        const auto window_setting =
            m_settings->registerSetting(u"OverrideWindow"_s, false);
        m_settings->registerOverride(
            global_settings->getSetting(u"LaunchMaximized"_s), window_setting);
        m_settings->registerOverride(
            global_settings->getSetting(u"MinecraftWinWidth"_s),
            window_setting);
        m_settings->registerOverride(
            global_settings->getSetting(u"MinecraftWinHeight"_s),
            window_setting);

        // Memory
        const auto memory_setting =
            m_settings->registerSetting(u"OverrideMemory"_s, false);
        m_settings->registerOverride(
            global_settings->getSetting(u"MinMemAlloc"_s), memory_setting);
        m_settings->registerOverride(
            global_settings->getSetting(u"MaxMemAlloc"_s), memory_setting);
        m_settings->registerOverride(global_settings->getSetting(u"PermGen"_s),
                                     memory_setting);

        // Minecraft launch method
        const auto launch_method_override =
            m_settings->registerSetting(u"OverrideMCLaunchMethod"_s, false);
        m_settings->registerOverride(
            global_settings->getSetting(u"MCLaunchMethod"_s),
            launch_method_override);

        // Native library workarounds
        const auto native_library_workarounds_override =
            m_settings->registerSetting(u"OverrideNativeWorkarounds"_s, false);
        m_settings->registerOverride(
            global_settings->getSetting(u"UseNativeOpenAL"_s),
            native_library_workarounds_override);
        m_settings->registerOverride(
            global_settings->getSetting(u"CustomOpenALPath"_s),
            native_library_workarounds_override);
        m_settings->registerOverride(
            global_settings->getSetting(u"UseNativeGLFW"_s),
            native_library_workarounds_override);
        m_settings->registerOverride(
            global_settings->getSetting(u"CustomGLFWPath"_s),
            native_library_workarounds_override);
        m_settings->registerOverride(
            global_settings->getSetting(u"UseNativeSDL"_s),
            native_library_workarounds_override);
        m_settings->registerOverride(
            global_settings->getSetting(u"CustomSDLPath"_s),
            native_library_workarounds_override);

        // Performance related options
        const auto performance_override =
            m_settings->registerSetting(u"OverridePerformance"_s, false);
        m_settings->registerOverride(
            global_settings->getSetting(u"EnableFeralGamemode"_s),
            performance_override);
        m_settings->registerOverride(
            global_settings->getSetting(u"EnableMangoHud"_s),
            performance_override);
        m_settings->registerOverride(
            global_settings->getSetting(u"UseDiscreteGpu"_s),
            performance_override);
        m_settings->registerOverride(global_settings->getSetting(u"UseZink"_s),
                                     performance_override);

        // Miscellaneous
        const auto miscellaneous_override =
            m_settings->registerSetting(u"OverrideMiscellaneous"_s, false);
        m_settings->registerOverride(
            global_settings->getSetting(u"CloseAfterLaunch"_s),
            miscellaneous_override);
        m_settings->registerOverride(
            global_settings->getSetting(u"QuitAfterGameStop"_s),
            miscellaneous_override);

        // Alternative Yggdrasil agent
        const auto agent_override =
            m_settings->registerSetting(u"OverrideAgent"_s, false);
        m_settings->registerOverride(global_settings->getSetting(u"UseLoki"_s),
                                     agent_override);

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
    QStringList jars;
    QStringList native_jars;
    const auto profile = m_components->getProfile();
    profile->getLibraryFiles(runtimeContext(), jars, native_jars,
                             getLocalLibraryPath(), binRoot());
    return jars;
}

QString MinecraftInstance::getMainClass() const
{
    return m_components->getProfile()->getMainClass();
}

QStringList MinecraftInstance::getNativeJars()
{
    QStringList jars;
    QStringList native_jars;
    const auto profile = m_components->getProfile();
    profile->getLibraryFiles(runtimeContext(), jars, native_jars,
                             getLocalLibraryPath(), binRoot());
    return native_jars;
}

QStringList MinecraftInstance::extraArguments()
{
    return m_valid ? MinecraftLaunchBuilder::extraArguments(*this)
                   : QStringList{};
}

QStringList MinecraftInstance::javaArguments()
{
    return m_valid
               ? MinecraftLaunchBuilder::javaArguments(*this,
                                                       m_yggdrasil_javaagent)
               : QStringList{};
}

QMap<QString, QString> MinecraftInstance::getVariables()
{
    return m_valid ? MinecraftLaunchBuilder::variables(*this)
                   : QMap<QString, QString>{};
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
    return m_valid
               ? MinecraftLaunchBuilder::processMinecraftArgs(
                     *this, std::move(session), std::move(target))
               : QStringList{};
}

QString MinecraftInstance::createLaunchScript(AuthSessionPtr session,
                                              MinecraftServerTargetPtr target)
{
    return m_valid
               ? MinecraftLaunchBuilder::createLaunchScript(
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

MessageLevel::Enum MinecraftInstance::guessLevel(const QString& line,
                                                 MessageLevel::Enum level)
{
    return m_valid ? MinecraftLogParser::guessLevel(line, level) : level;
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

    QStringList desc_traits;
    if (hasVersionBroken())
    {
        desc_traits.append(tr("broken"));
    }

    QString minecraft_version =
        m_components->getComponentVersion(u"net.minecraft"_s);
    if (minecraft_version.isEmpty())
    {
        // Load component info if needed
        m_components->reload(Net::Mode::Offline);
        minecraft_version =
            m_components->getComponentVersion(u"net.minecraft"_s);
    }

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
            return Task::Ptr(new MinecraftUpdate(
                this, MinecraftUpdate::Part::Components,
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
        m_loader_mod_list = std::make_unique<ResourceFolderModel>(
            modsRoot(), ResourceFolderModel::Kind::Mod, is_indexed);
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
        m_core_mod_list = std::make_unique<ResourceFolderModel>(
            coreModsDir(), ResourceFolderModel::Kind::Mod, is_indexed);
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
        m_resource_pack_list = std::make_unique<ResourceFolderModel>(
            resourcePacksDir(), ResourceFolderModel::Kind::ResourcePack, true);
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
        m_texture_pack_list = std::make_unique<ResourceFolderModel>(
            texturePacksDir(), ResourceFolderModel::Kind::TexturePack);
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
        m_shader_pack_list = std::make_unique<ResourceFolderModel>(
            shaderPacksDir(), ResourceFolderModel::Kind::ShaderPack, true);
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
        m_world_list = std::make_unique<WorldList>(worldDir());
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

#include "MinecraftInstance.moc"

#include "moc_MinecraftInstance.cpp"
