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

#include <QStringList>
#include "Logging.h"
#include <QString>
#include <QDir>

#include <utility>
#include <vector>

#include <QDebug>
#include "java/JavaUtils.h"
#include "java/download/JavaRuntime.h"
#include "FileSystem.h"
#include "Application.h"

using namespace Qt::StringLiterals;

#define IBUS u"@im=ibus"_s

JavaUtils::JavaUtils()
{
}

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
    // prepare the process environment
    const QProcessEnvironment raw_env = QProcessEnvironment::systemEnvironment();
    QProcessEnvironment env;

    const QStringList ignored = {
        u"JAVA_ARGS"_s,    u"CLASSPATH"_s,        u"CONFIGPATH"_s,
        u"JAVA_HOME"_s,    u"JRE_HOME"_s,         u"_JAVA_OPTIONS"_s,
        u"JAVA_OPTIONS"_s, u"JAVA_TOOL_OPTIONS"_s};

    const QStringList stripped = {
#if defined(Q_OS_LINUX) || defined(Q_OS_FREEBSD) || defined(Q_OS_OPENBSD)
        u"LD_LIBRARY_PATH"_s, u"LD_PRELOAD"_s,
#endif
        u"QT_PLUGIN_PATH"_s, u"QT_FONTPATH"_s};
    for (const auto& key : raw_env.keys())
    {
        auto value = raw_env.value(key);
        // filter out dangerous java crap
        if (ignored.contains(key))
        {
            qCDebug(lcJava) << "Env: ignoring" << key << value;
            continue;
        }

        // These are used to strip the original variables
        // If there is "LD_LIBRARY_PATH" and "LAUNCHER_LD_LIBRARY_PATH", we want
        // to remove all values in "LAUNCHER_LD_LIBRARY_PATH" from
        // "LD_LIBRARY_PATH"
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
        // Strip IBus
        // IBus is a Linux IME framework. For some reason, it breaks MC?
        if (key == "XMODIFIERS"_L1 && value.contains(IBUS))
        {
            const QString original_value = value;
            value.replace(IBUS, QString());
            qCDebug(lcJava) << "Env: stripped" << IBUS << "from"
                            << original_value << ":" << value;
        }
#endif
        // qDebug() << "Env: " << key << value;
        env.insert(key, value);
    }
    return env;
}

JavaInstallPtr JavaUtils::MakeJavaPtr(const QString& path, const QString& id,
                                      const QString& arch) const
{
    JavaInstallPtr java_install(new JavaInstall());

    java_install->id = id;
    java_install->arch = arch;
    java_install->path = path;

    return java_install;
}

JavaInstallPtr JavaUtils::GetDefaultJava() const
{
    JavaInstallPtr java_install(new JavaInstall());

    java_install->id = u"java"_s;
    java_install->arch = u"unknown"_s;
#if defined(Q_OS_WIN32)
    java_install->path = u"javaw"_s;
#else
    java_install->path = u"java"_s;
#endif

    return java_install;
}

QStringList addJavasFromEnv(QList<QString> javas)
{
    auto env = qEnvironmentVariable("POLYMC_JAVA_PATHS");
#if defined(Q_OS_WIN32)
    env.replace(u'\\', u'/');
    for (const QStringView path : QStringView(env).tokenize(u';'))
    {
        if (!path.isEmpty())
        {
            javas.append(path.toString());
        }
    }

    auto env_path = qEnvironmentVariable("PATH");
    env_path.replace(u'\\', u'/');
    for (const QStringView entry : QStringView(env_path).tokenize(u';'))
    {
        javas.append(entry + u"/javaw.exe"_s);
    }
#else
    for (const QStringView path : QStringView(env).tokenize(u':'))
    {
        if (!path.isEmpty())
        {
            javas.append(path.toString());
        }
    }
#endif
    // runtimes downloaded by the launcher
    for (const auto& runtime : JavaRuntime::installedRuntimes())
    {
        if (!javas.contains(runtime.javaPath))
        {
            javas.append(runtime.javaPath);
        }
    }
    return javas;
}

