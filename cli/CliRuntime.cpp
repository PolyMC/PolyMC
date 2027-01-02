// SPDX-License-Identifier: GPL-3.0-only
/*
 *  PolyMC - Minecraft Launcher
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
 */

#include "CliRuntime.h"

#include "BuildConfig.h"
#include "FileSystem.h"
#include "InstanceList.h"
#include "LocalPeer.h"
#include "java/JavaInstallList.h"
#include "meta/Index.h"
#include "minecraft/MinecraftInstance.h"
#include "minecraft/auth/AccountList.h"
#include "net/HttpMetaCache.h"
#include "settings/SettingsObject.h"
#include "tasks/Task.h"

#include <QCoreApplication>
#include <QDir>
#include <QEventLoop>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkAccessManager>
#include <QNetworkProxy>
#include <QStandardPaths>

#include <cstdio>

using namespace Qt::StringLiterals;

namespace Cli
{

namespace
{

class TaskWaiter final : public QObject
{
    Q_OBJECT
public:
    TaskWaiter(QEventLoop& loop, Runtime& rt, bool emit_status)
        : m_loop(loop), m_rt(rt), m_emit_status(emit_status)
    {
    }

public Q_SLOTS:
    void onFinished()
    {
        m_loop.quit();
    }

    void onStatus(const QString& status)
    {
        if (!m_emit_status || status.isEmpty() || status == m_last_status)
        {
            return;
        }
        m_last_status = status;
        m_rt.printError(status);
    }

private:
    QEventLoop& m_loop;
    Runtime& m_rt;
    bool m_emit_status = false;
    QString m_last_status;
};

void registerCoreSettings(SettingsObject& s)
{
    s.registerSetting(u"InstanceDir"_s, u"instances"_s);
    s.registerSetting({u"CentralModsDir"_s, u"ModsDir"_s}, u"mods"_s);
    s.registerSetting(u"IconsDir"_s, u"icons"_s);

    s.registerSetting(u"ProxyType"_s, u"None"_s);
    s.registerSetting({u"ProxyAddr"_s, u"ProxyHostName"_s}, u"127.0.0.1"_s);
    s.registerSetting(u"ProxyPort"_s, 8080);
    s.registerSetting({u"ProxyUser"_s, u"ProxyUsername"_s}, u""_s);
    s.registerSetting({u"ProxyPass"_s, u"ProxyPassword"_s}, u""_s);

    s.registerSetting({u"MinMemAlloc"_s, u"MinMemoryAlloc"_s}, 512);
    s.registerSetting({u"MaxMemAlloc"_s, u"MaxMemoryAlloc"_s}, 4096);
    s.registerSetting(u"PermGen"_s, 128);
    s.registerSetting(u"JavaPath"_s, u""_s);
    s.registerSetting(u"JavaTimestamp"_s, 0);
    s.registerSetting(u"JavaArchitecture"_s, u""_s);
    s.registerSetting(u"JavaRealArchitecture"_s, u""_s);
    s.registerSetting(u"JavaVersion"_s, u""_s);
    s.registerSetting(u"JavaVendor"_s, u""_s);
    s.registerSetting(u"LastHostname"_s, u""_s);
    s.registerSetting(u"JvmArgs"_s, u""_s);
    s.registerSetting(u"IgnoreJavaCompatibility"_s, false);
    s.registerSetting(u"IgnoreJavaSecWarn"_s, false);
    s.registerSetting(u"IgnoreJavaSymlinks"_s, false);
    s.registerSetting(u"AutomaticJava"_s, true);
    s.registerSetting(u"AutomaticJavaProvider"_s, u"mojang"_s);

    s.registerSetting({u"LaunchMaximized"_s, u"MCWindowMaximize"_s}, false);
    s.registerSetting({u"MinecraftWinWidth"_s, u"MCWindowWidth"_s}, 854);
    s.registerSetting({u"MinecraftWinHeight"_s, u"MCWindowHeight"_s}, 480);

    s.registerSetting(u"UseNativeOpenAL"_s, false);
    s.registerSetting(u"CustomOpenALPath"_s, u""_s);
    s.registerSetting(u"UseNativeGLFW"_s, false);
    s.registerSetting(u"CustomGLFWPath"_s, u""_s);
    s.registerSetting(u"UseNativeSDL"_s, false);
    s.registerSetting(u"CustomSDLPath"_s, u""_s);
    s.registerSetting(u"EnableFeralGamemode"_s, false);
    s.registerSetting(u"EnableMangoHud"_s, false);
    s.registerSetting(u"UseDiscreteGpu"_s, false);
    s.registerSetting(u"UseZink"_s, false);
    s.registerSetting(u"RecordGameTime"_s, true);
    s.registerSetting(u"UseLoki"_s, false);
    s.registerSetting(u"MCLaunchMethod"_s, u"LauncherPart"_s);
    s.registerSetting(u"ModMetadataDisabled"_s, false);
    s.registerSetting(u"ModrinthSources"_s, u"[]"_s);
    s.registerSetting(u"ModrinthToken"_s, u""_s);
    s.registerSetting(u"LastOfflinePlayerName"_s, u""_s);
    s.registerSetting(u"WrapperCommand"_s, u""_s);
    s.registerSetting({u"PreLaunchCommand"_s, u"PreLaunchCmd"_s}, u""_s);
    s.registerSetting({u"PostExitCommand"_s, u"PostExitCmd"_s}, u""_s);
    s.registerSetting(u"MetaURLOverride"_s, u""_s);
    s.registerSetting(u"ResourceURLOverride"_s, u""_s);
    s.registerSetting(u"CloseAfterLaunch"_s, false);
    s.registerSetting(u"QuitAfterGameStop"_s, false);
    s.registerSetting(u"MSAClientIDOverride"_s, u""_s);
    s.registerSetting({u"FlameKeyOverride"_s, u"CFKeyOverride"_s}, u""_s);
    s.registerSetting(u"UserAgentOverride"_s, u""_s);
}

QString resolveRootPath()
{
    const QString bin_dir = QCoreApplication::applicationDirPath();
#if defined(Q_OS_LINUX) || defined(Q_OS_FREEBSD) || defined(Q_OS_OPENBSD)
    return QDir::cleanPath(FS::pathCombine(bin_dir, u".."_s));
#elif defined(Q_OS_MACOS)
    return QDir::cleanPath(FS::pathCombine(bin_dir, u"../.."_s));
#else
    return bin_dir;
#endif
}

}  // namespace

Runtime::Runtime(QString data_dir, QTextStream* out, QTextStream* err)
    : m_prev_services(LauncherServices::current()),
      m_out(out),
      m_err(err),
      m_default_out(stdout, QIODevice::WriteOnly),
      m_default_err(stderr, QIODevice::WriteOnly),
      m_has_explicit_dir(!data_dir.isEmpty()),
      m_data_dir(std::move(data_dir)),
      m_root_path(resolveRootPath())
{
    if (!m_out)
    {
        m_out = &m_default_out;
    }
    if (!m_err)
    {
        m_err = &m_default_err;
    }
    LauncherServices::setCurrent(this);
}

Runtime::~Runtime()
{
    if (m_metacache)
    {
        m_metacache->SaveNow();
    }
    m_instances.reset();
    m_accounts.reset();
    m_javalist.reset();
    m_metadata_index.reset();
    m_metacache.reset();
    m_network.reset();
    m_settings.reset();
    if (m_lock)
    {
        m_lock->unlock();
    }
    if (LauncherServices::current() == this)
    {
        LauncherServices::setCurrent(m_prev_services);
    }
}

void Runtime::setDataDir(QString dir)
{
    m_has_explicit_dir = !dir.isEmpty();
    m_data_dir = std::move(dir);
}

QString Runtime::resolveDefaultDataDir() const
{
    QString data_path = QDir(FS::pathCombine(
                                 QStandardPaths::writableLocation(
                                     QStandardPaths::AppDataLocation),
                                 u".."_s))
                            .absolutePath();
#ifdef Q_OS_LINUX
    const QDir legacy(FS::pathCombine(
        QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation),
        u"polymc"_s));
    if (legacy.exists() && !QDir(data_path).exists())
    {
        data_path = legacy.absolutePath();
    }
#endif
#ifndef Q_OS_MACOS
    if (QFile::exists(FS::pathCombine(m_root_path, u"portable.txt"_s)))
    {
        data_path = m_root_path;
    }
#endif
    return QDir::cleanPath(data_path);
}

