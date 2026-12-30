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

#include "JavaRuntime.h"
#include "Logging.h"

#include <QDebug>
#include <QDir>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSysInfo>

#include <algorithm>

#include "FileSystem.h"
#include "Version.h"

using namespace Qt::StringLiterals;

namespace JavaRuntime
{

namespace
{
const QString g_metadata_file = QStringLiteral("java-runtime.json");
}  // namespace

QList<Provider> allProviders()
{
    return {Provider::Mojang, Provider::Adoptium, Provider::Azul,
            Provider::Semeru};
}

QString providerId(Provider provider)
{
    switch (provider)
    {
        case Provider::Mojang:
            return u"mojang"_s;
        case Provider::Adoptium:
            return u"adoptium"_s;
        case Provider::Azul:
            return u"azul"_s;
        case Provider::Semeru:
            return u"semeru"_s;
    }
    return {};
}

QString providerName(Provider provider)
{
    switch (provider)
    {
        case Provider::Mojang:
            return u"Mojang"_s;
        case Provider::Adoptium:
            return u"Adoptium"_s;
        case Provider::Azul:
            return u"Azul Zulu"_s;
        case Provider::Semeru:
            return u"IBM Semeru"_s;
    }
    return {};
}

QString metaUid(Provider provider)
{
    switch (provider)
    {
        case Provider::Mojang:
            return u"net.minecraft.java"_s;
        case Provider::Adoptium:
            return u"net.adoptium.java"_s;
        case Provider::Azul:
            return u"com.azul.java"_s;
        case Provider::Semeru:
            return u"com.ibm.java"_s;
    }
    return {};
}

std::optional<Provider> providerFromId(const QString& id)
{
    for (const auto provider : allProviders())
    {
        if (providerId(provider) == id)
        {
            return provider;
        }
    }
    return std::nullopt;
}

QString hostArch()
{
    const QString arch = QSysInfo::currentCpuArchitecture();
    if (arch == "x86_64"_L1)
    {
        return u"x64"_s;
    }
    if (arch == "i386"_L1)
    {
        return u"x86"_s;
    }
    if (arch == "arm64"_L1)
    {
        return u"aarch64"_s;
    }
    if (arch == "power64le"_L1)
    {
        return u"ppc64le"_s;
    }
    if (arch == "power64"_L1)
    {
        return u"ppc64"_s;
    }
    if (arch == "sparc64"_L1)
    {
        return u"sparcv9"_s;
    }
    if (arch == "arm"_L1 || arch == "ppc64le"_L1 || arch == "ppc64"_L1 ||
        arch == "s390x"_L1 || arch == "riscv64"_L1 || arch == "sparcv9"_L1 ||
        arch == "loongarch64"_L1)
    {
        return arch;
    }
    return {};
}

QString javaBinaryName()
{
#ifdef Q_OS_WIN
    return u"javaw.exe"_s;
#else
    return u"java"_s;
#endif
}

QString InstalledRuntime::displayName() const
{
    if (type.isEmpty())
    {
        return u"%1 %2"_s.arg(providerName(provider), version);
    }
    return u"%1 %2 (%3)"_s
        .arg(providerName(provider), version, type.toUpper());
}

QString runtimesRoot()
{
    return QDir::current().absoluteFilePath(u"java"_s);
}

QString runtimeFolderName(Provider provider, const QString& type,
                          const QString& version, const QString& component)
{
    // Mojang only ever has one build per component, newer builds replace it
    if (provider == Provider::Mojang && !component.isEmpty())
    {
        return FS::removeInvalidFilenameChars(u"mojang-%1"_s.arg(component));
    }
    QString name = u"%1-%2-%3"_s.arg(providerId(provider), type, version);
    for (QChar& ch : name)
    {
        const char16_t code = ch.unicode();
        const bool allowed =
            (code >= u'A' && code <= u'Z') || (code >= u'a' && code <= u'z') ||
            (code >= u'0' && code <= u'9') || code == u'.' || code == u'_' ||
            code == u'-';
        if (!allowed)
        {
            ch = u'_';
        }
    }
    return name;
}

Result<> writeMetadata(const InstalledRuntime& runtime)
{
    const QDir dir(runtime.directory);
    QJsonObject obj;
    obj.insert(u"formatVersion"_s, 1);
    obj.insert(u"provider"_s, providerId(runtime.provider));
    obj.insert(u"major"_s, runtime.major);
    obj.insert(u"version"_s, runtime.version);
    obj.insert(u"arch"_s, runtime.arch);
    obj.insert(u"type"_s, runtime.type);
    obj.insert(u"javaPath"_s, dir.relativeFilePath(runtime.javaPath));
    return FS::write(dir.absoluteFilePath(g_metadata_file),
                     QJsonDocument(obj).toJson());
}

static std::optional<InstalledRuntime> readMetadata(const QString& directory)
{
    const QDir dir(directory);
    QFile file(dir.absoluteFilePath(g_metadata_file));
    if (!file.open(QIODevice::ReadOnly))
    {
        return std::nullopt;
    }

    QJsonParseError error;
    const auto doc = QJsonDocument::fromJson(file.readAll(), &error);
    if (error.error != QJsonParseError::NoError || !doc.isObject())
    {
        qCWarning(lcJava) << "Invalid Java runtime metadata in" << directory
                   << error.errorString();
        return std::nullopt;
    }
    const auto obj = doc.object();

    const auto provider = providerFromId(obj.value("provider"_L1).toString());
    if (!provider)
    {
        return std::nullopt;
    }

    InstalledRuntime runtime;
    runtime.provider = *provider;
    runtime.major = obj.value("major"_L1).toInt();
    runtime.version = obj.value("version"_L1).toString();
    runtime.arch = obj.value("arch"_L1).toString();
    runtime.type = obj.value("type"_L1).toString();
    runtime.directory = dir.absolutePath();
    const auto java_path = FS::resolvePathInside(
        runtime.directory, obj.value("javaPath"_L1).toString());
    // the metadata must not point outside of its own runtime
    if (!java_path || !QFileInfo(*java_path).isFile())
    {
        return std::nullopt;
    }
    runtime.javaPath = *java_path;
    return runtime;
}

static bool runtimeOrder(const InstalledRuntime& a, const InstalledRuntime& b)
{
    if (a.major != b.major)
    {
        return a.major > b.major;
    }
    if (a.provider != b.provider)
    {
        return a.provider < b.provider;
    }
    // newest build first, so lookups pick it
    return Version(b.version) < Version(a.version);
}

static bool runsOnHost(const InstalledRuntime& runtime, const QString& host)
{
    return runtime.arch.isEmpty() || runtime.arch == host;
}

QList<InstalledRuntime> installedRuntimes()
{
    QList<InstalledRuntime> result;
    const QDir root(runtimesRoot());
    if (!root.exists())
    {
        return result;
    }

    for (const auto& entry :
         root.entryInfoList(QDir::Dirs | QDir::NoDotAndDotDot, QDir::Name))
    {
        if (auto runtime = readMetadata(entry.absoluteFilePath()))
        {
            result.append(*runtime);
        }
    }
    std::sort(result.begin(), result.end(), runtimeOrder);
    return result;
}

std::optional<InstalledRuntime> findInstalled(const QList<int>& majors,
                                              Provider preferred)
{
    const auto installed = installedRuntimes();
    const QString host = hostArch();

    for (const int major : majors)
    {
        for (const auto& runtime : installed)
        {
            if (runtime.major == major && runtime.provider == preferred &&
                runsOnHost(runtime, host))
            {
                return runtime;
            }
        }
    }
    for (const int major : majors)
    {
        for (const auto& runtime : installed)
        {
            if (runtime.major == major && runsOnHost(runtime, host))
            {
                return runtime;
            }
        }
    }
    return std::nullopt;
}

Result<> removeRuntime(const InstalledRuntime& runtime)
{
    const QString root = QDir::cleanPath(runtimesRoot());
    const QString dir = QDir::cleanPath(runtime.directory);
    const QString canonical_root = QDir(root).canonicalPath();
    const QString canonical_parent =
        QFileInfo(dir).absoluteDir().canonicalPath();
    if (!FS::isPathInside(root, dir) || canonical_root.isEmpty() ||
        canonical_parent != canonical_root)
    {
        qCWarning(lcJava) << "Refusing to delete Java runtime outside of"
                          << root << ":" << dir;
        return Unexpected(
            QObject::tr("Refusing to delete %1 because it is outside the "
                        "managed Java runtimes folder.")
                .arg(dir));
    }
    if (!FS::deletePath(dir))
    {
        return Unexpected(
            QObject::tr("Could not delete %1. Is it still in use?").arg(dir));
    }
    return {};
}

}  // namespace JavaRuntime