#if defined(Q_OS_WIN32)
QList<JavaInstallPtr> JavaUtils::FindJavaFromRegistryKey(
    DWORD type, const QString& key, const QString& value,
    const QString& suffix) const
{
    QList<JavaInstallPtr> javas;

    QString arch_type = u"unknown"_s;
    if (type == KEY_WOW64_64KEY)
    {
        arch_type = u"64"_s;
    }
    else if (type == KEY_WOW64_32KEY)
    {
        arch_type = u"32"_s;
    }

    HKEY jre_key = nullptr;
    if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, key.toStdWString().c_str(), 0,
                      KEY_READ | type | KEY_ENUMERATE_SUB_KEYS,
                      &jre_key) == ERROR_SUCCESS)
    {
        // Read the current type version from the registry.
        // This will be used to find any key that contains the JavaHome value.

        DWORD subkey_count = 0;

        // Get the number of subkeys
        if (RegQueryInfoKeyW(jre_key, NULL, NULL, NULL, &subkey_count, NULL,
                             NULL, NULL, NULL, NULL, NULL,
                             NULL) != ERROR_SUCCESS)
        {
            subkey_count = 0;
        }

        // Iterate until RegEnumKeyEx fails
        for (DWORD i = 0; i < subkey_count; i++)
        {
            WCHAR subkey_buffer[255];
            DWORD subkey_buffer_size = 255;
            if (RegEnumKeyExW(jre_key, i, subkey_buffer, &subkey_buffer_size,
                              NULL, NULL, NULL, NULL) != ERROR_SUCCESS)
            {
                continue;
            }

            const QString subkey_name =
                QString::fromWCharArray(subkey_buffer, subkey_buffer_size);
            // Now open the registry key for the version that we just
            // got.
            const QString full_key_name =
                key + u"\\"_s + subkey_name + suffix;

            HKEY subkey = nullptr;
            if (RegOpenKeyExW(HKEY_LOCAL_MACHINE,
                              full_key_name.toStdWString().c_str(), 0,
                              KEY_READ | type, &subkey) != ERROR_SUCCESS)
            {
                continue;
            }

            do
            {
                // Read the JavaHome value to find where Java is
                // installed.
                DWORD value_size = 0;
                if (RegGetValueW(subkey, NULL, value.toStdWString().c_str(),
                                 RRF_RT_REG_SZ, NULL, NULL,
                                 &value_size) != ERROR_SUCCESS)
                {
                    break;
                }

                std::vector<WCHAR> buffer(value_size / sizeof(WCHAR) + 1, 0);
                value_size = static_cast<DWORD>(buffer.size() * sizeof(WCHAR));
                if (RegGetValueW(subkey, NULL, value.toStdWString().c_str(),
                                 RRF_RT_REG_SZ, NULL, buffer.data(),
                                 &value_size) != ERROR_SUCCESS)
                {
                    break;
                }

                const QString install_dir =
                    QString::fromWCharArray(buffer.data());

                // Now, we construct the version object and add it
                // to the list.
                JavaInstallPtr java_install(new JavaInstall());

                java_install->id = subkey_name;
                java_install->arch = arch_type;
                java_install->path =
                    QDir(FS::pathCombine(install_dir, u"bin"_s))
                        .absoluteFilePath(u"javaw.exe"_s);
                javas.append(java_install);
            } while (0);

            RegCloseKey(subkey);
        }

        RegCloseKey(jre_key);
    }

    return javas;
}

