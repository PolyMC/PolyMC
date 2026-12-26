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
    auto javaOverride = m_settings->registerSetting("OverrideJava", false);
    auto locationOverride =
        m_settings->registerSetting("OverrideJavaLocation", false);
    auto argsOverride = m_settings->registerSetting("OverrideJavaArgs", false);

    // combinations
    auto javaOrLocation = std::make_shared<OrSetting>(
        "JavaOrLocationOverride", javaOverride, locationOverride);
    auto javaOrArgs = std::make_shared<OrSetting>("JavaOrArgsOverride",
                                                  javaOverride, argsOverride);

    if (auto global_settings = globalSettings())
    {
        m_settings->registerOverride(global_settings->getSetting("JavaPath"),
                                     javaOrLocation);
        m_settings->registerOverride(global_settings->getSetting("JvmArgs"),
                                     javaOrArgs);
        m_settings->registerOverride(
            global_settings->getSetting("IgnoreJavaCompatibility"),
            javaOrLocation);
        m_settings->registerOverride(
            global_settings->getSetting("IgnoreJavaSecWarn"), javaOrLocation);

        // special!
        m_settings->registerPassthrough(
            global_settings->getSetting("JavaTimestamp"), javaOrLocation);
        m_settings->registerPassthrough(
            global_settings->getSetting("JavaVersion"), javaOrLocation);
        m_settings->registerPassthrough(
            global_settings->getSetting("JavaArchitecture"), javaOrLocation);
        m_settings->registerPassthrough(
            global_settings->getSetting("JavaRealArchitecture"),
            javaOrLocation);
        m_settings->registerPassthrough(
            global_settings->getSetting("JavaVendor"), javaOrLocation);

        // Window Size
        auto windowSetting =
            m_settings->registerSetting("OverrideWindow", false);
        m_settings->registerOverride(
            global_settings->getSetting("LaunchMaximized"), windowSetting);
        m_settings->registerOverride(
            global_settings->getSetting("MinecraftWinWidth"), windowSetting);
        m_settings->registerOverride(
            global_settings->getSetting("MinecraftWinHeight"), windowSetting);

        // Memory
        auto memorySetting =
            m_settings->registerSetting("OverrideMemory", false);
        m_settings->registerOverride(global_settings->getSetting("MinMemAlloc"),
                                     memorySetting);
        m_settings->registerOverride(global_settings->getSetting("MaxMemAlloc"),
                                     memorySetting);
        m_settings->registerOverride(global_settings->getSetting("PermGen"),
                                     memorySetting);

        // Minecraft launch method
        auto launchMethodOverride =
            m_settings->registerSetting("OverrideMCLaunchMethod", false);
        m_settings->registerOverride(
            global_settings->getSetting("MCLaunchMethod"),
            launchMethodOverride);

        // Native library workarounds
        auto nativeLibraryWorkaroundsOverride =
            m_settings->registerSetting("OverrideNativeWorkarounds", false);
        m_settings->registerOverride(
            global_settings->getSetting("UseNativeOpenAL"),
            nativeLibraryWorkaroundsOverride);
        m_settings->registerOverride(
            global_settings->getSetting("UseNativeGLFW"),
            nativeLibraryWorkaroundsOverride);

        // Peformance related options
        auto performanceOverride =
            m_settings->registerSetting("OverridePerformance", false);
        m_settings->registerOverride(
            global_settings->getSetting("EnableFeralGamemode"),
            performanceOverride);
        m_settings->registerOverride(
            global_settings->getSetting("EnableMangoHud"), performanceOverride);
        m_settings->registerOverride(
            global_settings->getSetting("UseDiscreteGpu"), performanceOverride);

        // Miscellaneous
        auto miscellaneousOverride =
            m_settings->registerSetting("OverrideMiscellaneous", false);
        m_settings->registerOverride(
            global_settings->getSetting("CloseAfterLaunch"),
            miscellaneousOverride);
        m_settings->registerOverride(
            global_settings->getSetting("QuitAfterGameStop"),
            miscellaneousOverride);

        // Alternative Yggdrasil agent
        auto agentOverride =
            m_settings->registerSetting("OverrideAgent", false);
        m_settings->registerOverride(global_settings->getSetting("UseLoki"),
                                     agentOverride);

        m_settings->set("InstanceType", "OneSix");
    }

    // Join server on launch, this does not have a global override
    m_settings->registerSetting("JoinServerOnLaunch", false);
    m_settings->registerSetting("JoinServerOnLaunchAddress", "");

    // Account override
    m_settings->registerSetting("OverrideAccount", false);
    m_settings->registerSetting("OverrideAccountProfileId", "");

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
    return "Minecraft";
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
    QFileInfo mcDir(FS::pathCombine(instanceRoot(), "minecraft"));
    QFileInfo dotMCDir(FS::pathCombine(instanceRoot(), ".minecraft"));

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
    return FS::pathCombine(gameRoot(), "bin");
}

