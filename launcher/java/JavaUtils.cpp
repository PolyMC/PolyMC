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

QString stripVariableEntries(QString name, QString target, QString remove)
{
    char16_t delimiter = u':';
#ifdef Q_OS_WIN32
    delimiter = u';';
#endif

    auto targetItems = target.split(delimiter);
    auto toRemove = remove.split(delimiter);

    for (const QString& item : std::as_const(toRemove))
    {
        bool removed = targetItems.removeOne(item);
        if (!removed)
        {
            qCWarning(lcJava) << "Entry" << item
                       << "could not be stripped from variable" << name;
        }
    }
    return targetItems.join(delimiter);
}

QProcessEnvironment CleanEnviroment()
{
    // prepare the process environment
    QProcessEnvironment rawenv = QProcessEnvironment::systemEnvironment();
    QProcessEnvironment env;

    QStringList ignored = {u"JAVA_ARGS"_s,    u"CLASSPATH"_s,        u"CONFIGPATH"_s,
                           u"JAVA_HOME"_s,    u"JRE_HOME"_s,         u"_JAVA_OPTIONS"_s,
                           u"JAVA_OPTIONS"_s, u"JAVA_TOOL_OPTIONS"_s};

    QStringList stripped = {
#if defined(Q_OS_LINUX) || defined(Q_OS_FREEBSD) || defined(Q_OS_OPENBSD)
        u"LD_LIBRARY_PATH"_s, u"LD_PRELOAD"_s,
#endif
        u"QT_PLUGIN_PATH"_s, u"QT_FONTPATH"_s};
    for (const auto& key : rawenv.keys())
    {
        auto value = rawenv.value(key);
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
        if (key.startsWith(u"LAUNCHER_"_s))
        {
            qCDebug(lcJava) << "Env: ignoring" << key << value;
            continue;
        }
        if (stripped.contains(key))
        {
            QString newValue = stripVariableEntries(
                key, value, rawenv.value(u"LAUNCHER_"_s + key));

            qCDebug(lcJava) << "Env: stripped" << key << value << "to" << newValue;
            value = newValue;
        }
#if defined(Q_OS_LINUX) || defined(Q_OS_FREEBSD) || defined(Q_OS_OPENBSD)
        // Strip IBus
        // IBus is a Linux IME framework. For some reason, it breaks MC?
        if (key == "XMODIFIERS"_L1 && value.contains(IBUS))
        {
            QString save = value;
            value.replace(IBUS, QString());
            qCDebug(lcJava) << "Env: stripped" << IBUS << "from" << save << ":"
                     << value;
        }
#endif
        // qDebug() << "Env: " << key << value;
        env.insert(key, value);
    }
    return env;
}

JavaInstallPtr JavaUtils::MakeJavaPtr(QString path, QString id, QString arch)
{
    JavaInstallPtr javaVersion(new JavaInstall());

    javaVersion->id = id;
    javaVersion->arch = arch;
    javaVersion->path = path;

    return javaVersion;
}

JavaInstallPtr JavaUtils::GetDefaultJava()
{
    JavaInstallPtr javaVersion(new JavaInstall());

    javaVersion->id = u"java"_s;
    javaVersion->arch = u"unknown"_s;
#if defined(Q_OS_WIN32)
    javaVersion->path = u"javaw"_s;
#else
    javaVersion->path = u"java"_s;
#endif

    return javaVersion;
}

QStringList addJavasFromEnv(QList<QString> javas)
{
    auto env = qEnvironmentVariable("POLYMC_JAVA_PATHS");
#if defined(Q_OS_WIN32)
    QList<QString> javaPaths = env.replace(u"\\"_s, u"/"_s).split(QLatin1String(";"));

    auto envPath = qEnvironmentVariable("PATH");
    QList<QString> javaPathsfromPath =
        envPath.replace(u"\\"_s, u"/"_s).split(QLatin1String(";"));
    for (QString string : javaPathsfromPath)
    {
        javaPaths.append(string + u"/javaw.exe"_s);
    }
#else
    QList<QString> javaPaths = env.split(QLatin1String(":"));
#endif
    for (const QString& i : std::as_const(javaPaths))
    {
        if (i != ""_L1)
        {
            javas.append(i);
        }
    };
    // runtimes downloaded by the launcher
    for (auto& runtime : JavaRuntime::installedRuntimes())
    {
        if (!javas.contains(runtime.javaPath))
        {
            javas.append(runtime.javaPath);
        }
    }
    return javas;
}