void Runtime::ensureDataDirResolved() const
{
    if (m_data_dir.isEmpty())
    {
        m_data_dir = resolveDefaultDataDir();
    }
    else
    {
        m_data_dir = QDir::cleanPath(QFileInfo(m_data_dir).absoluteFilePath());
    }
}

const QString& Runtime::dataDir()
{
    ensureDataDirResolved();
    return m_data_dir;
}

QString Runtime::resolveInstanceDir() const
{
    ensureDataDirResolved();
    const QString configured = settings()->get(u"InstanceDir"_s).toString();
    if (QFileInfo(configured).isAbsolute())
    {
        return QDir::cleanPath(configured);
    }
    return QDir::cleanPath(FS::pathCombine(m_data_dir, configured));
}

QString Runtime::lockFilePath()
{
    const ApplicationId id = ApplicationId::fromPath(dataDir());
    return FS::pathCombine(QDir::tempPath(), id.toString() + u"-lockfile"_s);
}

bool Runtime::isOtherInstanceRunning()
{
    if (m_lock && m_lock->isLocked())
    {
        return false;
    }
    QLockFile probe(lockFilePath());
    probe.setStaleLockTime(0);
    if (probe.tryLock(0))
    {
        probe.unlock();
        return false;
    }
    return probe.error() == QLockFile::LockFailedError;
}