QList<QString> JavaUtils::FindJavaPaths() const
{
    QList<JavaInstallPtr> java_candidates;

    // Oracle
    const QList<JavaInstallPtr> jre_64 = this->FindJavaFromRegistryKey(
        KEY_WOW64_64KEY, u"SOFTWARE\\JavaSoft\\Java Runtime Environment"_s,
        u"JavaHome"_s);
    const QList<JavaInstallPtr> jdk_64 = this->FindJavaFromRegistryKey(
        KEY_WOW64_64KEY, u"SOFTWARE\\JavaSoft\\Java Development Kit"_s,
        u"JavaHome"_s);
    const QList<JavaInstallPtr> jre_32 = this->FindJavaFromRegistryKey(
        KEY_WOW64_32KEY, u"SOFTWARE\\JavaSoft\\Java Runtime Environment"_s,
        u"JavaHome"_s);
    const QList<JavaInstallPtr> jdk_32 = this->FindJavaFromRegistryKey(
        KEY_WOW64_32KEY, u"SOFTWARE\\JavaSoft\\Java Development Kit"_s,
        u"JavaHome"_s);

    // Oracle for Java 9 and newer
    const QList<JavaInstallPtr> new_jre_64 = this->FindJavaFromRegistryKey(
        KEY_WOW64_64KEY, u"SOFTWARE\\JavaSoft\\JRE"_s, u"JavaHome"_s);
    const QList<JavaInstallPtr> new_jdk_64 = this->FindJavaFromRegistryKey(
        KEY_WOW64_64KEY, u"SOFTWARE\\JavaSoft\\JDK"_s, u"JavaHome"_s);
    const QList<JavaInstallPtr> new_jre_32 = this->FindJavaFromRegistryKey(
        KEY_WOW64_32KEY, u"SOFTWARE\\JavaSoft\\JRE"_s, u"JavaHome"_s);
    const QList<JavaInstallPtr> new_jdk_32 = this->FindJavaFromRegistryKey(
        KEY_WOW64_32KEY, u"SOFTWARE\\JavaSoft\\JDK"_s, u"JavaHome"_s);

    // AdoptOpenJDK
    const QList<JavaInstallPtr> adopt_open_jre_32 =
        this->FindJavaFromRegistryKey(
            KEY_WOW64_32KEY, u"SOFTWARE\\AdoptOpenJDK\\JRE"_s, u"Path"_s,
            u"\\hotspot\\MSI"_s);
    const QList<JavaInstallPtr> adopt_open_jre_64 =
        this->FindJavaFromRegistryKey(
            KEY_WOW64_64KEY, u"SOFTWARE\\AdoptOpenJDK\\JRE"_s, u"Path"_s,
            u"\\hotspot\\MSI"_s);
    const QList<JavaInstallPtr> adopt_open_jdk_32 =
        this->FindJavaFromRegistryKey(
            KEY_WOW64_32KEY, u"SOFTWARE\\AdoptOpenJDK\\JDK"_s, u"Path"_s,
            u"\\hotspot\\MSI"_s);
    const QList<JavaInstallPtr> adopt_open_jdk_64 =
        this->FindJavaFromRegistryKey(
            KEY_WOW64_64KEY, u"SOFTWARE\\AdoptOpenJDK\\JDK"_s, u"Path"_s,
            u"\\hotspot\\MSI"_s);

    // Eclipse Foundation
    const QList<JavaInstallPtr> foundation_jdk_32 =
        this->FindJavaFromRegistryKey(
            KEY_WOW64_32KEY, u"SOFTWARE\\Eclipse Foundation\\JDK"_s, u"Path"_s,
            u"\\hotspot\\MSI"_s);
    const QList<JavaInstallPtr> foundation_jdk_64 =
        this->FindJavaFromRegistryKey(
            KEY_WOW64_64KEY, u"SOFTWARE\\Eclipse Foundation\\JDK"_s, u"Path"_s,
            u"\\hotspot\\MSI"_s);

    // Eclipse Adoptium
    const QList<JavaInstallPtr> adoptium_jre_32 =
        this->FindJavaFromRegistryKey(
            KEY_WOW64_32KEY, u"SOFTWARE\\Eclipse Adoptium\\JRE"_s, u"Path"_s,
            u"\\hotspot\\MSI"_s);
    const QList<JavaInstallPtr> adoptium_jre_64 =
        this->FindJavaFromRegistryKey(
            KEY_WOW64_64KEY, u"SOFTWARE\\Eclipse Adoptium\\JRE"_s, u"Path"_s,
            u"\\hotspot\\MSI"_s);
    const QList<JavaInstallPtr> adoptium_jdk_32 =
        this->FindJavaFromRegistryKey(
            KEY_WOW64_32KEY, u"SOFTWARE\\Eclipse Adoptium\\JDK"_s, u"Path"_s,
            u"\\hotspot\\MSI"_s);
    const QList<JavaInstallPtr> adoptium_jdk_64 =
        this->FindJavaFromRegistryKey(
            KEY_WOW64_64KEY, u"SOFTWARE\\Eclipse Adoptium\\JDK"_s, u"Path"_s,
            u"\\hotspot\\MSI"_s);

    // Microsoft
    const QList<JavaInstallPtr> microsoft_jdk_64 =
        this->FindJavaFromRegistryKey(KEY_WOW64_64KEY,
                                      u"SOFTWARE\\Microsoft\\JDK"_s, u"Path"_s,
                                      u"\\hotspot\\MSI"_s);

    // Azul Zulu
    const QList<JavaInstallPtr> zulu_64 = this->FindJavaFromRegistryKey(
        KEY_WOW64_64KEY, u"SOFTWARE\\Azul Systems\\Zulu"_s,
        u"InstallationPath"_s);
    const QList<JavaInstallPtr> zulu_32 = this->FindJavaFromRegistryKey(
        KEY_WOW64_32KEY, u"SOFTWARE\\Azul Systems\\Zulu"_s,
        u"InstallationPath"_s);

    // BellSoft Liberica
    const QList<JavaInstallPtr> liberica_64 = this->FindJavaFromRegistryKey(
        KEY_WOW64_64KEY, u"SOFTWARE\\BellSoft\\Liberica"_s,
        u"InstallationPath"_s);
    const QList<JavaInstallPtr> liberica_32 = this->FindJavaFromRegistryKey(
        KEY_WOW64_32KEY, u"SOFTWARE\\BellSoft\\Liberica"_s,
        u"InstallationPath"_s);

    // List x64 before x86
    java_candidates.append(jre_64);
    java_candidates.append(new_jre_64);
    java_candidates.append(adopt_open_jre_64);
    java_candidates.append(adoptium_jre_64);
    java_candidates.append(
        MakeJavaPtr(u"C:/Program Files/Java/jre8/bin/javaw.exe"_s));
    java_candidates.append(
        MakeJavaPtr(u"C:/Program Files/Java/jre7/bin/javaw.exe"_s));
    java_candidates.append(
        MakeJavaPtr(u"C:/Program Files/Java/jre6/bin/javaw.exe"_s));
    java_candidates.append(jdk_64);
    java_candidates.append(new_jdk_64);
    java_candidates.append(adopt_open_jdk_64);
    java_candidates.append(foundation_jdk_64);
    java_candidates.append(adoptium_jdk_64);
    java_candidates.append(microsoft_jdk_64);
    java_candidates.append(zulu_64);
    java_candidates.append(liberica_64);

    java_candidates.append(jre_32);
    java_candidates.append(new_jre_32);
    java_candidates.append(adopt_open_jre_32);
    java_candidates.append(adoptium_jre_32);
    java_candidates.append(
        MakeJavaPtr(u"C:/Program Files (x86)/Java/jre8/bin/javaw.exe"_s));
    java_candidates.append(
        MakeJavaPtr(u"C:/Program Files (x86)/Java/jre7/bin/javaw.exe"_s));
    java_candidates.append(
        MakeJavaPtr(u"C:/Program Files (x86)/Java/jre6/bin/javaw.exe"_s));
    java_candidates.append(jdk_32);
    java_candidates.append(new_jdk_32);
    java_candidates.append(adopt_open_jdk_32);
    java_candidates.append(foundation_jdk_32);
    java_candidates.append(adoptium_jdk_32);
    java_candidates.append(zulu_32);
    java_candidates.append(liberica_32);

    java_candidates.append(MakeJavaPtr(this->GetDefaultJava()->path));

    QList<QString> candidates;
    for (const JavaInstallPtr& java_candidate : std::as_const(java_candidates))
    {
        if (!candidates.contains(java_candidate->path))
        {
            candidates.append(java_candidate->path);
        }
    }

    return addJavasFromEnv(candidates);
}