#if defined(Q_OS_WIN32)
QList<JavaInstallPtr> JavaUtils::FindJavaFromRegistryKey(DWORD keyType,
                                                         QString keyName,
                                                         QString keyJavaDir,
                                                         QString subkeySuffix)
{
    QList<JavaInstallPtr> javas;

    QString archType = u"unknown"_s;
    if (keyType == KEY_WOW64_64KEY)
    {
        archType = u"64"_s;
    }
    else if (keyType == KEY_WOW64_32KEY)
    {
        archType = u"32"_s;
    }

    HKEY jreKey;
    if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, keyName.toStdWString().c_str(), 0,
                      KEY_READ | keyType | KEY_ENUMERATE_SUB_KEYS,
                      &jreKey) == ERROR_SUCCESS)
    {
        // Read the current type version from the registry.
        // This will be used to find any key that contains the JavaHome value.

        WCHAR subKeyName[255];
        DWORD subKeyNameSize, numSubKeys, retCode;

        // Get the number of subkeys
        if (RegQueryInfoKeyW(jreKey, NULL, NULL, NULL, &numSubKeys, NULL, NULL,
                             NULL, NULL, NULL, NULL, NULL) != ERROR_SUCCESS)
        {
            numSubKeys = 0;
        }

        // Iterate until RegEnumKeyEx fails
        for (DWORD i = 0; i < numSubKeys; i++)
        {
            subKeyNameSize = 255;
            retCode = RegEnumKeyExW(jreKey, i, subKeyName, &subKeyNameSize,
                                    NULL, NULL, NULL, NULL);
            if (retCode != ERROR_SUCCESS)
            {
                continue;
            }

            QString newSubkeyName =
                QString::fromWCharArray(subKeyName, subKeyNameSize);
            // Now open the registry key for the version that we just
            // got.
            QString newKeyName = keyName + u"\\"_s + newSubkeyName + subkeySuffix;

            HKEY newKey;
            if (RegOpenKeyExW(
                    HKEY_LOCAL_MACHINE, newKeyName.toStdWString().c_str(), 0,
                    KEY_READ | keyType, &newKey) != ERROR_SUCCESS)
            {
                continue;
            }

            do
            {
                // Read the JavaHome value to find where Java is
                // installed.
                DWORD valueSz = 0;
                if (RegGetValueW(
                        newKey, NULL, keyJavaDir.toStdWString().c_str(),
                        RRF_RT_REG_SZ, NULL, NULL, &valueSz) != ERROR_SUCCESS)
                {
                    break;
                }

                std::vector<WCHAR> value(valueSz / sizeof(WCHAR) + 1, 0);
                valueSz = static_cast<DWORD>(value.size() * sizeof(WCHAR));
                if (RegGetValueW(newKey, NULL,
                                 keyJavaDir.toStdWString().c_str(),
                                 RRF_RT_REG_SZ, NULL, value.data(),
                                 &valueSz) != ERROR_SUCCESS)
                {
                    break;
                }

                QString newValue = QString::fromWCharArray(value.data());

                // Now, we construct the version object and add it
                // to the list.
                JavaInstallPtr javaVersion(new JavaInstall());

                javaVersion->id = newSubkeyName;
                javaVersion->arch = archType;
                javaVersion->path = QDir(FS::pathCombine(newValue, u"bin"_s))
                                        .absoluteFilePath(u"javaw.exe"_s);
                javas.append(javaVersion);
            } while (0);

            RegCloseKey(newKey);
        }

        RegCloseKey(jreKey);
    }

    return javas;
}