Result<> Runtime::acquireWriteLock()
{
    if (m_lock && m_lock->isLocked())
    {
        return {};
    }
    if (!FS::ensureFolderPathExists(dataDir()))
    {
        return Unexpected(
            u"Failed to create data directory: %1"_s.arg(dataDir()));
    }
    auto lock = std::make_unique<QLockFile>(lockFilePath());
    lock->setStaleLockTime(0);
    if (!lock->tryLock(0))
    {
        if (lock->error() == QLockFile::LockFailedError)
        {
            return Unexpected(
                u"Another PolyMC process is already using %1"_s.arg(dataDir()));
        }
        return Unexpected(
            u"Could not acquire data directory lock for %1"_s.arg(dataDir()));
    }
    m_lock = std::move(lock);
    return {};
}

Result<> Runtime::runTask(Task& task)
{
    QEventLoop loop;
    TaskWaiter waiter(loop, *this, !m_quiet && !m_json);
    QObject::connect(&task, &Task::finished, &waiter, &TaskWaiter::onFinished);
    QObject::connect(&task, &Task::status, &waiter, &TaskWaiter::onStatus);
    task.start();
    if (task.isRunning())
    {
        loop.exec();
    }
    if (task.wasSuccessful())
    {
        return {};
    }
    const QString reason = task.failReason();
    return Unexpected(reason.isEmpty() ? u"Operation failed."_s : reason);
}

Result<InstancePtr> Runtime::findInstance(QStringView query)
{
    auto* list = instances();
    if (!list)
    {
        return Unexpected(u"Could not load instances."_s);
    }

    const QString needle = query.toString();
    if (needle.startsWith("id:"_L1))
    {
        const QString id = needle.sliced(3);
        if (auto inst = list->getInstanceById(id))
        {
            return inst;
        }
        return Unexpected(u"Instance '%1' not found."_s.arg(id));
    }

    if (auto exact = list->getInstanceById(needle))
    {
        return exact;
    }

    QList<InstancePtr> matches;
    for (int i = 0; i < list->count(); ++i)
    {
        const auto inst = list->at(i);
        if (inst && inst->name() == needle)
        {
            matches.append(inst);
        }
    }
    if (matches.size() == 1)
    {
        return matches.first();
    }
    if (matches.size() > 1)
    {
        QStringList ids;
        for (const auto& inst : matches)
        {
            ids.append(inst->id());
        }
        return Unexpected(
            u"Ambiguous instance '%1' (matching IDs: %2). Use id:<ID>."_s.arg(
                needle, ids.join(u", "_s)));
    }
    return Unexpected(u"Instance '%1' not found."_s.arg(needle));
}

void Runtime::printLine(QStringView line)
{
    if (m_quiet && !m_json)
    {
        return;
    }
    *m_out << line << u'\n';
    m_out->flush();
}

void Runtime::printError(QStringView message)
{
    *m_err << message << u'\n';
    m_err->flush();
}

void Runtime::printJson(const QJsonValue& value)
{
    QJsonDocument doc;
    if (value.isArray())
    {
        doc.setArray(value.toArray());
    }
    else if (value.isObject())
    {
        doc.setObject(value.toObject());
    }
    else
    {
        QJsonObject obj;
        obj[u"value"_s] = value;
        doc.setObject(obj);
    }
    *m_out << QString::fromUtf8(doc.toJson(QJsonDocument::Compact)) << u'\n';
    m_out->flush();
}

int Runtime::fail(QStringView message, int code)
{
    if (m_json)
    {
        QJsonObject err;
        err[u"error"_s] = message.toString();
        err[u"code"_s] = code;
        printJson(err);
    }
    else
    {
        printError(message);
    }
    return code;
}