QString MinecraftInstance::getNativePath() const
{
    QDir natives_dir(FS::pathCombine(instanceRoot(), "natives/"));
    return natives_dir.absolutePath();
}

QString MinecraftInstance::getLocalLibraryPath() const
{
    QDir libraries_dir(FS::pathCombine(instanceRoot(), "libraries/"));
    return libraries_dir.absolutePath();
}

bool MinecraftInstance::supportsDemo() const
{
    Version instance_ver{
        getPackProfile()->getComponentVersion("net.minecraft")};
    // Demo mode was introduced in 1.3.1:
    // https://minecraft.wiki/w/Demo_mode#History
    // FIXME: Due to Version constraints atm, this can't handle well non-release
    // versions
    return instance_ver >= Version("1.3.1");
}

bool MinecraftInstance::supportsQuickPlay() const
{
    static const QDateTime quickPlayIntroduced(QDate(2023, 4, 5), QTime(0, 0),
                                               QTimeZone::UTC);
    auto component = getPackProfile()->getComponent("net.minecraft");
    return component &&
           component->getReleaseDateTime() >= quickPlayIntroduced;
}

QString MinecraftInstance::jarModsDir() const
{
    QDir jarmods_dir(FS::pathCombine(instanceRoot(), "jarmods/"));
    return jarmods_dir.absolutePath();
}

QString MinecraftInstance::modsRoot() const
{
    return FS::pathCombine(gameRoot(), "mods");
}

QString MinecraftInstance::modsCacheLocation() const
{
    return FS::pathCombine(instanceRoot(), "mods.cache");
}

QString MinecraftInstance::coreModsDir() const
{
    return FS::pathCombine(gameRoot(), "coremods");
}

QString MinecraftInstance::resourcePacksDir() const
{
    return FS::pathCombine(gameRoot(), "resourcepacks");
}

QString MinecraftInstance::texturePacksDir() const
{
    return FS::pathCombine(gameRoot(), "texturepacks");
}

QString MinecraftInstance::shaderPacksDir() const
{
    return FS::pathCombine(gameRoot(), "shaderpacks");
}

QString MinecraftInstance::instanceConfigFolder() const
{
    return FS::pathCombine(gameRoot(), "config");
}

QString MinecraftInstance::libDir() const
{
    return FS::pathCombine(gameRoot(), "lib");
}

QString MinecraftInstance::worldDir() const
{
    return FS::pathCombine(gameRoot(), "saves");
}

QString MinecraftInstance::resourcesDir() const
{
    return FS::pathCombine(gameRoot(), "resources");
}

QDir MinecraftInstance::librariesPath() const
{
    return QDir::current().absoluteFilePath("libraries");
}

QDir MinecraftInstance::jarmodsPath() const
{
    return QDir(jarModsDir());
}

QDir MinecraftInstance::versionsPath() const
{
    return QDir::current().absoluteFilePath("versions");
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
        list.append({"-Dfml.ignoreInvalidMinecraftCertificates=true",
                     "-Dfml.ignorePatchDiscrepancies=true"});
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
            "-javaagent:" + jar[0] +
            (agent->argument().isEmpty() ? QString()
                                         : QString("=" + agent->argument())));
    }
    return list;
}