QList<QString> JavaUtils::FindJavaPaths()
{
    QList<JavaInstallPtr> java_candidates;

    // Oracle
    QList<JavaInstallPtr> JRE64s = this->FindJavaFromRegistryKey(
        KEY_WOW64_64KEY, u"SOFTWARE\\JavaSoft\\Java Runtime Environment"_s,
        u"JavaHome"_s);
    QList<JavaInstallPtr> JDK64s = this->FindJavaFromRegistryKey(
        KEY_WOW64_64KEY, u"SOFTWARE\\JavaSoft\\Java Development Kit"_s,
        u"JavaHome"_s);
    QList<JavaInstallPtr> JRE32s = this->FindJavaFromRegistryKey(
        KEY_WOW64_32KEY, u"SOFTWARE\\JavaSoft\\Java Runtime Environment"_s,
        u"JavaHome"_s);
    QList<JavaInstallPtr> JDK32s = this->FindJavaFromRegistryKey(
        KEY_WOW64_32KEY, u"SOFTWARE\\JavaSoft\\Java Development Kit"_s,
        u"JavaHome"_s);

    // Oracle for Java 9 and newer
    QList<JavaInstallPtr> NEWJRE64s = this->FindJavaFromRegistryKey(
        KEY_WOW64_64KEY, u"SOFTWARE\\JavaSoft\\JRE"_s, u"JavaHome"_s);
    QList<JavaInstallPtr> NEWJDK64s = this->FindJavaFromRegistryKey(
        KEY_WOW64_64KEY, u"SOFTWARE\\JavaSoft\\JDK"_s, u"JavaHome"_s);
    QList<JavaInstallPtr> NEWJRE32s = this->FindJavaFromRegistryKey(
        KEY_WOW64_32KEY, u"SOFTWARE\\JavaSoft\\JRE"_s, u"JavaHome"_s);
    QList<JavaInstallPtr> NEWJDK32s = this->FindJavaFromRegistryKey(
        KEY_WOW64_32KEY, u"SOFTWARE\\JavaSoft\\JDK"_s, u"JavaHome"_s);

    // AdoptOpenJDK
    QList<JavaInstallPtr> ADOPTOPENJRE32s = this->FindJavaFromRegistryKey(
        KEY_WOW64_32KEY, u"SOFTWARE\\AdoptOpenJDK\\JRE"_s, u"Path"_s,
        u"\\hotspot\\MSI"_s);
    QList<JavaInstallPtr> ADOPTOPENJRE64s = this->FindJavaFromRegistryKey(
        KEY_WOW64_64KEY, u"SOFTWARE\\AdoptOpenJDK\\JRE"_s, u"Path"_s,
        u"\\hotspot\\MSI"_s);
    QList<JavaInstallPtr> ADOPTOPENJDK32s = this->FindJavaFromRegistryKey(
        KEY_WOW64_32KEY, u"SOFTWARE\\AdoptOpenJDK\\JDK"_s, u"Path"_s,
        u"\\hotspot\\MSI"_s);
    QList<JavaInstallPtr> ADOPTOPENJDK64s = this->FindJavaFromRegistryKey(
        KEY_WOW64_64KEY, u"SOFTWARE\\AdoptOpenJDK\\JDK"_s, u"Path"_s,
        u"\\hotspot\\MSI"_s);

    // Eclipse Foundation
    QList<JavaInstallPtr> FOUNDATIONJDK32s = this->FindJavaFromRegistryKey(
        KEY_WOW64_32KEY, u"SOFTWARE\\Eclipse Foundation\\JDK"_s, u"Path"_s,
        u"\\hotspot\\MSI"_s);
    QList<JavaInstallPtr> FOUNDATIONJDK64s = this->FindJavaFromRegistryKey(
        KEY_WOW64_64KEY, u"SOFTWARE\\Eclipse Foundation\\JDK"_s, u"Path"_s,
        u"\\hotspot\\MSI"_s);

    // Eclipse Adoptium
    QList<JavaInstallPtr> ADOPTIUMJRE32s = this->FindJavaFromRegistryKey(
        KEY_WOW64_32KEY, u"SOFTWARE\\Eclipse Adoptium\\JRE"_s, u"Path"_s,
        u"\\hotspot\\MSI"_s);
    QList<JavaInstallPtr> ADOPTIUMJRE64s = this->FindJavaFromRegistryKey(
        KEY_WOW64_64KEY, u"SOFTWARE\\Eclipse Adoptium\\JRE"_s, u"Path"_s,
        u"\\hotspot\\MSI"_s);
    QList<JavaInstallPtr> ADOPTIUMJDK32s = this->FindJavaFromRegistryKey(
        KEY_WOW64_32KEY, u"SOFTWARE\\Eclipse Adoptium\\JDK"_s, u"Path"_s,
        u"\\hotspot\\MSI"_s);
    QList<JavaInstallPtr> ADOPTIUMJDK64s = this->FindJavaFromRegistryKey(
        KEY_WOW64_64KEY, u"SOFTWARE\\Eclipse Adoptium\\JDK"_s, u"Path"_s,
        u"\\hotspot\\MSI"_s);

    // Microsoft
    QList<JavaInstallPtr> MICROSOFTJDK64s = this->FindJavaFromRegistryKey(
        KEY_WOW64_64KEY, u"SOFTWARE\\Microsoft\\JDK"_s, u"Path"_s, u"\\hotspot\\MSI"_s);

    // Azul Zulu
    QList<JavaInstallPtr> ZULU64s = this->FindJavaFromRegistryKey(
        KEY_WOW64_64KEY, u"SOFTWARE\\Azul Systems\\Zulu"_s, u"InstallationPath"_s);
    QList<JavaInstallPtr> ZULU32s = this->FindJavaFromRegistryKey(
        KEY_WOW64_32KEY, u"SOFTWARE\\Azul Systems\\Zulu"_s, u"InstallationPath"_s);

    // BellSoft Liberica
    QList<JavaInstallPtr> LIBERICA64s = this->FindJavaFromRegistryKey(
        KEY_WOW64_64KEY, u"SOFTWARE\\BellSoft\\Liberica"_s, u"InstallationPath"_s);
    QList<JavaInstallPtr> LIBERICA32s = this->FindJavaFromRegistryKey(
        KEY_WOW64_32KEY, u"SOFTWARE\\BellSoft\\Liberica"_s, u"InstallationPath"_s);

    // List x64 before x86
    java_candidates.append(JRE64s);
    java_candidates.append(NEWJRE64s);
    java_candidates.append(ADOPTOPENJRE64s);
    java_candidates.append(ADOPTIUMJRE64s);
    java_candidates.append(
        MakeJavaPtr(u"C:/Program Files/Java/jre8/bin/javaw.exe"_s));
    java_candidates.append(
        MakeJavaPtr(u"C:/Program Files/Java/jre7/bin/javaw.exe"_s));
    java_candidates.append(
        MakeJavaPtr(u"C:/Program Files/Java/jre6/bin/javaw.exe"_s));
    java_candidates.append(JDK64s);
    java_candidates.append(NEWJDK64s);
    java_candidates.append(ADOPTOPENJDK64s);
    java_candidates.append(FOUNDATIONJDK64s);
    java_candidates.append(ADOPTIUMJDK64s);
    java_candidates.append(MICROSOFTJDK64s);
    java_candidates.append(ZULU64s);
    java_candidates.append(LIBERICA64s);

    java_candidates.append(JRE32s);
    java_candidates.append(NEWJRE32s);
    java_candidates.append(ADOPTOPENJRE32s);
    java_candidates.append(ADOPTIUMJRE32s);
    java_candidates.append(
        MakeJavaPtr(u"C:/Program Files (x86)/Java/jre8/bin/javaw.exe"_s));
    java_candidates.append(
        MakeJavaPtr(u"C:/Program Files (x86)/Java/jre7/bin/javaw.exe"_s));
    java_candidates.append(
        MakeJavaPtr(u"C:/Program Files (x86)/Java/jre6/bin/javaw.exe"_s));
    java_candidates.append(JDK32s);
    java_candidates.append(NEWJDK32s);
    java_candidates.append(ADOPTOPENJDK32s);
    java_candidates.append(FOUNDATIONJDK32s);
    java_candidates.append(ADOPTIUMJDK32s);
    java_candidates.append(ZULU32s);
    java_candidates.append(LIBERICA32s);

    java_candidates.append(MakeJavaPtr(this->GetDefaultJava()->path));

    QList<QString> candidates;
    for (JavaInstallPtr java_candidate : java_candidates)
    {
        if (!candidates.contains(java_candidate->path))
        {
            candidates.append(java_candidate->path);
        }
    }

    return addJavasFromEnv(candidates);
}

