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
#include <QFileInfo>
#include <QHostAddress>
#include <QTimeZone>
#include <QRegularExpression>
#include <QVariant>
#include <algorithm>
#include <utility>
#include "minecraft/launch/CreateGameFolders.h"
#include "minecraft/launch/ExtractNatives.h"
#include "minecraft/launch/PrintInstanceInfo.h"
#include "settings/Setting.h"
#include "settings/SettingsObject.h"
#include "Application.h"

#include "pathmatcher/RegexpMatcher.h"
#include "pathmatcher/MultiMatcher.h"
#include "FileSystem.h"
#include "java/JavaVersion.h"
#include "MMCTime.h"
#include "Version.h"

#include "launch/LaunchTask.h"
#include "launch/steps/LookupServerAddress.h"
#include "launch/steps/PostLaunchCommand.h"
#include "launch/steps/Update.h"
#include "launch/steps/PreLaunchCommand.h"
#include "launch/steps/TextPrint.h"
#include "launch/steps/CheckJava.h"
#include "launch/steps/QuitAfterGameStop.h"

#include "minecraft/launch/ClaimAccount.h"
#include "minecraft/launch/ConfigureAuthlibInjector.h"
#include "minecraft/launch/ConfigureLoki.h"
#include "minecraft/launch/DirectJavaLaunch.h"
#include "minecraft/launch/LauncherPartLaunch.h"
#include "minecraft/launch/ModMinecraftJar.h"
#include "minecraft/launch/ReconstructAssets.h"
#include "minecraft/launch/ScanModFolders.h"
#include "minecraft/launch/VerifyJavaInstall.h"
#include "minecraft/launch/AutoJava.h"

#include "java/JavaUtils.h"

#include "icons/IconList.h"

#include "mod/ModFolderModel.h"
#include "mod/ResourcePackFolderModel.h"
#include "mod/ShaderPackFolderModel.h"
#include "mod/TexturePackFolderModel.h"

#include "WorldList.h"

#include "LaunchProfile.h"
#include "PackProfile.h"
#include "Component.h"
#include "AssetsUtils.h"
#include "MinecraftUpdate.h"
#include "MinecraftLoadAndCheck.h"
#include "minecraft/auth/AuthSession.h"

using namespace Qt::StringLiterals;

// all of this because keeping things compatible with deprecated old settings
// if either of the settings {a, b} is true, this also resolves to true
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

MinecraftInstance::MinecraftInstance(SettingsObjectPtr global,
                                     SettingsObjectPtr settings,
                                     const QString& root)
    : BaseInstance(global, settings, root)
{
    m_components.reset(new PackProfile(this));
}

MinecraftInstance::~MinecraftInstance() = default;

void MinecraftInstance::saveNow()
{
    m_components->saveNow();
}

void MinecraftInstance::loadSpecificSettings()
{
    if (isSpecificSettingsLoaded())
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

        // special!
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
            global_settings->getSetting(u"UseNativeGLFW"_s),
            native_library_workarounds_override);

        // Peformance related options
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

    setSpecificSettingsLoaded(true);

    updateRuntimeContext();
}

void MinecraftInstance::updateRuntimeContext()
{
    m_runtimeContext.updateFromInstanceSettings(m_settings);
    // the libraries and natives in the profile depend on the runtime context
    m_components->invalidateLaunchProfile();
}

QString MinecraftInstance::typeName() const
{
    return u"Minecraft"_s;
}

PackProfile* MinecraftInstance::getPackProfile() const
{
    return m_components.get();
}

QSet<QString> MinecraftInstance::traits() const
{
    return m_components->getProfile()->getTraits();
}

QString MinecraftInstance::gameRoot() const
{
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
    const QDir natives_dir(FS::pathCombine(instanceRoot(), u"natives/"_s));
    return natives_dir.absolutePath();
}

QString MinecraftInstance::getLocalLibraryPath() const
{
    const QDir libraries_dir(FS::pathCombine(instanceRoot(), u"libraries/"_s));
    return libraries_dir.absolutePath();
}

bool MinecraftInstance::supportsDemo() const
{
    const Version instance_version{
        getPackProfile()->getComponentVersion(u"net.minecraft"_s)};
    // Demo mode was introduced in 1.3.1:
    // https://minecraft.wiki/w/Demo_mode#History
    // FIXME: Due to Version constraints atm, this can't handle well non-release
    // versions
    return instance_version >= Version(u"1.3.1"_s);
}

bool MinecraftInstance::supportsQuickPlay() const
{
    static const QDateTime quick_play_introduced(QDate(2023, 4, 5), QTime(0, 0),
                                                 QTimeZone::UTC);
    auto component = getPackProfile()->getComponent(u"net.minecraft"_s);
    return component &&
           component->getReleaseDateTime() >= quick_play_introduced;
}