QStringList MinecraftInstance::javaArguments()
{
    QStringList args;

    if (!m_yggdrasil_javaagent.isNull())
    {
        args.append(QString("-javaagent:%1").arg(m_yggdrasil_javaagent));
    }

    // custom args go first. we want to override them if we have our own here.
    args.append(extraArguments());

    // OSX dock icon and name
#ifdef Q_OS_MACOS
    args << "-Xdock:icon=icon.png";
    args << QString("-Xdock:name=\"%1\"").arg(windowTitle());
#endif
    // HACK: fix issues on macOS with 1.13 snapshots
    // NOTE: Oracle Java option. if there are alternate jvm implementations,
    // this would be the place to customize this for them
#ifdef Q_OS_MACOS
    if (traits().contains("FirstThreadOnMacOS"))
    {
        args << QString("-XstartOnFirstThread");
    }
#endif

    // HACK: Stupid hack for Intel drivers. See:
    // https://mojang.atlassian.net/browse/MCL-767
#ifdef Q_OS_WIN32
    args << QString(
        "-XX:HeapDumpPath=MojangTricksIntelDriversForPerformance_javaw.exe_"
        "minecraft.exe.heapdump");
#endif

    int min = settings()->get("MinMemAlloc").toInt();
    int max = settings()->get("MaxMemAlloc").toInt();
    if (min < max)
    {
        args << QString("-Xms%1m").arg(min);
        args << QString("-Xmx%1m").arg(max);
    }
    else
    {
        args << QString("-Xms%1m").arg(max);
        args << QString("-Xmx%1m").arg(min);
    }

    // No PermGen in newer java.
    JavaVersion javaVersion = getJavaVersion();
    if (javaVersion.requiresPermGen())
    {
        auto permgen = settings()->get("PermGen").toInt();
        if (permgen != 64)
        {
            args << QString("-XX:PermSize=%1m").arg(permgen);
        }
    }

    args << "-Duser.language=en";

    // Modern Java 8 runtimes don't support SHA1, which breaks some old modpacks
    // forge also requires ignoreInvalidMinecraftCertificates on older versions,
    // especially e.g. for liteloader
    if (javaVersion.requiresSecBypass() &&
        m_settings->get("IgnoreJavaSecWarn").toBool())
    {
        const auto propPath =
            APPLICATION->getPropertiesPath("legacy-jar-security.properties");
        args << QStringLiteral("-Djava.security.properties=%1").arg(propPath);
        args << "-Dfml.ignoreInvalidMinecraftCertificates=true";
    }

    return args;
}

QMap<QString, QString> MinecraftInstance::getVariables()
{
    QMap<QString, QString> out;
    out.insert("INST_NAME", name());
    out.insert("INST_ID", id());
    out.insert("INST_DIR", QDir(instanceRoot()).absolutePath());
    out.insert("INST_MC_DIR", QDir(gameRoot()).absolutePath());
    out.insert("INST_JAVA", javaPath());
    out.insert("INST_JAVA_ARGS", javaArguments().join(' '));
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
    if (settings()->get("EnableMangoHud").toBool() &&
        APPLICATION->capabilities() & Application::SupportsMangoHud)
    {
        auto preload =
            env.value("LD_PRELOAD", "") + ":" + APPLICATION->chosenmango();

        env.insert("LD_PRELOAD", preload);
        env.insert("MANGOHUD", "1");
    }

    if (settings()->get("UseDiscreteGpu").toBool())
    {
        // Open Source Drivers
        env.insert("DRI_PRIME", "1");
        // Proprietary Nvidia Drivers
        env.insert("__NV_PRIME_RENDER_OFFLOAD", "1");
        env.insert("__VK_LAYER_NV_optimus", "NVIDIA_only");
        env.insert("__GLX_VENDOR_LIBRARY_NAME", "nvidia");
    }
#endif

    return env;
}