#elif defined(Q_OS_MACOS)
QList<QString> JavaUtils::FindJavaPaths() const
{
    QList<QString> javas;
    javas.append(this->GetDefaultJava()->path);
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
    const QStringList library_jvm_javas =
        library_jvm_dir.entryList(QDir::Dirs | QDir::NoDotAndDotDot);
    for (const QString& java : library_jvm_javas)
    {
        javas.append(library_jvm_dir.absolutePath() + u'/' + java +
                     u"/Contents/Home/bin/java"_s);
        javas.append(library_jvm_dir.absolutePath() + u'/' + java +
                     u"/Contents/Home/jre/bin/java"_s);
    }
    const QDir system_library_jvm_dir(
        u"/System/Library/Java/JavaVirtualMachines/"_s);
    const QStringList system_library_jvm_javas =
        system_library_jvm_dir.entryList(QDir::Dirs | QDir::NoDotAndDotDot);
    for (const QString& java : system_library_jvm_javas)
    {
        javas.append(system_library_jvm_dir.absolutePath() + u'/' + java +
                     u"/Contents/Home/bin/java"_s);
        javas.append(system_library_jvm_dir.absolutePath() + u'/' + java +
                     u"/Contents/Commands/java"_s);
    }
    return addJavasFromEnv(javas);
}