QString MinecraftInstance::jarModsDir() const
{
    const QDir jarmods_dir(FS::pathCombine(instanceRoot(), u"jarmods/"_s));
    return jarmods_dir.absolutePath();
}

QString MinecraftInstance::modsRoot() const
{
    return FS::pathCombine(gameRoot(), u"mods"_s);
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
    return FS::pathCombine(gameRoot(), u"config"_s);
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

QStringList MinecraftInstance::getClassPath()
{
    QStringList jars;
    QStringList native_jars;
    auto profile = m_components->getProfile();
    profile->getLibraryFiles(runtimeContext(), jars, native_jars,
                             getLocalLibraryPath(), binRoot());
    return jars;
}

QString MinecraftInstance::getMainClass() const
{
    auto profile = m_components->getProfile();
    return profile->getMainClass();
}

QStringList MinecraftInstance::getNativeJars()
{
    QStringList jars;
    QStringList native_jars;
    auto profile = m_components->getProfile();
    profile->getLibraryFiles(runtimeContext(), jars, native_jars,
                             getLocalLibraryPath(), binRoot());
    return native_jars;
}

QStringList MinecraftInstance::extraArguments()
{
    auto list = BaseInstance::extraArguments();
    if (hasJarMods())
    {
        list.append({u"-Dfml.ignoreInvalidMinecraftCertificates=true"_s,
                     u"-Dfml.ignorePatchDiscrepancies=true"_s});
    }
    const auto& additional_args =
        m_components->getProfile()->getAddnJvmArguments();
    if (!additional_args.isEmpty())
    {
        list.append(additional_args);
    }
    const auto& agents = m_components->getProfile()->getAgents();
    for (const auto& agent : agents)
    {
        QStringList jar;
        QStringList temp1;
        QStringList temp2;
        QStringList temp3;
        agent->library()->getApplicableFiles(
            runtimeContext(), jar, temp1, temp2, temp3, getLocalLibraryPath());
        // Native libraries only end up in the native lists, leaving this one
        // empty
        if (jar.isEmpty())
        {
            continue;
        }
        list.append(
            u"-javaagent:"_s + jar[0] +
            (agent->argument().isEmpty() ? QString()
                                         : QString(u"="_s + agent->argument())));
    }
    return list;
}

QStringList MinecraftInstance::javaArguments()
{
    QStringList args;

    if (!m_yggdrasil_javaagent.isNull())
    {
        args.append(u"-javaagent:%1"_s.arg(m_yggdrasil_javaagent));
    }

    // custom args go first. we want to override them if we have our own here.
    args.append(extraArguments());

    // OSX dock icon and name
#ifdef Q_OS_MACOS
    args << u"-Xdock:icon=icon.png"_s;
    args << u"-Xdock:name=\"%1\""_s.arg(windowTitle());
#endif
    // HACK: fix issues on macOS with 1.13 snapshots
    // NOTE: Oracle Java option. if there are alternate jvm implementations,
    // this would be the place to customize this for them
#ifdef Q_OS_MACOS
    if (traits().contains(u"FirstThreadOnMacOS"_s))
    {
        args << u"-XstartOnFirstThread"_s;
    }
#endif

    // HACK: Stupid hack for Intel drivers. See:
    // https://mojang.atlassian.net/browse/MCL-767
#ifdef Q_OS_WIN32
    args << u"-XX:HeapDumpPath=MojangTricksIntelDriversForPerformance_javaw.exe_"
        "minecraft.exe.heapdump"_s;
#endif

    const int min_memory = settings()->get(u"MinMemAlloc"_s).toInt();
    const int max_memory = settings()->get(u"MaxMemAlloc"_s).toInt();
    if (min_memory < max_memory)
    {
        args << u"-Xms%1m"_s.arg(min_memory);
        args << u"-Xmx%1m"_s.arg(max_memory);
    }
    else
    {
        args << u"-Xms%1m"_s.arg(max_memory);
        args << u"-Xmx%1m"_s.arg(min_memory);
    }

    // No PermGen in newer java.
    const JavaVersion java_version = getJavaVersion();
    if (java_version.requiresPermGen())
    {
        const auto permgen = settings()->get(u"PermGen"_s).toInt();
        if (permgen != 64)
        {
            args << u"-XX:PermSize=%1m"_s.arg(permgen);
        }
    }

    args << u"-Duser.language=en"_s;

    // Modern Java 8 runtimes don't support SHA1, which breaks some old modpacks
    // forge also requires ignoreInvalidMinecraftCertificates on older versions,
    // especially e.g. for liteloader
    if (java_version.requiresSecBypass() &&
        m_settings->get(u"IgnoreJavaSecWarn"_s).toBool())
    {
        const QString properties_path =
            APPLICATION->getPropertiesPath(u"legacy-jar-security.properties"_s);
        args << QStringLiteral("-Djava.security.properties=%1")
                    .arg(properties_path);
        args << u"-Dfml.ignoreInvalidMinecraftCertificates=true"_s;
    }

    return args;
}

QMap<QString, QString> MinecraftInstance::getVariables()
{
    QMap<QString, QString> out;
    out.insert(u"INST_NAME"_s, name());
    out.insert(u"INST_ID"_s, id());
    out.insert(u"INST_DIR"_s, QDir(instanceRoot()).absolutePath());
    out.insert(u"INST_MC_DIR"_s, QDir(gameRoot()).absolutePath());
    out.insert(u"INST_JAVA"_s, javaPath());
    out.insert(u"INST_JAVA_ARGS"_s, javaArguments().join(u' '));
    return out;
}

QProcessEnvironment MinecraftInstance::createEnvironment()
{
    // prepare the process environment
    QProcessEnvironment env = CleanEnviroment();

    // export some infos
    const auto variables = getVariables();
    for (auto it = variables.cbegin(); it != variables.cend(); ++it)
    {
        env.insert(it.key(), it.value());
    }
    return env;
}

QProcessEnvironment MinecraftInstance::createLaunchEnvironment()
{
    // prepare the process environment
    QProcessEnvironment env = createEnvironment();

#ifdef Q_OS_LINUX
    if (settings()->get(u"EnableMangoHud"_s).toBool() &&
        APPLICATION->capabilities() & Application::SupportsMangoHud)
    {
        const QString preload = env.value(u"LD_PRELOAD"_s, QString()) + u':' +
                                APPLICATION->chosenmango();

        env.insert(u"LD_PRELOAD"_s, preload);
        env.insert(u"MANGOHUD"_s, u"1"_s);
    }

    if (settings()->get(u"UseDiscreteGpu"_s).toBool())
    {
        // Open Source Drivers
        env.insert(u"DRI_PRIME"_s, u"1"_s);
        // Proprietary Nvidia Drivers
        env.insert(u"__NV_PRIME_RENDER_OFFLOAD"_s, u"1"_s);
        env.insert(u"__VK_LAYER_NV_optimus"_s, u"NVIDIA_only"_s);
        env.insert(u"__GLX_VENDOR_LIBRARY_NAME"_s, u"nvidia"_s);
    }
#endif

    return env;
}

static QString replaceTokensIn(const QString& text,
                               const QMap<QString, QString>& with)
{
    // TODO: does this still work??
    QString result;
    static const QRegularExpression token_regexp(
        u"\\$\\{(.+)\\}"_s, QRegularExpression::InvertedGreedinessOption);
    QRegularExpressionMatchIterator match_it = token_regexp.globalMatch(text);
    int last_captured_end = 0;
    while (match_it.hasNext())
    {
        const QRegularExpressionMatch match = match_it.next();
        // mid() takes a length, not an end position
        result.append(text.mid(last_captured_end,
                               match.capturedStart() - last_captured_end));
        const QString key = match.captured(1);
        const auto it = with.constFind(key);
        if (it != with.cend())
        {
            result.append(*it);
        }
        last_captured_end = match.capturedEnd();
    }
    result.append(text.mid(last_captured_end));
    return result;
}

QStringList MinecraftInstance::processMinecraftArgs(
    AuthSessionPtr session, MinecraftServerTargetPtr target) const
{
    auto profile = m_components->getProfile();
    QString args_pattern = profile->getMinecraftArguments();
    for (const auto& tweaker : profile->getTweakers())
    {
        args_pattern += u" --tweakClass "_s + tweaker;
    }

    if (target && !target->address.isEmpty())
    {
        if (supportsQuickPlay())
        {
            QString host = target->address;
            if (host.contains(u':'))
            {
                host = u'[' + host + u']';
            }
            args_pattern += u" --quickPlayMultiplayer "_s + host + u':' +
                            QString::number(target->port);
        }
        else
        {
            args_pattern += u" --server "_s + target->address;
            args_pattern += u" --port "_s + QString::number(target->port);
        }
    }

    QMap<QString, QString> token_mapping;
    // yggdrasil!
    if (session)
    {
        // token_mapping["auth_username"] = session->username;
        token_mapping[u"auth_session"_s] = session->session;
        token_mapping[u"auth_access_token"_s] = session->access_token;
        token_mapping[u"auth_player_name"_s] = session->player_name;
        token_mapping[u"auth_uuid"_s] = session->uuid;
        token_mapping[u"user_properties"_s] = session->serializeUserProperties();
        token_mapping[u"user_type"_s] = session->user_type;
        if (session->demo)
        {
            args_pattern += u" --demo"_s;
        }
    }

    token_mapping[u"profile_name"_s] = name();
    token_mapping[u"version_name"_s] = profile->getMinecraftVersion();
    token_mapping[u"version_type"_s] = profile->getMinecraftVersionType();

    const QString absolute_root_dir = QDir(gameRoot()).absolutePath();
    token_mapping[u"game_directory"_s] = absolute_root_dir;
    const QString absolute_assets_dir = QDir(u"assets/"_s).absolutePath();
    auto assets = profile->getMinecraftAssets();
    token_mapping[u"game_assets"_s] =
        AssetsUtils::getAssetsDir(assets->id, resourcesDir()).absolutePath();

    // 1.7.3+ assets tokens
    token_mapping[u"assets_root"_s] = absolute_assets_dir;
    token_mapping[u"assets_index_name"_s] = assets->id;

    QStringList parts = args_pattern.split(u' ', Qt::SkipEmptyParts);
    for (auto& part : parts)
    {
        part = replaceTokensIn(part, token_mapping);
    }
    return parts;
}

QString MinecraftInstance::createLaunchScript(
    AuthSessionPtr session, MinecraftServerTargetPtr target)
{
    QString launch_script;

    auto profile = m_components->getProfile();

    const QString main_class = getMainClass();
    if (!main_class.isEmpty())
    {
        launch_script += u"mainClass "_s + main_class + u"\n"_s;
    }
    const QString applet_class = profile->getAppletClass();
    if (!applet_class.isEmpty())
    {
        launch_script += u"appletClass "_s + applet_class + u"\n"_s;
    }

    const bool quick_play = supportsQuickPlay();
    if (!quick_play && target && !target->address.isEmpty())
    {
        launch_script += u"serverAddress "_s + target->address + u"\n"_s;
        launch_script +=
            u"serverPort "_s + QString::number(target->port) + u"\n"_s;
    }

    // generic minecraft params
    for (const auto& param : processMinecraftArgs(
             session, quick_play ? target : nullptr /* Otherwise the server
                                 parameters are handled by the launch script */
             ))
    {
        launch_script += u"param "_s + param + u"\n"_s;
    }

    // window size, title and state, legacy
    {
        QString window_params;
        if (settings()->get(u"LaunchMaximized"_s).toBool())
        {
            window_params = u"max"_s;
        }
        else
        {
            window_params =
                u"%1x%2"_s
                    .arg(settings()->get(u"MinecraftWinWidth"_s).toInt())
                    .arg(settings()->get(u"MinecraftWinHeight"_s).toInt());
        }
        launch_script += u"windowTitle "_s + windowTitle() + u"\n"_s;
        launch_script += u"windowParams "_s + window_params + u"\n"_s;
    }

    // legacy auth
    if (session)
    {
        launch_script += u"userName "_s + session->player_name + u"\n"_s;
        launch_script += u"sessionId "_s + session->session + u"\n"_s;
    }

    // libraries and class path.
    {
        QStringList jars;
        QStringList native_jars;
        profile->getLibraryFiles(runtimeContext(), jars, native_jars,
                                 getLocalLibraryPath(), binRoot());
        for (const auto& file : std::as_const(jars))
        {
            launch_script += u"cp "_s + file + u"\n"_s;
        }
        for (const auto& file : std::as_const(native_jars))
        {
            launch_script += u"ext "_s + file + u"\n"_s;
        }
        launch_script += u"natives "_s + getNativePath() + u"\n"_s;
    }

    for (const auto& trait : profile->getTraits())
    {
        launch_script += u"traits "_s + trait + u"\n"_s;
    }
    launch_script += u"launcher onesix\n"_s;
    // qDebug() << "Generated launch script:" << launch_script;
    return launch_script;
}

namespace
{
void printLibFile(QStringList& out, const QString& path)
{
    const QFileInfo info(path);
    if (info.exists())
    {
        out << u"  "_s + path;
    }
    else
    {
        out << u"  "_s + path + u" (missing)"_s;
    }
}

template <typename T>
bool modFileNameLess(T first, T second)
{
    const QString first_name = first->fileinfo().completeBaseName();
    const QString second_name = second->fileinfo().completeBaseName();
    return first_name.localeAwareCompare(second_name) < 0;
}

void printModList(QStringList& out, const QString& label, ModFolderModel& model)
{
    if (model.size())
    {
        out << u"%1:"_s.arg(label);
        auto mod_list = model.allMods();
        std::sort(mod_list.begin(), mod_list.end(), modFileNameLess<Mod*>);
        for (const auto* mod : std::as_const(mod_list))
        {
            if (mod->type() == ResourceType::FOLDER)
            {
                out << QStringLiteral("  [🖿] ") +
                           mod->fileinfo().completeBaseName() + u" (folder)"_s;
                continue;
            }

            if (mod->enabled())
            {
                out << QStringLiteral("  [✔] ") +
                           mod->fileinfo().completeBaseName();
            }
            else
            {
                out << QStringLiteral("  [✘] ") +
                           mod->fileinfo().completeBaseName() + u" (disabled)"_s;
            }
        }
        out << u""_s;
    }
}

void addToFilter(QMap<QString, QString>& filter, const QString& key,
                 const QString& value)
{
    if (key.trimmed().size())
    {
        filter[key] = value;
    }
}
}  // namespace

QStringList MinecraftInstance::verboseDescription(
    MinecraftServerTargetPtr target)
{
    QStringList out;
    out << u"Main Class:"_s << u"  "_s + getMainClass() << u""_s;
    out << u"Native path:"_s << u"  "_s + getNativePath() << u""_s;

    auto profile = m_components->getProfile();

    const auto all_traits = traits();
    if (all_traits.size())
    {
        out << u"Traits:"_s;
        for (const auto& trait : all_traits)
        {
            out << u"traits "_s + trait;
        }
        out << u""_s;
    }

    const auto settings = this->settings();
    const bool native_openal = settings->get(u"UseNativeOpenAL"_s).toBool();
    const bool native_glfw = settings->get(u"UseNativeGLFW"_s).toBool();
    if (native_openal || native_glfw)
    {
        if (native_openal)
        {
            out << u"Using system OpenAL."_s;
        }
        if (native_glfw)
        {
            out << u"Using system GLFW."_s;
        }
        out << u""_s;
    }

    // libraries and class path.
    {
        out << u"Libraries:"_s;
        QStringList jars;
        QStringList native_jars;
        profile->getLibraryFiles(runtimeContext(), jars, native_jars,
                                 getLocalLibraryPath(), binRoot());
        for (const auto& file : std::as_const(jars))
        {
            printLibFile(out, file);
        }
        out << u""_s;
        out << u"Native libraries:"_s;
        for (const auto& file : std::as_const(native_jars))
        {
            printLibFile(out, file);
        }
        out << u""_s;
    }

    printModList(out, u"Mods"_s, *loaderModList());
    printModList(out, u"Core Mods"_s, *coreModList());

    const auto& jar_mods = profile->getJarMods();
    if (jar_mods.size())
    {
        out << u"Jar Mods:"_s;
        for (const auto& jar_mod : jar_mods)
        {
            const QString display_name = jar_mod->displayName(runtimeContext());
            const QString real_name = jar_mod->filename(runtimeContext());
            if (display_name != real_name)
            {
                out << u"  "_s + display_name + u" ("_s + real_name + u")"_s;
            }
            else
            {
                out << u"  "_s + real_name;
            }
        }
        out << u""_s;
    }

    const auto params = processMinecraftArgs(nullptr, target);
    out << u"Params:"_s;
    out << u"  "_s + params.join(u' ');
    out << u""_s;

    if (settings->get(u"LaunchMaximized"_s).toBool())
    {
        out << u"Window size: max (if available)"_s;
    }
    else
    {
        const auto width = settings->get(u"MinecraftWinWidth"_s).toInt();
        const auto height = settings->get(u"MinecraftWinHeight"_s).toInt();
        out << u"Window size: "_s + QString::number(width) + u" x "_s +
                   QString::number(height);
    }
    out << u""_s;
    return out;
}

QMap<QString, QString> MinecraftInstance::createCensorFilterFromSession(
    AuthSessionPtr session) const
{
    if (!session)
    {
        return QMap<QString, QString>();
    }
    const auto& session_ref = *session;
    QMap<QString, QString> filter;
    if (session_ref.session != "-"_L1)
    {
        addToFilter(filter, session_ref.session, tr("<SESSION ID>"));
    }
    if (session_ref.access_token != "offline"_L1)
    {
        addToFilter(filter, session_ref.access_token, tr("<ACCESS TOKEN>"));
    }
    if (session_ref.client_token.size())
    {
        addToFilter(filter, session_ref.client_token, tr("<CLIENT TOKEN>"));
    }
    addToFilter(filter, session_ref.uuid, tr("<PROFILE ID>"));

    return filter;
}

MessageLevel::Enum MinecraftInstance::guessLevel(const QString& line,
                                                 MessageLevel::Enum level)
{
    static const QRegularExpression re(
        u"\\[(?<timestamp>[0-9:]+)\\] \\[[^/]+/(?<level>[^\\]]+)\\]"_s);
    const auto match = re.match(line);
    if (match.hasMatch())
    {
        // New style logs from log4j
        const QString level_name = match.captured("level");
        if (level_name == "INFO"_L1)
        {
            level = MessageLevel::Message;
        }
        if (level_name == "WARN"_L1)
        {
            level = MessageLevel::Warning;
        }
        if (level_name == "ERROR"_L1)
        {
            level = MessageLevel::Error;
        }
        if (level_name == "FATAL"_L1)
        {
            level = MessageLevel::Fatal;
        }
        if (level_name == "TRACE"_L1 || level_name == "DEBUG"_L1)
        {
            level = MessageLevel::Debug;
        }
    }
    else
    {
        // Old style forge logs
        if (line.contains(u"[INFO]"_s) || line.contains(u"[CONFIG]"_s) ||
            line.contains(u"[FINE]"_s) || line.contains(u"[FINER]"_s) ||
            line.contains(u"[FINEST]"_s))
        {
            level = MessageLevel::Message;
        }
        if (line.contains(u"[SEVERE]"_s) || line.contains(u"[STDERR]"_s))
        {
            level = MessageLevel::Error;
        }
        if (line.contains(u"[WARNING]"_s))
        {
            level = MessageLevel::Warning;
        }
        if (line.contains(u"[DEBUG]"_s))
        {
            level = MessageLevel::Debug;
        }
    }
    if (line.contains(u"overwriting existing"_s))
    {
        return MessageLevel::Fatal;
    }
    // NOTE: this diverges from the real regexp. no unicode, the first section
    // is + instead of *
    static const QString java_symbol =
        u"([a-zA-Z_$][a-zA-Z\\d_$]*\\.)+[a-zA-Z_$][a-zA-Z\\d_$]*"_s;
    static const QRegularExpression at_java_symbol_re(u"\\s+at "_s +
                                                      java_symbol);
    static const QRegularExpression caused_by_re(u"Caused by: "_s +
                                                 java_symbol);
    static const QRegularExpression exception_re(
        u"([a-zA-Z_$][a-zA-Z\\d_$]*\\.)+[a-zA-Z_$]?[a-zA-Z\\d_$]*"
        "(Exception|Error|Throwable)"_s);
    static const QRegularExpression more_re(u"\\.\\.\\. \\d+ more$"_s);
    if (line.contains(u"Exception in thread"_s) ||
        line.contains(at_java_symbol_re) || line.contains(caused_by_re) ||
        line.contains(exception_re) || line.contains(more_re))
    {
        return MessageLevel::Error;
    }
    return level;
}

IPathMatcher::Ptr MinecraftInstance::getLogFileMatcher()
{
    auto combined = std::make_shared<MultiMatcher>();
    combined->add(
        std::make_shared<RegexpMatcher>(u".*\\.log(\\.[0-9]*)?(\\.gz)?$"_s));
    combined->add(std::make_shared<RegexpMatcher>(u"crash-.*\\.txt"_s));
    combined->add(std::make_shared<RegexpMatcher>(u"IDMap dump.*\\.txt$"_s));
    combined->add(
        std::make_shared<RegexpMatcher>(u"ModLoader\\.txt(\\..*)?$"_s));
    return combined;
}

QString MinecraftInstance::getLogFileRoot()
{
    return gameRoot();
}

QString MinecraftInstance::getStatusbarDescription()
{
    QStringList traits;
    if (hasVersionBroken())
    {
        traits.append(tr("broken"));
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
    updateRuntimeContext();
    switch (mode)
    {
        case Net::Mode::Offline:
        {
            return Task::Ptr(new MinecraftLoadAndCheck(this));
        }
        case Net::Mode::Online:
        {
            return Task::Ptr(new MinecraftUpdate(this));
        }
    }
    return nullptr;
}

LaunchTask* MinecraftInstance::createLaunchTask(
    AuthSessionPtr session, MinecraftServerTargetPtr target)
{
    updateRuntimeContext();
    // a runtime picked for a previous launch may not fit anymore, AutoJava
    // decides again
    setRuntimeJavaPath(QString());
    // FIXME: get rid of shared_from_this ...
    auto process = LaunchTask::create(
        std::dynamic_pointer_cast<MinecraftInstance>(shared_from_this()));
    auto* process_ptr = process.get();

    APPLICATION->icons()->saveIcon(
        iconKey(), FS::pathCombine(gameRoot(), u"icon.png"_s), "PNG");

    // print a header
    process->appendStep(makeUniqueQObjectPtr<TextPrint>(
        process_ptr,
        QString(u"Minecraft folder is:\n"_s + gameRoot() + u"\n\n"_s),
        MessageLevel::Launcher));

    // check launch method
    const QStringList valid_methods = {u"LauncherPart"_s, u"DirectJava"_s};
    QString method = launchMethod();
    if (!valid_methods.contains(method))
    {
        process->appendStep(makeUniqueQObjectPtr<TextPrint>(
            process_ptr,
            QString(u"Selected launch method \""_s + method +
                    u"\" is not valid.\n"_s),
            MessageLevel::Fatal));
        m_launchProcess = std::move(process);
        Q_EMIT launchTaskChanged(m_launchProcess.get());
        return m_launchProcess.get();
    }

    // create the .minecraft folder and server-resource-packs (workaround for
    // Minecraft bug MCL-3732)
    process->appendStep(makeUniqueQObjectPtr<CreateGameFolders>(process_ptr));

    if (!target && settings()->get(u"JoinServerOnLaunch"_s).toBool())
    {
        const QString full_address =
            settings()->get(u"JoinServerOnLaunchAddress"_s).toString();
        target.reset(new MinecraftServerTarget(
            MinecraftServerTarget::parse(full_address)));
    }

    if (target && !target->address.isEmpty() && target->port == 25565 &&
        !supportsQuickPlay() && !QHostAddress().setAddress(target->address))
    {
        // Resolve server address to join on launch
        auto step = makeUniqueQObjectPtr<LookupServerAddress>(process_ptr);
        step->setLookupAddress(target->address);
        step->setOutputAddressPtr(target);
        process->appendStep(std::move(step));
    }

    // run pre-launch command if that's needed
    if (getPreLaunchCommand().size())
    {
        auto step = makeUniqueQObjectPtr<PreLaunchCommand>(process_ptr);
        step->setWorkingDirectory(gameRoot());
        process->appendStep(std::move(step));
    }

    m_yggdrasil_javaagent = QString();
    if (!session->authlib_injector_base_url.isNull())
    {
        const Version instance_version{
            getPackProfile()->getComponentVersion(u"net.minecraft"_s)};
        if (m_settings->get(u"UseLoki"_s).toBool() ||
            instance_version.isPreAuthlib())
        {
            process->appendStep(makeUniqueQObjectPtr<ConfigureLoki>(
                process_ptr, session->authlib_injector_base_url,
                &m_yggdrasil_javaagent));
        }
        else
        {
            process->appendStep(makeUniqueQObjectPtr<ConfigureAuthlibInjector>(
                process_ptr, session->authlib_injector_base_url,
                &m_yggdrasil_javaagent));
        }
    }

    // if we aren't in offline mode,.
    const bool online = session->status != AuthSession::PlayableOffline;
    if (online)
    {
        if (!session->demo)
        {
            process->appendStep(
                makeUniqueQObjectPtr<ClaimAccount>(process_ptr, session));
        }
        process->appendStep(makeUniqueQObjectPtr<Update>(
            process_ptr, Task::Ptr(new MinecraftUpdate(
                             this, MinecraftUpdate::Part::Components))));
    }
    else
    {
        process->appendStep(
            makeUniqueQObjectPtr<Update>(process_ptr, Net::Mode::Offline));
    }

    // pick or download a fitting Java, then check it. Both need the resolved
    // components from the update.
    process->appendStep(makeUniqueQObjectPtr<AutoJava>(process_ptr));
    process->appendStep(makeUniqueQObjectPtr<CheckJava>(process_ptr));

    // download libraries and assets only now: which natives they need depends
    // on the architecture of the Java that was picked
    if (online)
    {
        process->appendStep(makeUniqueQObjectPtr<Update>(
            process_ptr,
            Task::Ptr(new MinecraftUpdate(this, MinecraftUpdate::Part::Files))));
    }

    // if there are any jar mods
    process->appendStep(makeUniqueQObjectPtr<ModMinecraftJar>(process_ptr));

    // Scan mods folders for mods
    process->appendStep(makeUniqueQObjectPtr<ScanModFolders>(process_ptr));

    // print some instance info here...
    process->appendStep(
        makeUniqueQObjectPtr<PrintInstanceInfo>(process_ptr, target));

    // extract native jars if needed
    process->appendStep(makeUniqueQObjectPtr<ExtractNatives>(process_ptr));

    // reconstruct assets if needed
    process->appendStep(makeUniqueQObjectPtr<ReconstructAssets>(process_ptr));

    // verify that minimum Java requirements are met
    process->appendStep(makeUniqueQObjectPtr<VerifyJavaInstall>(process_ptr));

    // actually launch the game
    method = launchMethod();
    if (method == "LauncherPart"_L1)
    {
        auto step = makeUniqueQObjectPtr<LauncherPartLaunch>(process_ptr);
        step->setWorkingDirectory(gameRoot());
        step->setAuthSession(session);
        step->setServerToJoin(target);
        process->appendStep(std::move(step));
    }
    else if (method == "DirectJava"_L1)
    {
        auto step = makeUniqueQObjectPtr<DirectJavaLaunch>(process_ptr);
        step->setWorkingDirectory(gameRoot());
        step->setAuthSession(session);
        step->setServerToJoin(target);
        process->appendStep(std::move(step));
    }

    // run post-exit command if that's needed
    if (getPostExitCommand().size())
    {
        auto step = makeUniqueQObjectPtr<PostLaunchCommand>(process_ptr);
        step->setWorkingDirectory(gameRoot());
        process->appendStep(std::move(step));
    }
    process->setCensorFilter(createCensorFilterFromSession(session));
    if (m_settings->get(u"QuitAfterGameStop"_s).toBool())
    {
        auto step = makeUniqueQObjectPtr<QuitAfterGameStop>(process_ptr);
        process->appendStep(std::move(step));
    }
    m_launchProcess = std::move(process);
    Q_EMIT launchTaskChanged(m_launchProcess.get());
    return m_launchProcess.get();
}

QString MinecraftInstance::launchMethod()
{
    return settings()->get(u"MCLaunchMethod"_s).toString();
}

JavaVersion MinecraftInstance::getJavaVersion()
{
    return JavaVersion(settings()->get(u"JavaVersion"_s).toString());
}

ModFolderModel* MinecraftInstance::loaderModList() const
{
    if (!m_loader_mod_list)
    {
        const bool is_indexed =
            !APPLICATION->settings()->get(u"ModMetadataDisabled"_s).toBool();
        m_loader_mod_list =
            std::make_unique<ModFolderModel>(modsRoot(), is_indexed);
        m_loader_mod_list->disableInteraction(isRunning());
        connect(this, &BaseInstance::runningStatusChanged,
                m_loader_mod_list.get(), &ModFolderModel::disableInteraction);
    }
    return m_loader_mod_list.get();
}

ModFolderModel* MinecraftInstance::coreModList() const
{
    if (!m_core_mod_list)
    {
        const bool is_indexed =
            !APPLICATION->settings()->get(u"ModMetadataDisabled"_s).toBool();
        m_core_mod_list =
            std::make_unique<ModFolderModel>(coreModsDir(), is_indexed);
        m_core_mod_list->disableInteraction(isRunning());
        connect(this, &BaseInstance::runningStatusChanged,
                m_core_mod_list.get(), &ModFolderModel::disableInteraction);
    }
    return m_core_mod_list.get();
}

ResourcePackFolderModel* MinecraftInstance::resourcePackList() const
{
    if (!m_resource_pack_list)
    {
        m_resource_pack_list =
            std::make_unique<ResourcePackFolderModel>(resourcePacksDir());
        m_resource_pack_list->enableInteraction(!isRunning());
        connect(this, &BaseInstance::runningStatusChanged,
                m_resource_pack_list.get(),
                &ResourcePackFolderModel::disableInteraction);
    }
    return m_resource_pack_list.get();
}

TexturePackFolderModel* MinecraftInstance::texturePackList() const
{
    if (!m_texture_pack_list)
    {
        m_texture_pack_list =
            std::make_unique<TexturePackFolderModel>(texturePacksDir());
        m_texture_pack_list->disableInteraction(isRunning());
        connect(this, &BaseInstance::runningStatusChanged,
                m_texture_pack_list.get(),
                &TexturePackFolderModel::disableInteraction);
    }
    return m_texture_pack_list.get();
}

ShaderPackFolderModel* MinecraftInstance::shaderPackList() const
{
    if (!m_shader_pack_list)
    {
        m_shader_pack_list =
            std::make_unique<ShaderPackFolderModel>(shaderPacksDir());
        m_shader_pack_list->disableInteraction(isRunning());
        connect(this, &BaseInstance::runningStatusChanged,
                m_shader_pack_list.get(),
                &ShaderPackFolderModel::disableInteraction);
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
    auto profile = m_components->getProfile();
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

std::vector<Mod::Ptr> MinecraftInstance::getJarMods() const
{
    auto profile = m_components->getProfile();
    std::vector<Mod::Ptr> mods;
    for (const auto& jar_mod : profile->getJarMods())
    {
        QStringList jar;
        QStringList temp1;
        QStringList temp2;
        QStringList temp3;
        jar_mod->getApplicableFiles(runtimeContext(), jar, temp1, temp2, temp3,
                                    jarmodsPath().absolutePath());
        // QString filePath =
        // jarmodsPath().absoluteFilePath(jar_mod->filename(currentSystem));
        // Native libraries only end up in the native lists, leaving this one
        // empty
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