#elif defined(Q_OS_MACOS)
QList<QString> JavaUtils::FindJavaPaths()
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
    QDir libraryJVMDir(u"/Library/Java/JavaVirtualMachines/"_s);
    QStringList libraryJVMJavas =
        libraryJVMDir.entryList(QDir::Dirs | QDir::NoDotAndDotDot);
    for (const QString& java : std::as_const(libraryJVMJavas))
    {
        javas.append(libraryJVMDir.absolutePath() + u'/' + java +
                     u"/Contents/Home/bin/java"_s);
        javas.append(libraryJVMDir.absolutePath() + u'/' + java +
                     u"/Contents/Home/jre/bin/java"_s);
    }
    QDir systemLibraryJVMDir(u"/System/Library/Java/JavaVirtualMachines/"_s);
    QStringList systemLibraryJVMJavas =
        systemLibraryJVMDir.entryList(QDir::Dirs | QDir::NoDotAndDotDot);
    for (const QString& java : std::as_const(systemLibraryJVMJavas))
    {
        javas.append(systemLibraryJVMDir.absolutePath() + u'/' + java +
                     u"/Contents/Home/bin/java"_s);
        javas.append(systemLibraryJVMDir.absolutePath() + u'/' + java +
                     u"/Contents/Commands/java"_s);
    }
    return addJavasFromEnv(javas);
}