#elif defined(Q_OS_LINUX)
namespace
{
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
}  // namespace

QList<QString> JavaUtils::FindJavaPaths() const
{
    qCDebug(lcJava) << "Linux Java detection incomplete - defaulting to \"java\"";

    QList<QString> javas;
    javas.append(this->GetDefaultJava()->path);
    // oracle RPMs
    scanJavaDir(javas, u"/usr/java"_s);
    // general locations used by distro packaging
    scanJavaDir(javas, u"/usr/lib/jvm"_s);
    scanJavaDir(javas, u"/usr/lib64/jvm"_s);
    scanJavaDir(javas, u"/usr/lib32/jvm"_s);
    // Gentoo's locations for openjdk and openjdk-bin respectively
    scanJavaDir(javas, u"/usr/lib64"_s);
    scanJavaDir(javas, u"/usr/lib"_s);
    scanJavaDir(javas, u"/opt"_s);
    // javas stored in PolyMC's folder
    scanJavaDir(javas, u"java"_s);
    // manually installed JDKs in /opt
    scanJavaDir(javas, u"/opt/jdk"_s);
    scanJavaDir(javas, u"/opt/jdks"_s);
    // flatpak
    scanJavaDir(javas, u"/app/jdk"_s);

    // appimage
    const auto appdir_path = qEnvironmentVariable("APPDIR");
    if (!appdir_path.isEmpty())
    {
        scanJavaDir(javas, FS::pathCombine(appdir_path, u"usr/lib/jvm"_s));
    }

    // Default SDKMAN directory can be overwritten via SDKMAN_DIR env var
    // (default $HOME/.sdkman) see https://sdkman.io/install
    const auto sdkman_install_path = qEnvironmentVariable(
        "SDKMAN_DIR", FS::pathCombine(QDir::homePath(), u".sdkman"_s));
    scanJavaDir(javas,
                FS::pathCombine(sdkman_install_path, u"candidates/java"_s));
    // Default ASDF directory can be overwritten via ASDF_DIR or ASDF_DATA_DIR
    // env vars (default $HOME/.asdf) see
    // https://asdf-vm.com/manage/configuration.html#asdf-dir
    const auto asdf_data_path = qEnvironmentVariable(
        "ASDF_DATA_DIR",
        qEnvironmentVariable("ASDF_DIR",
                             FS::pathCombine(QDir::homePath(), u".asdf"_s)));
    scanJavaDir(javas, FS::pathCombine(asdf_data_path, u"installs/java"_s));

    return addJavasFromEnv(javas);
}
#else
QList<QString> JavaUtils::FindJavaPaths() const
{
    qCDebug(lcJava) << "Unknown operating system build - defaulting to \"java\"";

    QList<QString> javas;
    javas.append(this->GetDefaultJava()->path);

    return addJavasFromEnv(javas);
}
#endif

QString JavaUtils::getJavaCheckPath()
{
    return APPLICATION->getJarPath(u"JavaCheck.jar"_s);
}

#include "moc_JavaUtils.cpp"
