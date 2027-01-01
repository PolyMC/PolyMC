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

#include "java/JavaUtils.h"
#include "Logging.h"

#include <QDebug>
#include <QDir>
#include <QString>
#include <QStringList>

#include <utility>
#include <vector>

#include "Application.h"
#include "FileSystem.h"
#include "java/download/JavaRuntime.h"

#ifdef Q_OS_WIN32
#include <windows.h>
#endif

using namespace Qt::StringLiterals;

namespace
{

QString defaultJavaCommand()
{
#if defined(Q_OS_WIN32)
    return u"javaw"_s;
#else
    return u"java"_s;
#endif
}

void appendUnique(QList<QString>& out, const QString& path)
{
    if (!path.isEmpty() && !out.contains(path))
    {
        out.append(path);
    }
}

QList<QString> addJavasFromEnv(QList<QString> javas)
{
    QString env = qEnvironmentVariable("POLYMC_JAVA_PATHS");
#if defined(Q_OS_WIN32)
    env.replace(u'\\', u'/');
    for (const QStringView path : QStringView(env).tokenize(u';'))
    {
        if (!path.isEmpty())
        {
            appendUnique(javas, path.toString());
        }
    }

    QString env_path = qEnvironmentVariable("PATH");
    env_path.replace(u'\\', u'/');
    for (const QStringView entry : QStringView(env_path).tokenize(u';'))
    {
        if (!entry.isEmpty())
        {
            appendUnique(javas, entry.toString() + u"/javaw.exe"_s);
        }
    }
#else
    for (const QStringView path : QStringView(env).tokenize(u':'))
    {
        if (!path.isEmpty())
        {
            appendUnique(javas, path.toString());
        }
    }
#endif
    for (const auto& runtime : JavaRuntime::installedRuntimes())
    {
        appendUnique(javas, runtime.javaPath);
    }
    return javas;
}

#if defined(Q_OS_WIN32)
struct JavaRegKeySpec
{
    const wchar_t* key;
    const wchar_t* value;
    const wchar_t* suffix;
    bool search32;
};

void appendJavasFromRegistryKey(QList<QString>& out, DWORD wow64flag,
                                const wchar_t* key, const wchar_t* value,
                                const wchar_t* suffix)
{
    HKEY root = nullptr;
    if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, key, 0,
                      KEY_READ | wow64flag | KEY_ENUMERATE_SUB_KEYS,
                      &root) != ERROR_SUCCESS)
    {
        return;
    }

    DWORD subkey_count = 0;
    if (RegQueryInfoKeyW(root, nullptr, nullptr, nullptr, &subkey_count,
                         nullptr, nullptr, nullptr, nullptr, nullptr, nullptr,
                         nullptr) != ERROR_SUCCESS)
    {
        subkey_count = 0;
    }

    for (DWORD i = 0; i < subkey_count; ++i)
    {
        WCHAR name_buf[256];
        DWORD name_len = 256;
        if (RegEnumKeyExW(root, i, name_buf, &name_len, nullptr, nullptr,
                          nullptr, nullptr) != ERROR_SUCCESS)
        {
            continue;
        }

        std::wstring full_key(key);
        full_key.push_back(L'\\');
        full_key.append(name_buf, name_len);
        full_key.append(suffix);

        HKEY subkey = nullptr;
        if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, full_key.c_str(), 0,
                          KEY_READ | wow64flag, &subkey) != ERROR_SUCCESS)
        {
            continue;
        }

        DWORD value_size = 0;
        if (RegGetValueW(subkey, nullptr, value, RRF_RT_REG_SZ, nullptr,
                         nullptr, &value_size) == ERROR_SUCCESS)
        {
            std::vector<WCHAR> buffer(value_size / sizeof(WCHAR) + 1, 0);
            value_size = static_cast<DWORD>(buffer.size() * sizeof(WCHAR));
            if (RegGetValueW(subkey, nullptr, value, RRF_RT_REG_SZ, nullptr,
                             buffer.data(), &value_size) == ERROR_SUCCESS)
            {
                const QString install_dir =
                    QString::fromWCharArray(buffer.data());
                appendUnique(out, QDir(FS::pathCombine(install_dir, u"bin"_s))
                                      .absoluteFilePath(u"javaw.exe"_s));
            }
        }
        RegCloseKey(subkey);
    }

    RegCloseKey(root);
}
#elif defined(Q_OS_LINUX)
void scanJavaDir(QList<QString>& javas, const QString& path)
{
    const QDir dir(path);
    if (!dir.exists())
    {
        return;
    }
    const auto entries =
        dir.entryInfoList(QDir::Dirs | QDir::NoDotAndDotDot | QDir::NoSymLinks);
    for (const auto& entry : entries)
    {
        const QString prefix =
            entry.isAbsolute() ? entry.absoluteFilePath() : entry.filePath();
        javas.append(FS::pathCombine(prefix, u"jre/bin/java"_s));
        javas.append(FS::pathCombine(prefix, u"bin/java"_s));
    }
}
#endif

}  // namespace

