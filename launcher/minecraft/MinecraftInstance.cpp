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
    OrSetting(QString id, std::shared_ptr<Setting> a,
              std::shared_ptr<Setting> b)
        : Setting({id}, false), m_a(a), m_b(b)
    {
    }
    virtual QVariant get() const
    {
        bool a = m_a->get().toBool();
        bool b = m_b->get().toBool();
        return a || b;
    }
    virtual void reset()
    {
    }
    virtual void set(const QVariant& /*value*/)
    {
    }

private:
    std::shared_ptr<Setting> m_a;
    std::shared_ptr<Setting> m_b;
};

MinecraftInstance::MinecraftInstance(SettingsObjectPtr globalSettings,
                                     SettingsObjectPtr settings,
                                     const QString& rootDir)
    : BaseInstance(globalSettings, settings, rootDir)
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
    auto javaOverride = m_settings->registerSetting(u"OverrideJava"_s, false);
    auto locationOverride =
        m_settings->registerSetting(u"OverrideJavaLocation"_s, false);
    auto argsOverride = m_settings->registerSetting(u"OverrideJavaArgs"_s, false);

    // combinations
    auto javaOrLocation = std::make_shared<OrSetting>(
        u"JavaOrLocationOverride"_s, javaOverride, locationOverride);
    auto javaOrArgs = std::make_shared<OrSetting>(u"JavaOrArgsOverride"_s,
                                                  javaOverride, argsOverride);

    if (auto global_settings = globalSettings())
    {
        m_settings->registerOverride(global_settings->getSetting(u"JavaPath"_s),
                                     javaOrLocation);
        m_settings->registerOverride(global_settings->getSetting(u"JvmArgs"_s),
                                     javaOrArgs);
        m_settings->registerOverride(
            global_settings->getSetting(u"IgnoreJavaCompatibility"_s),
            javaOrLocation);
        m_settings->registerOverride(
            global_settings->getSetting(u"IgnoreJavaSecWarn"_s), javaOrLocation);

        // special!
        m_settings->registerPassthrough(
            global_settings->getSetting(u"JavaTimestamp"_s), javaOrLocation);
        m_settings->registerPassthrough(
            global_settings->getSetting(u"JavaVersion"_s), javaOrLocation);
        m_settings->registerPassthrough(
            global_settings->getSetting(u"JavaArchitecture"_s), javaOrLocation);
        m_settings->registerPassthrough(
            global_settings->getSetting(u"JavaRealArchitecture"_s),
            javaOrLocation);
        m_settings->registerPassthrough(
            global_settings->getSetting(u"JavaVendor"_s), javaOrLocation);

        // Window Size
        auto windowSetting =
            m_settings->registerSetting(u"OverrideWindow"_s, false);
        m_settings->registerOverride(
            global_settings->getSetting(u"LaunchMaximized"_s), windowSetting);
        m_settings->registerOverride(
            global_settings->getSetting(u"MinecraftWinWidth"_s), windowSetting);
        m_settings->registerOverride(
            global_settings->getSetting(u"MinecraftWinHeight"_s), windowSetting);

        // Memory
        auto memorySetting =
            m_settings->registerSetting(u"OverrideMemory"_s, false);
        m_settings->registerOverride(global_settings->getSetting(u"MinMemAlloc"_s),
                                     memorySetting);
        m_settings->registerOverride(global_settings->getSetting(u"MaxMemAlloc"_s),
                                     memorySetting);
        m_settings->registerOverride(global_settings->getSetting(u"PermGen"_s),
                                     memorySetting);

        // Minecraft launch method
        auto launchMethodOverride =
            m_settings->registerSetting(u"OverrideMCLaunchMethod"_s, false);
        m_settings->registerOverride(
            global_settings->getSetting(u"MCLaunchMethod"_s),
            launchMethodOverride);

        // Native library workarounds
        auto nativeLibraryWorkaroundsOverride =
            m_settings->registerSetting(u"OverrideNativeWorkarounds"_s, false);
        m_settings->registerOverride(
            global_settings->getSetting(u"UseNativeOpenAL"_s),
            nativeLibraryWorkaroundsOverride);
        m_settings->registerOverride(
            global_settings->getSetting(u"UseNativeGLFW"_s),
            nativeLibraryWorkaroundsOverride);

        // Peformance related options
        auto performanceOverride =
            m_settings->registerSetting(u"OverridePerformance"_s, false);
        m_settings->registerOverride(
            global_settings->getSetting(u"EnableFeralGamemode"_s),
            performanceOverride);
        m_settings->registerOverride(
            global_settings->getSetting(u"EnableMangoHud"_s), performanceOverride);
        m_settings->registerOverride(
            global_settings->getSetting(u"UseDiscreteGpu"_s), performanceOverride);

        // Miscellaneous
        auto miscellaneousOverride =
            m_settings->registerSetting(u"OverrideMiscellaneous"_s, false);
        m_settings->registerOverride(
            global_settings->getSetting(u"CloseAfterLaunch"_s),
            miscellaneousOverride);
        m_settings->registerOverride(
            global_settings->getSetting(u"QuitAfterGameStop"_s),
            miscellaneousOverride);

        // Alternative Yggdrasil agent
        auto agentOverride =
            m_settings->registerSetting(u"OverrideAgent"_s, false);
        m_settings->registerOverride(global_settings->getSetting(u"UseLoki"_s),
                                     agentOverride);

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
    QFileInfo mcDir(FS::pathCombine(instanceRoot(), u"minecraft"_s));
    QFileInfo dotMCDir(FS::pathCombine(instanceRoot(), u".minecraft"_s));

    if (mcDir.exists() && !dotMCDir.exists())
    {
        return mcDir.filePath();
    }
    else
    {
        return dotMCDir.filePath();
    }
}