std::shared_ptr<SettingsObject> Runtime::settings() const
{
    if (!m_settings)
    {
        ensureDataDirResolved();
        const QString cfg =
            FS::pathCombine(m_data_dir, QString::fromUtf8(BuildConfig.LAUNCHER_CONFIGFILE));
        m_settings = std::make_shared<SettingsObject>(cfg);
        registerCoreSettings(*m_settings);
    }
    return m_settings;
}

void Runtime::applyProxySettings()
{
    const auto s = settings();
    const QString type = s->get(u"ProxyType"_s).toString();
    const QString addr = s->get(u"ProxyAddr"_s).toString();
    const quint16 port = static_cast<quint16>(s->get(u"ProxyPort"_s).toInt());
    const QString user = s->get(u"ProxyUser"_s).toString();
    const QString pass = s->get(u"ProxyPass"_s).toString();

    if (type == "None"_L1)
    {
        QNetworkProxyFactory::setUseSystemConfiguration(false);
        m_network->setProxy(QNetworkProxy(QNetworkProxy::NoProxy));
    }
    else if (type == "Default"_L1)
    {
        QNetworkProxyFactory::setUseSystemConfiguration(true);
    }
    else if (type == "SOCKS5"_L1)
    {
        QNetworkProxyFactory::setUseSystemConfiguration(false);
        m_network->setProxy(
            QNetworkProxy(QNetworkProxy::Socks5Proxy, addr, port, user, pass));
    }
    else if (type == "HTTP"_L1)
    {
        QNetworkProxyFactory::setUseSystemConfiguration(false);
        m_network->setProxy(
            QNetworkProxy(QNetworkProxy::HttpProxy, addr, port, user, pass));
    }
}

QNetworkAccessManager* Runtime::network()
{
    if (!m_network)
    {
        m_network = std::make_unique<QNetworkAccessManager>();
        applyProxySettings();
    }
    return m_network.get();
}

HttpMetaCache* Runtime::metacache()
{
    if (!m_metacache)
    {
        ensureDataDirResolved();
        m_metacache = std::make_unique<HttpMetaCache>(
            FS::pathCombine(m_data_dir, u"metacache"_s));
        struct CacheBase
        {
            QLatin1StringView id;
            QLatin1StringView sub;
        };
        constexpr CacheBase k_bases[] = {
            {"asset_indexes"_L1, "assets/indexes"_L1},
            {"asset_objects"_L1, "assets/objects"_L1},
            {"versions"_L1, "versions"_L1},
            {"libraries"_L1, "libraries"_L1},
            {"minecraftforge"_L1, "mods/minecraftforge"_L1},
            {"fmllibs"_L1, "mods/minecraftforge/libs"_L1},
            {"liteloader"_L1, "mods/liteloader"_L1},
            {"general"_L1, "cache"_L1},
            {"FlamePacks"_L1, "cache/FlamePacks"_L1},
            {"FlameMods"_L1, "cache/FlameMods"_L1},
            {"ModrinthPacks"_L1, "cache/ModrinthPacks"_L1},
            {"meta"_L1, "meta"_L1},
            {"authlibinjector"_L1, "cache/authlibinjector"_L1},
            {"loki"_L1, "cache/loki"_L1},
        };
        for (const CacheBase& base : k_bases)
        {
            m_metacache->addBase(
                QString::fromLatin1(base.id),
                FS::pathCombine(m_data_dir, QString::fromLatin1(base.sub)));
        }
        m_metacache->addBase(u"root"_s, m_data_dir);
        m_metacache->Load();
    }
    return m_metacache.get();
}

Meta::Index* Runtime::metadataIndex()
{
    if (!m_metadata_index)
    {
        m_metadata_index = std::make_unique<Meta::Index>();
    }
    return m_metadata_index.get();
}

InstanceList* Runtime::instances() const
{
    if (!m_instances)
    {
        m_instances =
            std::make_unique<InstanceList>(settings(), resolveInstanceDir());
        m_instances->loadList();
    }
    return m_instances.get();
}

AccountList* Runtime::accounts() const
{
    if (!m_accounts)
    {
        ensureDataDirResolved();
        m_accounts = std::make_unique<AccountList>();
        m_accounts->setListFilePath(
            FS::pathCombine(m_data_dir, u"accounts.json"_s), false);
        m_accounts->loadList();
    }
    return m_accounts.get();
}

JavaInstallList* Runtime::javalist()
{
    if (!m_javalist)
    {
        m_javalist = std::make_unique<JavaInstallList>();
    }
    return m_javalist.get();
}