QString stripVariableEntries(const QString& name, const QString& target,
                             QStringView remove)
{
    char16_t delimiter = u':';
#ifdef Q_OS_WIN32
    delimiter = u';';
#endif

    auto target_items = target.split(delimiter);
    for (const QStringView item : remove.tokenize(delimiter))
    {
        qsizetype found = -1;
        for (qsizetype i = 0; i < target_items.size(); ++i)
        {
            if (target_items.at(i) == item)
            {
                found = i;
                break;
            }
        }
        if (found >= 0)
        {
            target_items.removeAt(found);
        }
        else
        {
            qCWarning(lcJava) << "Entry" << item
                              << "could not be stripped from variable" << name;
        }
    }
    return target_items.join(delimiter);
}

QProcessEnvironment CleanEnviroment()
{
    const QProcessEnvironment raw_env = QProcessEnvironment::systemEnvironment();
    QProcessEnvironment env;

    const QStringList ignored = {
        u"JAVA_ARGS"_s,
        u"CLASSPATH"_s,
        u"CONFIGPATH"_s,
        u"JAVA_HOME"_s,
        u"JRE_HOME"_s,
        u"_JAVA_OPTIONS"_s,
        u"JAVA_OPTIONS"_s,
        u"JAVA_TOOL_OPTIONS"_s,
        u"QT_MAC_DISABLE_FOREGROUND_APPLICATION_TRANSFORM"_s};

    const QStringList stripped = {
#if defined(Q_OS_LINUX) || defined(Q_OS_FREEBSD) || defined(Q_OS_OPENBSD)
        u"LD_LIBRARY_PATH"_s, u"LD_PRELOAD"_s,
#endif
        u"QT_PLUGIN_PATH"_s, u"QT_FONTPATH"_s};

    for (const auto& key : raw_env.keys())
    {
        auto value = raw_env.value(key);
        if (ignored.contains(key))
        {
            qCDebug(lcJava) << "Env: ignoring" << key << value;
            continue;
        }
        if (key.startsWith("LAUNCHER_"_L1))
        {
            qCDebug(lcJava) << "Env: ignoring" << key << value;
            continue;
        }
        if (stripped.contains(key))
        {
            const QString new_value = stripVariableEntries(
                key, value, raw_env.value(u"LAUNCHER_"_s + key));
            qCDebug(lcJava) << "Env: stripped" << key << value << "to"
                            << new_value;
            value = new_value;
        }
#if defined(Q_OS_LINUX) || defined(Q_OS_FREEBSD) || defined(Q_OS_OPENBSD)
        if (key == "XMODIFIERS"_L1 && value.contains("@im=ibus"_L1))
        {
            const QString original_value = value;
            value.replace(u"@im=ibus"_s, QString());
            qCDebug(lcJava) << "Env: stripped @im=ibus from" << original_value
                            << ":" << value;
        }
#endif
        env.insert(key, value);
    }
    return env;
}

