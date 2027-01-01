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

#pragma once

#include <QByteArray>
#include <QFile>
#include <QFileDevice>
#include <QFileInfo>
#include <QString>

#include <memory>
#include <utility>

#include "FileSystem.h"
#include "settings/SettingsObject.h"

namespace InstanceTestUtils
{

inline SettingsObjectPtr makeGlobalSettings(const QString& root)
{
    using namespace Qt::StringLiterals;
    auto settings =
        std::make_shared<SettingsObject>(FS::pathCombine(root, u"polymc.cfg"_s));
    settings->registerSetting({u"MinMemAlloc"_s, u"MinMemoryAlloc"_s}, 512);
    settings->registerSetting({u"MaxMemAlloc"_s, u"MaxMemoryAlloc"_s}, 4096);
    settings->registerSetting(u"PermGen"_s, 128);
    settings->registerSetting(u"JavaPath"_s, u"/global/java"_s);
    settings->registerSetting(u"JavaTimestamp"_s, 0);
    settings->registerSetting(u"JavaArchitecture"_s, u""_s);
    settings->registerSetting(u"JavaRealArchitecture"_s, u""_s);
    settings->registerSetting(u"JavaVersion"_s, u""_s);
    settings->registerSetting(u"JavaVendor"_s, u""_s);
    settings->registerSetting(u"JvmArgs"_s, u"-XX:+UseG1GC"_s);
    settings->registerSetting(u"IgnoreJavaCompatibility"_s, false);
    settings->registerSetting(u"IgnoreJavaSecWarn"_s, false);
    settings->registerSetting(u"WrapperCommand"_s, u""_s);
    settings->registerSetting({u"PreLaunchCommand"_s, u"PreLaunchCmd"_s},
                              u""_s);
    settings->registerSetting({u"PostExitCommand"_s, u"PostExitCmd"_s}, u""_s);
    settings->registerSetting(u"ShowGameTime"_s, true);
    settings->registerSetting(u"RecordGameTime"_s, true);
    settings->registerSetting(u"ShowConsole"_s, false);
    settings->registerSetting(u"AutoCloseConsole"_s, false);
    settings->registerSetting(u"ShowConsoleOnError"_s, true);
    settings->registerSetting(u"LogPrePostOutput"_s, true);
    settings->registerSetting(u"ConsoleMaxLines"_s, 100000);
    settings->registerSetting(u"ConsoleOverflowStop"_s, true);
    settings->registerSetting(u"LaunchMaximized"_s, false);
    settings->registerSetting(u"MinecraftWinWidth"_s, 854);
    settings->registerSetting(u"MinecraftWinHeight"_s, 480);
    settings->registerSetting(u"MCLaunchMethod"_s, u"LauncherPart"_s);
    settings->registerSetting(u"UseNativeOpenAL"_s, false);
    settings->registerSetting(u"CustomOpenALPath"_s, u""_s);
    settings->registerSetting(u"UseNativeGLFW"_s, false);
    settings->registerSetting(u"CustomGLFWPath"_s, u""_s);
    settings->registerSetting(u"UseNativeSDL"_s, false);
    settings->registerSetting(u"CustomSDLPath"_s, u""_s);
    settings->registerSetting(u"EnableFeralGamemode"_s, false);
    settings->registerSetting(u"EnableMangoHud"_s, false);
    settings->registerSetting(u"UseDiscreteGpu"_s, false);
    settings->registerSetting(u"UseZink"_s, false);
    settings->registerSetting(u"CloseAfterLaunch"_s, false);
    settings->registerSetting(u"QuitAfterGameStop"_s, false);
    settings->registerSetting(u"UseLoki"_s, false);
    return settings;
}

inline bool createManualInstance(const QString& instances_dir,
                                 const QString& id, const QString& name,
                                 const QString& mc_version,
                                 const QString& loader_uid = {},
                                 const QString& loader_version = {},
                                 bool loader_disabled = false)
{
    using namespace Qt::StringLiterals;
    const QString inst_root = FS::pathCombine(instances_dir, id);
    if (!FS::ensureFolderPathExists(inst_root))
    {
        return false;
    }
    const QByteArray cfg =
        u"InstanceType=OneSix\nname=%1\niconKey=default\n"_s.arg(name).toUtf8();
    if (!FS::write(FS::pathCombine(inst_root, u"instance.cfg"_s), cfg))
    {
        return false;
    }

    QString pack_json =
        u"{\n  \"formatVersion\": 1,\n  \"components\": [\n"
        "    {\"uid\": \"net.minecraft\", \"version\": \"%1\", "
        "\"important\": true}"_s.arg(mc_version);
    if (!loader_uid.isEmpty())
    {
        pack_json +=
            u",\n    {\"uid\": \"%1\", \"version\": \"%2\"%3}"_s.arg(
                loader_uid, loader_version,
                loader_disabled ? u", \"disabled\": true"_s : u""_s);
    }
    pack_json += u"\n  ]\n}\n"_s;
    return FS::write(FS::pathCombine(inst_root, u"mmc-pack.json"_s),
                     pack_json.toUtf8())
        .hasValue();
}

struct ScopedEnvVar
{
    QByteArray name;
    QByteArray previous;
    bool had_previous = false;

    ScopedEnvVar(const char* env_name, const QByteArray& value) : name(env_name)
    {
        had_previous = qEnvironmentVariableIsSet(env_name);
        if (had_previous)
        {
            previous = qgetenv(env_name);
        }
        qputenv(env_name, value);
    }

    ScopedEnvVar(const ScopedEnvVar&) = delete;
    ScopedEnvVar& operator=(const ScopedEnvVar&) = delete;

    ~ScopedEnvVar()
    {
        if (had_previous)
        {
            qputenv(name.constData(), previous);
        }
        else
        {
            qunsetenv(name.constData());
        }
    }
};

struct ScopedReadOnlyFile
{
    QString path;
    QFileDevice::Permissions orig_perms;
    bool active = false;

    explicit ScopedReadOnlyFile(QString p) : path(std::move(p))
    {
        QFile f(path);
        orig_perms = f.permissions();
        active = f.setPermissions(QFileDevice::ReadOwner);
    }

    ScopedReadOnlyFile(const ScopedReadOnlyFile&) = delete;
    ScopedReadOnlyFile& operator=(const ScopedReadOnlyFile&) = delete;

    ~ScopedReadOnlyFile()
    {
        if (active && QFileInfo::exists(path))
        {
            QFile::setPermissions(path, orig_perms);
        }
    }
};

}  // namespace InstanceTestUtils