QString Runtime::getJarPath(const QString& jar)
{
    const QStringList candidates = {
#if defined(Q_OS_LINUX) || defined(Q_OS_FREEBSD) || defined(Q_OS_OPENBSD)
        FS::pathCombine(m_root_path, u"share/jars"_s),
#elif defined(Q_OS_MACOS)
        FS::pathCombine(m_root_path, u"Contents/Resources/jars"_s),
#endif
        FS::pathCombine(m_root_path, u"jars"_s),
        FS::pathCombine(QCoreApplication::applicationDirPath(), u"jars"_s),
    };
    for (const QString& dir : candidates)
    {
        const QString full = FS::pathCombine(dir, jar);
        if (QFileInfo(full).isFile())
        {
            return full;
        }
    }
    return {};
}

QString Runtime::getPropertiesPath(const QString& file)
{
    const QStringList candidates = {
#if defined(Q_OS_LINUX) || defined(Q_OS_FREEBSD) || defined(Q_OS_OPENBSD)
        FS::pathCombine(m_root_path, u"share/polymc"_s),
#endif
        FS::pathCombine(m_root_path, u"Contents/Resources"_s),
        QCoreApplication::applicationDirPath(),
    };
    for (const QString& dir : candidates)
    {
        const QString full = FS::pathCombine(dir, file);
        if (QFileInfo(full).isFile())
        {
            return full;
        }
    }
    return {};
}

QString Runtime::getMSAClientID()
{
    const QString custom =
        settings()->get(u"MSAClientIDOverride"_s).toString();
    return custom.isEmpty() ? QString::fromUtf8(BuildConfig.MSA_CLIENT_ID) : custom;
}

QString Runtime::getFlameAPIKey()
{
    const QString custom = settings()->get(u"FlameKeyOverride"_s).toString();
    return custom.isEmpty() ? QString::fromUtf8(BuildConfig.FLAME_API_KEY) : custom;
}

QString Runtime::getUserAgent()
{
    QString custom = settings()->get(u"UserAgentOverride"_s).toString();
    if (!custom.isEmpty())
    {
        return custom.replace(u"$LAUNCHER_VER"_s,
                              QString::fromUtf8(BuildConfig.printableVersionString()));
    }
    return QString::fromUtf8(BuildConfig.USER_AGENT);
}

QString Runtime::getUserAgentUncached()
{
    QString custom = settings()->get(u"UserAgentOverride"_s).toString();
    if (!custom.isEmpty())
    {
        custom += u" (Uncached)"_s;
        return custom.replace(u"$LAUNCHER_VER"_s,
                              QString::fromUtf8(BuildConfig.printableVersionString()));
    }
    return QString::fromUtf8(BuildConfig.USER_AGENT_UNCACHED);
}

void Runtime::ensureLibrariesDetected()
{
    if (!m_libraries_detected)
    {
        m_libraries_detected = true;
        m_native_libs = LibraryUtils::detectNativeLibraries();
    }
}

void Runtime::ensurePlatformCapsDetected() const
{
    if (!m_platform_caps_detected)
    {
        m_platform_caps_detected = true;
        m_gamemode_available = LibraryUtils::isGameModeAvailable();
        m_chosen_mango = LibraryUtils::detectMangoHud();
    }
}

LauncherServices::Capabilities Runtime::capabilities() const
{
    Capabilities caps = None;
    const auto s = settings();
    const QString msa_id = s->get(u"MSAClientIDOverride"_s).toString();
    if (!msa_id.isEmpty() || !BuildConfig.MSA_CLIENT_ID.empty())
    {
        caps |= SupportsMSA;
    }
    const QString flame_key = s->get(u"FlameKeyOverride"_s).toString();
    if (!flame_key.isEmpty() || !BuildConfig.FLAME_API_KEY.empty())
    {
        caps |= SupportsFlame;
    }
    ensurePlatformCapsDetected();
    if (m_gamemode_available)
    {
        caps |= SupportsGameMode;
    }
    if (!m_chosen_mango.isEmpty())
    {
        caps |= SupportsMangoHud;
    }
    return caps;
}

const QString& Runtime::chosenmango() const
{
    ensurePlatformCapsDetected();
    return m_chosen_mango;
}

const QString& Runtime::detectedGLFWPath()
{
    ensureLibrariesDetected();
    return m_native_libs.glfw;
}

const QString& Runtime::detectedOpenALPath()
{
    ensureLibrariesDetected();
    return m_native_libs.openal;
}

const QString& Runtime::detectedSDLPath()
{
    ensureLibrariesDetected();
    return m_native_libs.sdl;
}

}  // namespace Cli

#include "CliRuntime.moc"