namespace JavaUtils
{

#if defined(Q_OS_WIN32)
QList<QString> findJavaPaths()
{
    static constexpr JavaRegKeySpec k_jre_keys[] = {
        {L"SOFTWARE\\JavaSoft\\Java Runtime Environment", L"JavaHome", L"",
         true},
        {L"SOFTWARE\\JavaSoft\\JRE", L"JavaHome", L"", true},
        {L"SOFTWARE\\AdoptOpenJDK\\JRE", L"Path", L"\\hotspot\\MSI", true},
        {L"SOFTWARE\\Eclipse Adoptium\\JRE", L"Path", L"\\hotspot\\MSI", true},
    };
    static constexpr JavaRegKeySpec k_jdk_keys[] = {
        {L"SOFTWARE\\JavaSoft\\Java Development Kit", L"JavaHome", L"", true},
        {L"SOFTWARE\\JavaSoft\\JDK", L"JavaHome", L"", true},
        {L"SOFTWARE\\AdoptOpenJDK\\JDK", L"Path", L"\\hotspot\\MSI", true},
        {L"SOFTWARE\\Eclipse Foundation\\JDK", L"Path", L"\\hotspot\\MSI",
         true},
        {L"SOFTWARE\\Eclipse Adoptium\\JDK", L"Path", L"\\hotspot\\MSI", true},
        {L"SOFTWARE\\Microsoft\\JDK", L"Path", L"\\hotspot\\MSI", false},
        {L"SOFTWARE\\Azul Systems\\Zulu", L"InstallationPath", L"", true},
        {L"SOFTWARE\\BellSoft\\Liberica", L"InstallationPath", L"", true},
    };

    QList<QString> candidates;

    // List x64 before x86, JREs before JDKs
    for (const bool is64 : {true, false})
    {
        const DWORD flag = is64 ? KEY_WOW64_64KEY : KEY_WOW64_32KEY;
        for (const auto& spec : k_jre_keys)
        {
            if (is64 || spec.search32)
            {
                appendJavasFromRegistryKey(candidates, flag, spec.key,
                                           spec.value, spec.suffix);
            }
        }
        const QString prog_files =
            is64 ? u"C:/Program Files/Java/"_s
                 : u"C:/Program Files (x86)/Java/"_s;
        for (const QStringView jre : {u"jre8", u"jre7", u"jre6"})
        {
            appendUnique(candidates,
                         prog_files + jre.toString() + u"/bin/javaw.exe"_s);
        }
        for (const auto& spec : k_jdk_keys)
        {
            if (is64 || spec.search32)
            {
                appendJavasFromRegistryKey(candidates, flag, spec.key,
                                           spec.value, spec.suffix);
            }
        }
    }

    appendUnique(candidates, defaultJavaCommand());
    return addJavasFromEnv(std::move(candidates));
}
#elif defined(Q_OS_MACOS)
QList<QString> findJavaPaths()
{
    QList<QString> javas;
    javas.append(defaultJavaCommand());
    javas.append(
        u"/Applications/Xcode.app/Contents/Applications/Application "
        "Loader.app/Contents/MacOS/itms/java/bin/java"_s);
    javas.append(
        u"/Library/Internet "
        "Plug-Ins/JavaAppletPlugin.plugin/Contents/Home/bin/java"_s);
    javas.append(
        u"/System/Library/Frameworks/JavaVM.framework/Versions/Current/Commands/"
        "java"_s);

    const QDir library_jvm_dir(u"/Library/Java/JavaVirtualMachines/"_s);
    for (const QString& java :
         library_jvm_dir.entryList(QDir::Dirs | QDir::NoDotAndDotDot))
    {
        javas.append(library_jvm_dir.absolutePath() + u'/' + java +
                     u"/Contents/Home/bin/java"_s);
        javas.append(library_jvm_dir.absolutePath() + u'/' + java +
                     u"/Contents/Home/jre/bin/java"_s);
    }

    const QDir system_jvm_dir(u"/System/Library/Java/JavaVirtualMachines/"_s);
    for (const QString& java :
         system_jvm_dir.entryList(QDir::Dirs | QDir::NoDotAndDotDot))
    {
        javas.append(system_jvm_dir.absolutePath() + u'/' + java +
                     u"/Contents/Home/bin/java"_s);
        javas.append(system_jvm_dir.absolutePath() + u'/' + java +
                     u"/Contents/Commands/java"_s);
    }
    return addJavasFromEnv(std::move(javas));
}
#elif defined(Q_OS_LINUX)
QList<QString> findJavaPaths()
{
    QList<QString> javas;
    javas.append(defaultJavaCommand());
    for (const QStringView dir :
         {u"/usr/java", u"/usr/lib/jvm", u"/usr/lib64/jvm", u"/usr/lib32/jvm",
          u"/usr/lib64", u"/usr/lib", u"/opt", u"java", u"/opt/jdk",
          u"/opt/jdks", u"/app/jdk"})
    {
        scanJavaDir(javas, dir.toString());
    }

    const auto appdir_path = qEnvironmentVariable("APPDIR");
    if (!appdir_path.isEmpty())
    {
        scanJavaDir(javas, FS::pathCombine(appdir_path, u"usr/lib/jvm"_s));
    }

    const auto sdkman_install_path = qEnvironmentVariable(
        "SDKMAN_DIR", FS::pathCombine(QDir::homePath(), u".sdkman"_s));
    scanJavaDir(javas,
                FS::pathCombine(sdkman_install_path, u"candidates/java"_s));

    const auto asdf_data_path = qEnvironmentVariable(
        "ASDF_DATA_DIR",
        qEnvironmentVariable("ASDF_DIR",
                             FS::pathCombine(QDir::homePath(), u".asdf"_s)));
    scanJavaDir(javas, FS::pathCombine(asdf_data_path, u"installs/java"_s));

    return addJavasFromEnv(std::move(javas));
}
#else
QList<QString> findJavaPaths()
{
    QList<QString> javas;
    javas.append(defaultJavaCommand());
    return addJavasFromEnv(std::move(javas));
}
#endif

QString getJavaCheckPath()
{
    return APPLICATION->getJarPath(u"JavaCheck.jar"_s);
}

}  // namespace JavaUtils