#elif defined(Q_OS_LINUX)
namespace
{
void scanJavaDir(QList<QString>& javas, const QString& path)
{
    QDir dir(path);
    if (!dir.exists())
    {
        return;
    }
    auto entries =
        dir.entryInfoList(QDir::Dirs | QDir::NoDotAndDotDot | QDir::NoSymLinks);
    for (auto& entry : entries)
    {
        QString prefix;
        if (entry.isAbsolute())
        {
            prefix = entry.absoluteFilePath();
        }
        else
        {
            prefix = entry.filePath();
        }

        javas.append(FS::pathCombine(prefix, u"jre/bin/java"_s));
        javas.append(FS::pathCombine(prefix, u"bin/java"_s));
    }
}
}  // namespace

QList<QString> JavaUtils::FindJavaPaths()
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
    auto appdirPath = qEnvironmentVariable("APPDIR");
    if (!appdirPath.isEmpty())
    {
        scanJavaDir(javas, FS::pathCombine(appdirPath, u"usr/lib/jvm"_s));
    }

    // Default SDKMAN directory can be overwritten via SDKMAN_DIR env var
    // (default $HOME/.sdkman) see https://sdkman.io/install
    auto sdkmanInstallPath = qEnvironmentVariable(
        "SDKMAN_DIR", FS::pathCombine(QDir::homePath(), u".sdkman"_s));
    scanJavaDir(javas,
                FS::pathCombine(sdkmanInstallPath, u"candidates/java"_s));
    // Default ASDF directory can be overwritten via ASDF_DIR or ASDF_DATA_DIR
    // env vars (default $HOME/.asdf) see
    // https://asdf-vm.com/manage/configuration.html#asdf-dir
    auto asdfDataPath = qEnvironmentVariable(
        "ASDF_DATA_DIR",
        qEnvironmentVariable("ASDF_DIR",
                             FS::pathCombine(QDir::homePath(), u".asdf"_s)));
    scanJavaDir(javas, FS::pathCombine(asdfDataPath, u"installs/java"_s));

    return addJavasFromEnv(javas);
}
#else
QList<QString> JavaUtils::FindJavaPaths()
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