QString MinecraftInstance::binRoot() const
{
    return FS::pathCombine(gameRoot(), u"bin"_s);
}

QString MinecraftInstance::getNativePath() const
{
    QDir natives_dir(FS::pathCombine(instanceRoot(), u"natives/"_s));
    return natives_dir.absolutePath();
}

QString MinecraftInstance::getLocalLibraryPath() const
{
    QDir libraries_dir(FS::pathCombine(instanceRoot(), u"libraries/"_s));
    return libraries_dir.absolutePath();
}

bool MinecraftInstance::supportsDemo() const
{
    Version instance_ver{
        getPackProfile()->getComponentVersion(u"net.minecraft"_s)};
    // Demo mode was introduced in 1.3.1:
    // https://minecraft.wiki/w/Demo_mode#History
    // FIXME: Due to Version constraints atm, this can't handle well non-release
    // versions
    return instance_ver >= Version(u"1.3.1"_s);
}

bool MinecraftInstance::supportsQuickPlay() const
{
    static const QDateTime quickPlayIntroduced(QDate(2023, 4, 5), QTime(0, 0),
                                               QTimeZone::UTC);
    auto component = getPackProfile()->getComponent(u"net.minecraft"_s);
    return component &&
           component->getReleaseDateTime() >= quickPlayIntroduced;
}