static QString replaceTokensIn(QString text, QMap<QString, QString> with)
{
    // TODO: does this still work??
    QString result;
    static const QRegularExpression token_regexp(
        "\\$\\{(.+)\\}", QRegularExpression::InvertedGreedinessOption);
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
        args_pattern += " --tweakClass " + tweaker;
    }

    if (serverToJoin && !serverToJoin->address.isEmpty())
    {
        if (supportsQuickPlay())
        {
            QString host = serverToJoin->address;
            if (host.contains(':'))
            {
                host = '[' + host + ']';
            }
            args_pattern += " --quickPlayMultiplayer " + host + ':' +
                            QString::number(serverToJoin->port);
        }
        else
        {
            args_pattern += " --server " + serverToJoin->address;
            args_pattern += " --port " + QString::number(serverToJoin->port);
        }
    }

    QMap<QString, QString> token_mapping;
    // yggdrasil!
    if (session)
    {
        // token_mapping["auth_username"] = session->username;
        token_mapping["auth_session"] = session->session;
        token_mapping["auth_access_token"] = session->access_token;
        token_mapping["auth_player_name"] = session->player_name;
        token_mapping["auth_uuid"] = session->uuid;
        token_mapping["user_properties"] = session->serializeUserProperties();
        token_mapping["user_type"] = session->user_type;
        if (session->demo)
        {
            args_pattern += " --demo";
        }
    }

    token_mapping["profile_name"] = name();
    token_mapping["version_name"] = profile->getMinecraftVersion();
    token_mapping["version_type"] = profile->getMinecraftVersionType();

    QString absRootDir = QDir(gameRoot()).absolutePath();
    token_mapping["game_directory"] = absRootDir;
    QString absAssetsDir = QDir("assets/").absolutePath();
    auto assets = profile->getMinecraftAssets();
    token_mapping["game_assets"] =
        AssetsUtils::getAssetsDir(assets->id, resourcesDir()).absolutePath();

    // 1.7.3+ assets tokens
    token_mapping["assets_root"] = absAssetsDir;
    token_mapping["assets_index_name"] = assets->id;

    QStringList parts = args_pattern.split(' ', Qt::SkipEmptyParts);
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
        launchScript += "mainClass " + mainClass + "\n";
    }
    auto appletClass = profile->getAppletClass();
    if (!appletClass.isEmpty())
    {
        launchScript += "appletClass " + appletClass + "\n";
    }

    const bool quickPlay = supportsQuickPlay();
    if (!quickPlay && serverToJoin && !serverToJoin->address.isEmpty())
    {
        launchScript += "serverAddress " + serverToJoin->address + "\n";
        launchScript +=
            "serverPort " + QString::number(serverToJoin->port) + "\n";
    }

    // generic minecraft params
    for (const auto& param : processMinecraftArgs(
             session, quickPlay ? serverToJoin : nullptr /* Otherwise the server
                                 parameters are handled by the launch script */
             ))
    {
        launchScript += "param " + param + "\n";
    }

    // window size, title and state, legacy
    {
        QString windowParams;
        if (settings()->get("LaunchMaximized").toBool())
        {
            windowParams = "max";
        }
        else
        {
            windowParams =
                QString("%1x%2")
                    .arg(settings()->get("MinecraftWinWidth").toInt())
                    .arg(settings()->get("MinecraftWinHeight").toInt());
        }
        launchScript += "windowTitle " + windowTitle() + "\n";
        launchScript += "windowParams " + windowParams + "\n";
    }

    // legacy auth
    if (session)
    {
        launchScript += "userName " + session->player_name + "\n";
        launchScript += "sessionId " + session->session + "\n";
    }

    // libraries and class path.
    {
        QStringList jars, nativeJars;
        profile->getLibraryFiles(runtimeContext(), jars, nativeJars,
                                 getLocalLibraryPath(), binRoot());
        for (const auto& file : std::as_const(jars))
        {
            launchScript += "cp " + file + "\n";
        }
        for (const auto& file : std::as_const(nativeJars))
        {
            launchScript += "ext " + file + "\n";
        }
        launchScript += "natives " + getNativePath() + "\n";
    }

    for (const auto& trait : profile->getTraits())
    {
        launchScript += "traits " + trait + "\n";
    }
    launchScript += "launcher onesix\n";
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
        out << "  " + path;
    }
    else
    {
        out << "  " + path + " (missing)";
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
        out << QString("%1:").arg(label);
        auto modList = model.allMods();
        std::sort(modList.begin(), modList.end(), modFileNameLess<Mod*>);
        for (auto mod : std::as_const(modList))
        {
            if (mod->type() == ResourceType::FOLDER)
            {
                out << QStringLiteral("  [🖿] ") +
                           mod->fileinfo().completeBaseName() + " (folder)";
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
                           mod->fileinfo().completeBaseName() + " (disabled)";
            }
        }
        out << "";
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
    out << "Main Class:" << "  " + getMainClass() << "";
    out << "Native path:" << "  " + getNativePath() << "";

    auto profile = m_components->getProfile();

    auto alltraits = traits();
    if (alltraits.size())
    {
        out << "Traits:";
        for (const auto& trait : std::as_const(alltraits))
        {
            out << "traits " + trait;
        }
        out << "";
    }

    auto settings = this->settings();
    bool nativeOpenAL = settings->get("UseNativeOpenAL").toBool();
    bool nativeGLFW = settings->get("UseNativeGLFW").toBool();
    if (nativeOpenAL || nativeGLFW)
    {
        if (nativeOpenAL)
        {
            out << "Using system OpenAL.";
        }
        if (nativeGLFW)
        {
            out << "Using system GLFW.";
        }
        out << "";
    }

    // libraries and class path.
    {
        out << "Libraries:";
        QStringList jars, nativeJars;
        profile->getLibraryFiles(runtimeContext(), jars, nativeJars,
                                 getLocalLibraryPath(), binRoot());
        for (const auto& file : std::as_const(jars))
        {
            printLibFile(out, file);
        }
        out << "";
        out << "Native libraries:";
        for (const auto& file : std::as_const(nativeJars))
        {
            printLibFile(out, file);
        }
        out << "";
    }

    printModList(out, "Mods", *loaderModList());
    printModList(out, "Core Mods", *coreModList());

    auto& jarMods = profile->getJarMods();
    if (jarMods.size())
    {
        out << "Jar Mods:";
        for (auto& jarmod : jarMods)
        {
            auto displayname = jarmod->displayName(runtimeContext());
            auto realname = jarmod->filename(runtimeContext());
            if (displayname != realname)
            {
                out << "  " + displayname + " (" + realname + ")";
            }
            else
            {
                out << "  " + realname;
            }
        }
        out << "";
    }

    auto params = processMinecraftArgs(nullptr, serverToJoin);
    out << "Params:";
    out << "  " + params.join(' ');
    out << "";

    QString windowParams;
    if (settings->get("LaunchMaximized").toBool())
    {
        out << "Window size: max (if available)";
    }
    else
    {
        auto width = settings->get("MinecraftWinWidth").toInt();
        auto height = settings->get("MinecraftWinHeight").toInt();
        out << "Window size: " + QString::number(width) + " x " +
                   QString::number(height);
    }
    out << "";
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
    if (sessionRef.session != "-")
    {
        addToFilter(filter, sessionRef.session, tr("<SESSION ID>"));
    }
    if (sessionRef.access_token != "offline")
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
        "\\[(?<timestamp>[0-9:]+)\\] \\[[^/]+/(?<level>[^\\]]+)\\]");
    auto match = re.match(line);
    if (match.hasMatch())
    {
        // New style logs from log4j
        QString timestamp = match.captured("timestamp");
        QString levelStr = match.captured("level");
        if (levelStr == "INFO")
        {
            level = MessageLevel::Message;
        }
        if (levelStr == "WARN")
        {
            level = MessageLevel::Warning;
        }
        if (levelStr == "ERROR")
        {
            level = MessageLevel::Error;
        }
        if (levelStr == "FATAL")
        {
            level = MessageLevel::Fatal;
        }
        if (levelStr == "TRACE" || levelStr == "DEBUG")
        {
            level = MessageLevel::Debug;
        }
    }
    else
    {
        // Old style forge logs
        if (line.contains("[INFO]") || line.contains("[CONFIG]") ||
            line.contains("[FINE]") || line.contains("[FINER]") ||
            line.contains("[FINEST]"))
        {
            level = MessageLevel::Message;
        }
        if (line.contains("[SEVERE]") || line.contains("[STDERR]"))
        {
            level = MessageLevel::Error;
        }
        if (line.contains("[WARNING]"))
        {
            level = MessageLevel::Warning;
        }
        if (line.contains("[DEBUG]"))
        {
            level = MessageLevel::Debug;
        }
    }
    if (line.contains("overwriting existing"))
    {
        return MessageLevel::Fatal;
    }
    // NOTE: this diverges from the real regexp. no unicode, the first section
    // is + instead of *
    static const QString javaSymbol =
        "([a-zA-Z_$][a-zA-Z\\d_$]*\\.)+[a-zA-Z_$][a-zA-Z\\d_$]*";
    static const QRegularExpression atJavaSymbolRe("\\s+at " + javaSymbol);
    static const QRegularExpression causedByRe("Caused by: " + javaSymbol);
    static const QRegularExpression exceptionRe(
        "([a-zA-Z_$][a-zA-Z\\d_$]*\\.)+[a-zA-Z_$]?[a-zA-Z\\d_$]*"
        "(Exception|Error|Throwable)");
    static const QRegularExpression moreRe("\\.\\.\\. \\d+ more$");
    if (line.contains("Exception in thread") || line.contains(atJavaSymbolRe) ||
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
        std::make_shared<RegexpMatcher>(".*\\.log(\\.[0-9]*)?(\\.gz)?$"));
    combined->add(std::make_shared<RegexpMatcher>("crash-.*\\.txt"));
    combined->add(std::make_shared<RegexpMatcher>("IDMap dump.*\\.txt$"));
    combined->add(std::make_shared<RegexpMatcher>("ModLoader\\.txt(\\..*)?$"));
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

    QString mcVersion = m_components->getComponentVersion("net.minecraft");
    if (mcVersion.isEmpty())
    {
        // Load component info if needed
        m_components->reload(Net::Mode::Offline);
        mcVersion = m_components->getComponentVersion("net.minecraft");
    }

    QString description;
    description.append(tr("Minecraft %1").arg(mcVersion));
    if (m_settings->get("ShowGameTime").toBool())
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
        iconKey(), FS::pathCombine(gameRoot(), "icon.png"), "PNG");

    // print a header
    {
        process->appendStep(makeUniqueQObjectPtr<TextPrint>(
            pptr, "Minecraft folder is:\n" + gameRoot() + "\n\n",
            MessageLevel::Launcher));
    }

    // check launch method
    QStringList validMethods = {"LauncherPart", "DirectJava"};
    QString method = launchMethod();
    if (!validMethods.contains(method))
    {
        process->appendStep(makeUniqueQObjectPtr<TextPrint>(
            pptr, "Selected launch method \"" + method + "\" is not valid.\n",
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

    if (!serverToJoin && settings()->get("JoinServerOnLaunch").toBool())
    {
        QString fullAddress =
            settings()->get("JoinServerOnLaunchAddress").toString();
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
        getPackProfile()->getComponentVersion("net.minecraft")};
    if (!session->authlib_injector_base_url.isNull())
    {
        if (m_settings->get("UseLoki").toBool() || instance_ver.isPreAuthlib())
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
        if (method == "LauncherPart")
        {
            auto step = makeUniqueQObjectPtr<LauncherPartLaunch>(pptr);
            step->setWorkingDirectory(gameRoot());
            step->setAuthSession(session);
            step->setServerToJoin(serverToJoin);
            process->appendStep(std::move(step));
        }
        else if (method == "DirectJava")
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
    if (m_settings->get("QuitAfterGameStop").toBool())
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
    return settings()->get("MCLaunchMethod").toString();
}

JavaVersion MinecraftInstance::getJavaVersion()
{
    return JavaVersion(settings()->get("JavaVersion").toString());
}

ModFolderModel* MinecraftInstance::loaderModList() const
{
    if (!m_loader_mod_list)
    {
        bool is_indexed =
            !APPLICATION->settings()->get("ModMetadataDisabled").toBool();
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
            !APPLICATION->settings()->get("ModMetadataDisabled").toBool();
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