QString MinecraftInstance::jarModsDir() const
{
    QDir jarmods_dir(FS::pathCombine(instanceRoot(), u"jarmods/"_s));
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
    QStringList jars, nativeJars;
    auto profile = m_components->getProfile();
    profile->getLibraryFiles(runtimeContext(), jars, nativeJars,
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
    QStringList jars, nativeJars;
    auto profile = m_components->getProfile();
    profile->getLibraryFiles(runtimeContext(), jars, nativeJars,
                             getLocalLibraryPath(), binRoot());
    return nativeJars;
}

QStringList MinecraftInstance::extraArguments()
{
    auto list = BaseInstance::extraArguments();
    if (hasJarMods())
    {
        list.append({u"-Dfml.ignoreInvalidMinecraftCertificates=true"_s,
                     u"-Dfml.ignorePatchDiscrepancies=true"_s});
    }
    auto addn = m_components->getProfile()->getAddnJvmArguments();
    if (!addn.isEmpty())
    {
        list.append(addn);
    }
    auto agents = m_components->getProfile()->getAgents();
    for (auto agent : std::as_const(agents))
    {
        QStringList jar, temp1, temp2, temp3;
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

    int min = settings()->get(u"MinMemAlloc"_s).toInt();
    int max = settings()->get(u"MaxMemAlloc"_s).toInt();
    if (min < max)
    {
        args << u"-Xms%1m"_s.arg(min);
        args << u"-Xmx%1m"_s.arg(max);
    }
    else
    {
        args << u"-Xms%1m"_s.arg(max);
        args << u"-Xmx%1m"_s.arg(min);
    }

    // No PermGen in newer java.
    JavaVersion javaVersion = getJavaVersion();
    if (javaVersion.requiresPermGen())
    {
        auto permgen = settings()->get(u"PermGen"_s).toInt();
        if (permgen != 64)
        {
            args << u"-XX:PermSize=%1m"_s.arg(permgen);
        }
    }

    args << u"-Duser.language=en"_s;

    // Modern Java 8 runtimes don't support SHA1, which breaks some old modpacks
    // forge also requires ignoreInvalidMinecraftCertificates on older versions,
    // especially e.g. for liteloader
    if (javaVersion.requiresSecBypass() &&
        m_settings->get(u"IgnoreJavaSecWarn"_s).toBool())
    {
        const auto propPath =
            APPLICATION->getPropertiesPath(u"legacy-jar-security.properties"_s);
        args << QStringLiteral("-Djava.security.properties=%1").arg(propPath);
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
    auto variables = getVariables();
    for (auto it = variables.begin(); it != variables.end(); ++it)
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

static QString replaceTokensIn(QString text, QMap<QString, QString> with)
{
    // TODO: does this still work??
    QString result;
    static const QRegularExpression token_regexp(
        u"\\$\\{(.+)\\}"_s, QRegularExpression::InvertedGreedinessOption);
    QRegularExpressionMatchIterator i = token_regexp.globalMatch(text);
    int lastCapturedEnd = 0;
    while (i.hasNext())
    {
        QRegularExpressionMatch match = i.next();
        // mid() takes a length, not an end position
        result.append(
            text.mid(lastCapturedEnd, match.capturedStart() - lastCapturedEnd));
        QString key = match.captured(1);
        auto iter = with.find(key);
        if (iter != with.end())
        {
            result.append(*iter);
        }
        lastCapturedEnd = match.capturedEnd();
    }
    result.append(text.mid(lastCapturedEnd));
    return result;
}

QStringList MinecraftInstance::processMinecraftArgs(
    AuthSessionPtr session, MinecraftServerTargetPtr serverToJoin) const
{
    auto profile = m_components->getProfile();
    QString args_pattern = profile->getMinecraftArguments();
    for (const auto& tweaker : profile->getTweakers())
    {
        args_pattern += u" --tweakClass "_s + tweaker;
    }

    if (serverToJoin && !serverToJoin->address.isEmpty())
    {
        if (supportsQuickPlay())
        {
            QString host = serverToJoin->address;
            if (host.contains(u':'))
            {
                host = u'[' + host + u']';
            }
            args_pattern += u" --quickPlayMultiplayer "_s + host + u':' +
                            QString::number(serverToJoin->port);
        }
        else
        {
            args_pattern += u" --server "_s + serverToJoin->address;
            args_pattern += u" --port "_s + QString::number(serverToJoin->port);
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

    QString absRootDir = QDir(gameRoot()).absolutePath();
    token_mapping[u"game_directory"_s] = absRootDir;
    QString absAssetsDir = QDir(u"assets/"_s).absolutePath();
    auto assets = profile->getMinecraftAssets();
    token_mapping[u"game_assets"_s] =
        AssetsUtils::getAssetsDir(assets->id, resourcesDir()).absolutePath();

    // 1.7.3+ assets tokens
    token_mapping[u"assets_root"_s] = absAssetsDir;
    token_mapping[u"assets_index_name"_s] = assets->id;

    QStringList parts = args_pattern.split(u' ', Qt::SkipEmptyParts);
    for (int i = 0; i < parts.length(); i++)
    {
        parts[i] = replaceTokensIn(parts[i], token_mapping);
    }
    return parts;
}

QString MinecraftInstance::createLaunchScript(
    AuthSessionPtr session, MinecraftServerTargetPtr serverToJoin)
{
    QString launchScript;

    auto profile = m_components->getProfile();

    auto mainClass = getMainClass();
    if (!mainClass.isEmpty())
    {
        launchScript += u"mainClass "_s + mainClass + u"\n"_s;
    }
    auto appletClass = profile->getAppletClass();
    if (!appletClass.isEmpty())
    {
        launchScript += u"appletClass "_s + appletClass + u"\n"_s;
    }

    const bool quickPlay = supportsQuickPlay();
    if (!quickPlay && serverToJoin && !serverToJoin->address.isEmpty())
    {
        launchScript += u"serverAddress "_s + serverToJoin->address + u"\n"_s;
        launchScript +=
            u"serverPort "_s + QString::number(serverToJoin->port) + u"\n"_s;
    }

    // generic minecraft params
    for (const auto& param : processMinecraftArgs(
             session, quickPlay ? serverToJoin : nullptr /* Otherwise the server
                                 parameters are handled by the launch script */
             ))
    {
        launchScript += u"param "_s + param + u"\n"_s;
    }

    // window size, title and state, legacy
    {
        QString windowParams;
        if (settings()->get(u"LaunchMaximized"_s).toBool())
        {
            windowParams = u"max"_s;
        }
        else
        {
            windowParams =
                u"%1x%2"_s
                    .arg(settings()->get(u"MinecraftWinWidth"_s).toInt())
                    .arg(settings()->get(u"MinecraftWinHeight"_s).toInt());
        }
        launchScript += u"windowTitle "_s + windowTitle() + u"\n"_s;
        launchScript += u"windowParams "_s + windowParams + u"\n"_s;
    }

    // legacy auth
    if (session)
    {
        launchScript += u"userName "_s + session->player_name + u"\n"_s;
        launchScript += u"sessionId "_s + session->session + u"\n"_s;
    }

    // libraries and class path.
    {
        QStringList jars, nativeJars;
        profile->getLibraryFiles(runtimeContext(), jars, nativeJars,
                                 getLocalLibraryPath(), binRoot());
        for (const auto& file : std::as_const(jars))
        {
            launchScript += u"cp "_s + file + u"\n"_s;
        }
        for (const auto& file : std::as_const(nativeJars))
        {
            launchScript += u"ext "_s + file + u"\n"_s;
        }
        launchScript += u"natives "_s + getNativePath() + u"\n"_s;
    }

    for (const auto& trait : profile->getTraits())
    {
        launchScript += u"traits "_s + trait + u"\n"_s;
    }
    launchScript += u"launcher onesix\n"_s;
    // qDebug() << "Generated launch script:" << launchScript;
    return launchScript;
}

namespace
{
void printLibFile(QStringList& out, const QString& path)
{
    QFileInfo info(path);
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
    auto aName = first->fileinfo().completeBaseName();
    auto bName = second->fileinfo().completeBaseName();
    return aName.localeAwareCompare(bName) < 0;
}

void printModList(QStringList& out, const QString& label, ModFolderModel& model)
{
    if (model.size())
    {
        out << u"%1:"_s.arg(label);
        auto modList = model.allMods();
        std::sort(modList.begin(), modList.end(), modFileNameLess<Mod*>);
        for (auto mod : std::as_const(modList))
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

void addToFilter(QMap<QString, QString>& filter, QString key, QString value)
{
    if (key.trimmed().size())
    {
        filter[key] = value;
    }
}
}  // namespace

QStringList MinecraftInstance::verboseDescription(
    MinecraftServerTargetPtr serverToJoin)
{
    QStringList out;
    out << u"Main Class:"_s << u"  "_s + getMainClass() << u""_s;
    out << u"Native path:"_s << u"  "_s + getNativePath() << u""_s;

    auto profile = m_components->getProfile();

    auto alltraits = traits();
    if (alltraits.size())
    {
        out << u"Traits:"_s;
        for (const auto& trait : std::as_const(alltraits))
        {
            out << u"traits "_s + trait;
        }
        out << u""_s;
    }

    auto settings = this->settings();
    bool nativeOpenAL = settings->get(u"UseNativeOpenAL"_s).toBool();
    bool nativeGLFW = settings->get(u"UseNativeGLFW"_s).toBool();
    if (nativeOpenAL || nativeGLFW)
    {
        if (nativeOpenAL)
        {
            out << u"Using system OpenAL."_s;
        }
        if (nativeGLFW)
        {
            out << u"Using system GLFW."_s;
        }
        out << u""_s;
    }

    // libraries and class path.
    {
        out << u"Libraries:"_s;
        QStringList jars, nativeJars;
        profile->getLibraryFiles(runtimeContext(), jars, nativeJars,
                                 getLocalLibraryPath(), binRoot());
        for (const auto& file : std::as_const(jars))
        {
            printLibFile(out, file);
        }
        out << u""_s;
        out << u"Native libraries:"_s;
        for (const auto& file : std::as_const(nativeJars))
        {
            printLibFile(out, file);
        }
        out << u""_s;
    }

    printModList(out, u"Mods"_s, *loaderModList());
    printModList(out, u"Core Mods"_s, *coreModList());

    auto& jarMods = profile->getJarMods();
    if (jarMods.size())
    {
        out << u"Jar Mods:"_s;
        for (auto& jarmod : jarMods)
        {
            auto displayname = jarmod->displayName(runtimeContext());
            auto realname = jarmod->filename(runtimeContext());
            if (displayname != realname)
            {
                out << u"  "_s + displayname + u" ("_s + realname + u")"_s;
            }
            else
            {
                out << u"  "_s + realname;
            }
        }
        out << u""_s;
    }

    auto params = processMinecraftArgs(nullptr, serverToJoin);
    out << u"Params:"_s;
    out << u"  "_s + params.join(u' ');
    out << u""_s;

    QString windowParams;
    if (settings->get(u"LaunchMaximized"_s).toBool())
    {
        out << u"Window size: max (if available)"_s;
    }
    else
    {
        auto width = settings->get(u"MinecraftWinWidth"_s).toInt();
        auto height = settings->get(u"MinecraftWinHeight"_s).toInt();
        out << u"Window size: "_s + QString::number(width) + u" x "_s +
                   QString::number(height);
    }
    out << u""_s;
    return out;
}

QMap<QString, QString> MinecraftInstance::createCensorFilterFromSession(
    AuthSessionPtr session)
{
    if (!session)
    {
        return QMap<QString, QString>();
    }
    auto& sessionRef = *session.get();
    QMap<QString, QString> filter;
    if (sessionRef.session != "-"_L1)
    {
        addToFilter(filter, sessionRef.session, tr("<SESSION ID>"));
    }
    if (sessionRef.access_token != "offline"_L1)
    {
        addToFilter(filter, sessionRef.access_token, tr("<ACCESS TOKEN>"));
    }
    if (sessionRef.client_token.size())
    {
        addToFilter(filter, sessionRef.client_token, tr("<CLIENT TOKEN>"));
    }
    addToFilter(filter, sessionRef.uuid, tr("<PROFILE ID>"));

    return filter;
}

MessageLevel::Enum MinecraftInstance::guessLevel(const QString& line,
                                                 MessageLevel::Enum level)
{
    static const QRegularExpression re(
        u"\\[(?<timestamp>[0-9:]+)\\] \\[[^/]+/(?<level>[^\\]]+)\\]"_s);
    auto match = re.match(line);
    if (match.hasMatch())
    {
        // New style logs from log4j
        QString timestamp = match.captured("timestamp");
        QString levelStr = match.captured("level");
        if (levelStr == "INFO"_L1)
        {
            level = MessageLevel::Message;
        }
        if (levelStr == "WARN"_L1)
        {
            level = MessageLevel::Warning;
        }
        if (levelStr == "ERROR"_L1)
        {
            level = MessageLevel::Error;
        }
        if (levelStr == "FATAL"_L1)
        {
            level = MessageLevel::Fatal;
        }
        if (levelStr == "TRACE"_L1 || levelStr == "DEBUG"_L1)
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
    static const QString javaSymbol =
        u"([a-zA-Z_$][a-zA-Z\\d_$]*\\.)+[a-zA-Z_$][a-zA-Z\\d_$]*"_s;
    static const QRegularExpression atJavaSymbolRe(u"\\s+at "_s + javaSymbol);
    static const QRegularExpression causedByRe(u"Caused by: "_s + javaSymbol);
    static const QRegularExpression exceptionRe(
        u"([a-zA-Z_$][a-zA-Z\\d_$]*\\.)+[a-zA-Z_$]?[a-zA-Z\\d_$]*"
        "(Exception|Error|Throwable)"_s);
    static const QRegularExpression moreRe(u"\\.\\.\\. \\d+ more$"_s);
    if (line.contains(u"Exception in thread"_s) || line.contains(atJavaSymbolRe) ||
        line.contains(causedByRe) || line.contains(exceptionRe) ||
        line.contains(moreRe))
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

    QString mcVersion = m_components->getComponentVersion(u"net.minecraft"_s);
    if (mcVersion.isEmpty())
    {
        // Load component info if needed
        m_components->reload(Net::Mode::Offline);
        mcVersion = m_components->getComponentVersion(u"net.minecraft"_s);
    }

    QString description;
    description.append(tr("Minecraft %1").arg(mcVersion));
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
    AuthSessionPtr session, MinecraftServerTargetPtr serverToJoin)
{
    updateRuntimeContext();
    // a runtime picked for a previous launch may not fit anymore, AutoJava
    // decides again
    setRuntimeJavaPath(QString());
    // FIXME: get rid of shared_from_this ...
    auto process = LaunchTask::create(
        std::dynamic_pointer_cast<MinecraftInstance>(shared_from_this()));
    auto pptr = process.get();

    APPLICATION->icons()->saveIcon(
        iconKey(), FS::pathCombine(gameRoot(), u"icon.png"_s), "PNG");

    // print a header
    {
        process->appendStep(makeUniqueQObjectPtr<TextPrint>(
            pptr, QString(u"Minecraft folder is:\n"_s + gameRoot() + u"\n\n"_s),
            MessageLevel::Launcher));
    }

    // check launch method
    QStringList validMethods = {u"LauncherPart"_s, u"DirectJava"_s};
    QString method = launchMethod();
    if (!validMethods.contains(method))
    {
        process->appendStep(makeUniqueQObjectPtr<TextPrint>(
            pptr,
            QString(u"Selected launch method \""_s + method +
                    u"\" is not valid.\n"_s),
            MessageLevel::Fatal));
        m_launchProcess = std::move(process);
        Q_EMIT launchTaskChanged(m_launchProcess.get());
        return m_launchProcess.get();
    }

    // create the .minecraft folder and server-resource-packs (workaround for
    // Minecraft bug MCL-3732)
    {
        process->appendStep(makeUniqueQObjectPtr<CreateGameFolders>(pptr));
    }

    if (!serverToJoin && settings()->get(u"JoinServerOnLaunch"_s).toBool())
    {
        QString fullAddress =
            settings()->get(u"JoinServerOnLaunchAddress"_s).toString();
        serverToJoin.reset(new MinecraftServerTarget(
            MinecraftServerTarget::parse(fullAddress)));
    }

    if (serverToJoin && !serverToJoin->address.isEmpty() &&
        serverToJoin->port == 25565 && !supportsQuickPlay() &&
        !QHostAddress().setAddress(serverToJoin->address))
    {
        // Resolve server address to join on launch
        auto step = makeUniqueQObjectPtr<LookupServerAddress>(pptr);
        step->setLookupAddress(serverToJoin->address);
        step->setOutputAddressPtr(serverToJoin);
        process->appendStep(std::move(step));
    }

    // run pre-launch command if that's needed
    if (getPreLaunchCommand().size())
    {
        auto step = makeUniqueQObjectPtr<PreLaunchCommand>(pptr);
        step->setWorkingDirectory(gameRoot());
        process->appendStep(std::move(step));
    }

    m_yggdrasil_javaagent = QString();
    Version instance_ver{
        getPackProfile()->getComponentVersion(u"net.minecraft"_s)};
    if (!session->authlib_injector_base_url.isNull())
    {
        if (m_settings->get(u"UseLoki"_s).toBool() || instance_ver.isPreAuthlib())
        {
            process->appendStep(makeUniqueQObjectPtr<ConfigureLoki>(
                pptr, session->authlib_injector_base_url,
                &m_yggdrasil_javaagent));
        }
        else
        {
            process->appendStep(makeUniqueQObjectPtr<ConfigureAuthlibInjector>(
                pptr, session->authlib_injector_base_url,
                &m_yggdrasil_javaagent));
        }
    }

    // if we aren't in offline mode,.
    bool online = session->status != AuthSession::PlayableOffline;
    if (online)
    {
        if (!session->demo)
        {
            process->appendStep(
                makeUniqueQObjectPtr<ClaimAccount>(pptr, session));
        }
        process->appendStep(makeUniqueQObjectPtr<Update>(
            pptr, Task::Ptr(new MinecraftUpdate(
                      this, MinecraftUpdate::Part::Components))));
    }
    else
    {
        process->appendStep(
            makeUniqueQObjectPtr<Update>(pptr, Net::Mode::Offline));
    }

    // pick or download a fitting Java, then check it. Both need the resolved
    // components from the update.
    {
        process->appendStep(makeUniqueQObjectPtr<AutoJava>(pptr));
        process->appendStep(makeUniqueQObjectPtr<CheckJava>(pptr));
    }

    // download libraries and assets only now: which natives they need depends
    // on the architecture of the Java that was picked
    if (online)
    {
        process->appendStep(makeUniqueQObjectPtr<Update>(
            pptr,
            Task::Ptr(new MinecraftUpdate(this, MinecraftUpdate::Part::Files))));
    }

    // if there are any jar mods
    {
        process->appendStep(makeUniqueQObjectPtr<ModMinecraftJar>(pptr));
    }

    // Scan mods folders for mods
    {
        process->appendStep(makeUniqueQObjectPtr<ScanModFolders>(pptr));
    }

    // print some instance info here...
    {
        process->appendStep(
            makeUniqueQObjectPtr<PrintInstanceInfo>(pptr, serverToJoin));
    }

    // extract native jars if needed
    {
        process->appendStep(makeUniqueQObjectPtr<ExtractNatives>(pptr));
    }

    // reconstruct assets if needed
    {
        process->appendStep(makeUniqueQObjectPtr<ReconstructAssets>(pptr));
    }

    // verify that minimum Java requirements are met
    {
        process->appendStep(makeUniqueQObjectPtr<VerifyJavaInstall>(pptr));
    }

    {
        // actually launch the game
        method = launchMethod();
        if (method == "LauncherPart"_L1)
        {
            auto step = makeUniqueQObjectPtr<LauncherPartLaunch>(pptr);
            step->setWorkingDirectory(gameRoot());
            step->setAuthSession(session);
            step->setServerToJoin(serverToJoin);
            process->appendStep(std::move(step));
        }
        else if (method == "DirectJava"_L1)
        {
            auto step = makeUniqueQObjectPtr<DirectJavaLaunch>(pptr);
            step->setWorkingDirectory(gameRoot());
            step->setAuthSession(session);
            step->setServerToJoin(serverToJoin);
            process->appendStep(std::move(step));
        }
    }

    // run post-exit command if that's needed
    if (getPostExitCommand().size())
    {
        auto step = makeUniqueQObjectPtr<PostLaunchCommand>(pptr);
        step->setWorkingDirectory(gameRoot());
        process->appendStep(std::move(step));
    }
    process->setCensorFilter(createCensorFilterFromSession(session));
    if (m_settings->get(u"QuitAfterGameStop"_s).toBool())
    {
        auto step = makeUniqueQObjectPtr<QuitAfterGameStop>(pptr);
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
        bool is_indexed =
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
        bool is_indexed =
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
    for (const auto& jarmod : profile->getJarMods())
    {
        QStringList jar, temp1, temp2, temp3;
        jarmod->getApplicableFiles(runtimeContext(), jar, temp1, temp2, temp3,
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
    for (const auto& jarmod : profile->getJarMods())
    {
        QStringList jar, temp1, temp2, temp3;
        jarmod->getApplicableFiles(runtimeContext(), jar, temp1, temp2, temp3,
                                   jarmodsPath().absolutePath());
        // QString filePath =
        // jarmodsPath().absoluteFilePath(jarmod->filename(currentSystem));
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
