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

#include "JavaRuntimeTasks.h"
#include "Logging.h"

#include <QDebug>
#include <QDirIterator>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSet>
#include <QStringView>
#include <QUrlQuery>
#include <QtConcurrentRun>

#include <algorithm>
#include <set>
#include <utility>

#include "Application.h"
#include "ArchiveExtractor.h"
#include "FileSystem.h"
#include "meta/Index.h"
#include "meta/Version.h"
#include "meta/VersionList.h"
#include "minecraft/VersionFile.h"
#include "net/ChecksumValidator.h"
#include "net/Mode.h"

using namespace Qt::StringLiterals;

namespace JavaRuntime
{

namespace
{

const QString g_mojang_index =
    u"https://launchermeta.mojang.com/v1/products/java-runtime/"
    "2ec0cc96c44e5a76b9c8b7c39df7210883d12871/all.json"_s;
const QString g_adoptium_api = u"https://api.adoptium.net/v3"_s;
const QString g_azul_api =
    u"https://api.azul.com/metadata/v1/zulu/packages/"_s;
// IBM no longer runs a Semeru metadata API, the GitHub releases are the source
// of truth.
const QString g_semeru_releases =
    u"https://api.github.com/repos/ibmruntimes/semeru%1-binaries/releases"_s;
const QList<int> g_semeru_majors = {25, 21, 17, 11, 8};

QString mojangPlatform()
{
    const QString arch = hostArch();
#if defined(Q_OS_WIN)
    if (arch == "x64"_L1)
    {
        return u"windows-x64"_s;
    }
    if (arch == "x86"_L1)
    {
        return u"windows-x86"_s;
    }
    if (arch == "aarch64"_L1)
    {
        return u"windows-arm64"_s;
    }
#elif defined(Q_OS_MACOS)
    if (arch == "aarch64"_L1)
    {
        return u"mac-os-arm64"_s;
    }
    if (arch == "x64"_L1)
    {
        return u"mac-os"_s;
    }
#elif defined(Q_OS_LINUX)
    if (arch == "x64"_L1)
    {
        return u"linux"_s;
    }
    if (arch == "x86"_L1)
    {
        return u"linux-i386"_s;
    }
#endif
    return {};
}

QString vendorOs()
{
#if defined(Q_OS_WIN)
    return u"windows"_s;
#elif defined(Q_OS_MACOS)
    return u"mac"_s;
#elif defined(Q_OS_LINUX)
    return u"linux"_s;
#else
    return {};
#endif
}

QString azulOs()
{
#if defined(Q_OS_WIN)
    return u"windows"_s;
#elif defined(Q_OS_MACOS)
    return u"macos"_s;
#elif defined(Q_OS_LINUX)
    return u"linux-glibc"_s;
#else
    return {};
#endif
}

QString archiveType()
{
#ifdef Q_OS_WIN
    return u"zip"_s;
#else
    return u"tar.gz"_s;
#endif
}

bool platformSupported()
{
    return !hostArch().isEmpty() && !vendorOs().isEmpty();
}

QUrl azulUrl(std::optional<int> major)
{
    QUrl url(g_azul_api);
    QUrlQuery query;
    if (major)
    {
        query.addQueryItem(u"java_version"_s, QString::number(*major));
    }
    query.addQueryItem(u"os"_s, azulOs());
    query.addQueryItem(u"arch"_s, hostArch());
    query.addQueryItem(u"archive_type"_s, archiveType());
    query.addQueryItem(u"javafx_bundled"_s, u"false"_s);
    query.addQueryItem(u"crac_supported"_s, u"false"_s);
    query.addQueryItem(u"release_status"_s, u"ga"_s);
    query.addQueryItem(u"availability_types"_s, u"CA"_s);
    if (major)
    {
        query.addQueryItem(u"page_size"_s, u"40"_s);
        query.addQueryItem(u"include_fields"_s,
                           u"java_package_type,build_date,sha256_hash"_s);
    }
    else
    {
        query.addQueryItem(u"latest"_s, u"true"_s);
        query.addQueryItem(u"page_size"_s, u"1000"_s);
    }
    url.setQuery(query);
    return url;
}

QUrl releaseListUrl(Provider provider, int major)
{
    switch (provider)
    {
        case Provider::Mojang:
            return QUrl(g_mojang_index);
        case Provider::Adoptium:
        {
            QUrl url(u"%1/assets/feature_releases/%2/ga"_s
                         .arg(g_adoptium_api)
                         .arg(major));
            QUrlQuery query;
            query.addQueryItem(u"os"_s, vendorOs());
            query.addQueryItem(u"architecture"_s, hostArch());
            query.addQueryItem(u"jvm_impl"_s, u"hotspot"_s);
            query.addQueryItem(u"page_size"_s, u"20"_s);
            query.addQueryItem(u"sort_order"_s, u"DESC"_s);
            url.setQuery(query);
            return url;
        }
        case Provider::Azul:
            return azulUrl(major);
        case Provider::Semeru:
            return QUrl(
                QString(g_semeru_releases + u"?per_page=20"_s).arg(major));
    }
    return {};
}

// Mojang's index also lists things that are not Java runtimes, like
// minecraft-java-exe on Windows
bool isMojangRuntimeComponent(QStringView component)
{
    return component.startsWith("java-runtime-"_L1) ||
           component.startsWith("jre-"_L1);
}

// "8u202", "1.8.0_51", "17.0.15" -> major version
int majorFromVersionName(QStringView view)
{
    qsizetype pos = 0;
    const qsizetype len = view.size();
    int first = 0;
    bool has_first = false;

    while (pos < len)
    {
        while (pos < len &&
               (view[pos].unicode() < u'0' || view[pos].unicode() > u'9'))
        {
            ++pos;
        }
        const qsizetype start = pos;
        while (pos < len && view[pos].unicode() >= u'0' &&
               view[pos].unicode() <= u'9')
        {
            ++pos;
        }
        if (start == pos)
        {
            break;
        }
        const int value = view.sliced(start, pos - start).toInt();
        if (!has_first)
        {
            first = value;
            has_first = true;
            if (first != 1)
            {
                return first;
            }
        }
        else
        {
            return value;
        }
    }
    return first;
}

QJsonDocument parseJson(const QByteArray& data)
{
    QJsonParseError error;
    const auto doc = QJsonDocument::fromJson(data, &error);
    if (error.error != QJsonParseError::NoError)
    {
        qCWarning(lcJava) << "Could not parse Java metadata:" << error.errorString();
    }
    return doc;
}

QDateTime parseDate(QStringView text)
{
    return QDateTime::fromString(text, Qt::ISODate);
}

QString findJavaBinary(const QString& directory)
{
    QString best;
    QDirIterator it(directory, {javaBinaryName()}, QDir::Files,
                    QDirIterator::Subdirectories);
    while (it.hasNext())
    {
        const QString path = it.next();
        if (QFileInfo(path).dir().dirName() != "bin"_L1)
        {
            continue;
        }
        // a JDK 8 has both bin/java and jre/bin/java, the outer one is the
        // right one
        if (best.isEmpty() || path.size() < best.size())
        {
            best = path;
        }
    }
    return best;
}

void makeExecutable(const QString& path)
{
    QFile file(path);
    file.setPermissions(file.permissions() | QFileDevice::ExeOwner |
                        QFileDevice::ExeUser | QFileDevice::ExeGroup |
                        QFileDevice::ExeOther);
}

QList<Release> parseMojang(const QJsonDocument& doc, int major)
{
    QList<Release> result;
    const auto platform = doc.object().value(mojangPlatform()).toObject();
    for (auto it = platform.begin(); it != platform.end(); ++it)
    {
        const auto entries = it.value().toArray();
        if (entries.isEmpty() || !isMojangRuntimeComponent(it.key()))
        {
            continue;
        }
        const auto entry = entries[0].toObject();
        const auto version = entry.value("version"_L1).toObject();
        if (majorFromVersionName(version.value("name"_L1).toString()) != major)
        {
            continue;
        }
        const auto manifest = entry.value("manifest"_L1).toObject();
        Release release;
        release.provider = Provider::Mojang;
        release.major = major;
        release.version = version.value("name"_L1).toString();
        release.name = it.key();
        release.released = parseDate(version.value("released"_L1).toString());
        release.type = u"jre"_s;
        release.url = manifest.value("url"_L1).toString();
        release.sha1 = QByteArray::fromHex(
            manifest.value("sha1"_L1).toString().toLatin1());
        release.mojangComponent = it.key();
        release.manifest = true;
        if (!release.url.isEmpty())
        {
            result.append(release);
        }
    }
    return result;
}

QList<Release> parseAdoptium(const QJsonDocument& doc, int major)
{
    QList<Release> result;
    for (const auto value : doc.array())
    {
        const auto obj = value.toObject();
        for (const auto binary_value : obj.value("binaries"_L1).toArray())
        {
            const auto binary = binary_value.toObject();
            const auto type = binary.value("image_type"_L1).toString();
            if (type != "jre"_L1 && type != "jdk"_L1)
            {
                continue;
            }
            const auto package = binary.value("package"_L1).toObject();
            Release release;
            release.provider = Provider::Adoptium;
            release.major = major;
            release.version = obj.value("version_data"_L1)
                                  .toObject()
                                  .value("openjdk_version"_L1)
                                  .toString();
            release.name = obj.value("release_name"_L1).toString();
            release.released =
                parseDate(binary.value("updated_at"_L1).toString());
            if (!release.released.isValid())
            {
                release.released =
                    parseDate(obj.value("timestamp"_L1).toString());
            }
            release.type = type;
            release.url = package.value("link"_L1).toString();
            release.sha256 = QByteArray::fromHex(
                package.value("checksum"_L1).toString().toLatin1());
            if (!release.url.isEmpty())
            {
                result.append(release);
            }
        }
    }
    return result;
}

QList<Release> parseAzul(const QJsonDocument& doc, int major)
{
    QList<Release> result;
    const QString suffix = u'.' + archiveType();
    for (const auto value : doc.array())
    {
        const auto obj = value.toObject();
        const auto type = obj.value("java_package_type"_L1).toString();
        if (type != "jre"_L1 && type != "jdk"_L1)
        {
            continue;
        }
        QStringList version;
        for (const auto part : obj.value("java_version"_L1).toArray())
        {
            version.append(QString::number(part.toInt()));
        }
        Release release;
        release.provider = Provider::Azul;
        release.major = major;
        release.version = version.join(u'.');
        release.name = obj.value("name"_L1).toString();
        if (release.name.endsWith(suffix))
        {
            release.name.chop(suffix.size());
        }
        release.released = parseDate(obj.value("build_date"_L1).toString());
        release.type = type;
        release.url = obj.value("download_url"_L1).toString();
        release.sha256 = QByteArray::fromHex(
            obj.value("sha256_hash"_L1).toString().toLatin1());
        if (!release.url.isEmpty())
        {
            result.append(release);
        }
    }
    return result;
}

QList<Release> parseSemeru(const QJsonDocument& doc, int major)
{
    QList<Release> result;
    const QString suffix = u'.' + archiveType();
    for (const auto value : doc.array())
    {
        const auto obj = value.toObject();
        if (obj.value("draft"_L1).toBool() ||
            obj.value("prerelease"_L1).toBool())
        {
            continue;
        }
        for (const auto& type : {u"jre"_s, u"jdk"_s})
        {
            const QString prefix = u"ibm-semeru-open-%1_%2_%3_"_s
                                       .arg(type, hostArch(), vendorOs());
            for (const auto asset_value : obj.value("assets"_L1).toArray())
            {
                const auto asset = asset_value.toObject();
                const auto name = asset.value("name"_L1).toString();
                if (!name.startsWith(prefix) || !name.endsWith(suffix))
                {
                    continue;
                }
                Release release;
                release.provider = Provider::Semeru;
                release.major = major;
                release.version = name.sliced(
                    prefix.size(), name.size() - prefix.size() - suffix.size());
                release.name = obj.value("tag_name"_L1).toString();
                release.released =
                    parseDate(obj.value("published_at"_L1).toString());
                release.type = type;
                release.url = asset.value("browser_download_url"_L1).toString();
                const auto digest = asset.value("digest"_L1).toString();
                if (digest.startsWith("sha256:"_L1))
                {
                    release.sha256 =
                        QByteArray::fromHex(QStringView(digest).sliced(7).toLatin1());
                }
                result.append(release);
                break;
            }
        }
    }
    return result;
}

bool newerRelease(const Release& a, const Release& b)
{
    return a.released > b.released;
}

// The platform in the naming of Prism Launcher's Java components
QString metaRuntimeOs()
{
    const QString arch = hostArch();
#if defined(Q_OS_WIN)
    const QString os = u"windows"_s;
#elif defined(Q_OS_MACOS)
    const QString os = u"mac-os"_s;
#elif defined(Q_OS_LINUX)
    const QString os = u"linux"_s;
#else
    const QString os;
#endif
    if (os.isEmpty() || arch.isEmpty())
    {
        return {};
    }
    if (arch == "aarch64"_L1)
    {
        return os + u"-arm64"_s;
    }
    if (arch == "arm"_L1)
    {
        return os + u"-arm32"_s;
    }
    return os + u"-"_s + arch;
}

// Java components name their versions after the major: java8, java21...
int metaMajor(QStringView version)
{
    if (!version.startsWith("java"_L1))
    {
        return 0;
    }
    return version.sliced(4).toInt();
}

QList<Release> parseMeta(const QJsonArray& runtimes, Provider provider,
                         int major)
{
    QList<Release> result;
    QSet<QString> urls;
    const QString os = metaRuntimeOs();
    for (const auto& value : runtimes)
    {
        const auto runtime = value.toObject();
        const auto download_type = runtime.value("downloadType"_L1).toString();
        if (runtime.value("runtimeOS"_L1).toString() != os ||
            (download_type != "manifest"_L1 && download_type != "archive"_L1))
        {
            continue;
        }

        Release release;
        release.provider = provider;
        release.major = major;
        release.name = runtime.value("name"_L1).toString();
        const auto version = runtime.value("version"_L1).toObject();
        release.version = version.value("name"_L1).toString();
        if (release.version.isEmpty())
        {
            release.version = u"%1.%2.%3"_s
                                  .arg(version.value("major"_L1).toInt())
                                  .arg(version.value("minor"_L1).toInt())
                                  .arg(version.value("security"_L1).toInt());
            if (version.contains("build"_L1))
            {
                release.version +=
                    u"+%1"_s.arg(version.value("build"_L1).toInt());
            }
        }
        release.released =
            parseDate(runtime.value("releaseTime"_L1).toString());
        release.type = runtime.value("packageType"_L1).toString(u"jre"_s);
        release.url = runtime.value("url"_L1).toString();
        release.manifest = download_type == "manifest"_L1;
        const auto checksum = runtime.value("checksum"_L1).toObject();
        const auto hash = QByteArray::fromHex(
            checksum.value("hash"_L1).toString().toLatin1());
        if (checksum.value("type"_L1).toString() == "sha256"_L1)
        {
            release.sha256 = hash;
        }
        else
        {
            release.sha1 = hash;
        }
        // For Mojang, the name is the runtime component, even when the
        // metadata fills a gap with another vendor's build
        if (provider == Provider::Mojang)
        {
            release.mojangComponent = release.name;
        }

        if (!release.url.isEmpty() && !urls.contains(release.url))
        {
            urls.insert(release.url);
            result.append(release);
        }
    }
    return result;
}

// Loads the metadata index if it isn't yet. Returns the download to wait for,
// null if there is nothing to wait for.
Task* loadMetaIndex()
{
    auto* index = APPLICATION->metadataIndex();
    if (index->isLoaded())
    {
        return nullptr;
    }
    index->load(Net::Mode::Online);
    return index->getCurrentTask();
}

}  // namespace

bool isLts(int major)
{
    return major == 8 || major == 11 || (major >= 17 && (major - 17) % 4 == 0);
}

// ---------------------------------------------------------------------------------------------------------------------

VersionListTask::VersionListTask(Provider provider)
    : Task(nullptr), m_provider(provider)
{
    setAbortable(true);
}

bool VersionListTask::abort()
{
    if (m_job)
    {
        m_job->abort();
    }
    if (m_metaTask)
    {
        disconnect(m_metaTask.data(), nullptr, this, nullptr);
    }
    emitAborted();
    return true;
}

void VersionListTask::executeTask()
{
    if (!platformSupported())
    {
        emitFailed(tr("Downloading Java is not supported on this platform."));
        return;
    }

    // A metadata server that lists the provider's runtimes, like Prism
    // Launcher's, is used instead of the provider's own servers
    setStatus(tr("Fetching Java versions"));
    m_metaTask = loadMetaIndex();
    if (m_metaTask)
    {
        connect(m_metaTask.data(), &Task::finished, this,
                &VersionListTask::metaIndexLoaded, Qt::QueuedConnection);
        return;
    }
    metaIndexLoaded();
}

void VersionListTask::metaIndexLoaded()
{
    m_metaTask.clear();
    auto* index = APPLICATION->metadataIndex();
    const QString uid = metaUid(m_provider);
    if (!index->isLoaded() || !index->hasUid(uid))
    {
        fetchFromProvider();
        return;
    }

    setStatus(tr("Fetching Java versions from metadata server"));
    auto list = index->get(uid);
    list->load(Net::Mode::Online);
    m_metaTask = list->getCurrentTask();
    if (m_metaTask)
    {
        connect(m_metaTask.data(), &Task::finished, this,
                &VersionListTask::metaListLoaded, Qt::QueuedConnection);
        return;
    }
    metaListLoaded();
}

void VersionListTask::metaListLoaded()
{
    m_metaTask.clear();
    auto list = APPLICATION->metadataIndex()->get(metaUid(m_provider));
    if (!list->isLoaded())
    {
        emitFailed(
            tr("Could not load the Java versions from the metadata server."));
        return;
    }

    std::set<int> majors;
    for (const auto& version : list->versions())
    {
        const int major = metaMajor(version->version());
        if (major >= 8)
        {
            majors.insert(major);
        }
    }
    for (auto it = majors.rbegin(); it != majors.rend(); ++it)
    {
        m_majors.append(*it);
    }
    emitSucceeded();
}

void VersionListTask::fetchFromProvider()
{
    QUrl url;
    switch (m_provider)
    {
        case Provider::Mojang:
            url = QUrl(g_mojang_index);
            break;
        case Provider::Adoptium:
            url = QUrl(g_adoptium_api + u"/info/available_releases"_s);
            break;
        case Provider::Azul:
            url = azulUrl(std::nullopt);
            break;
        case Provider::Semeru:
            m_majors = g_semeru_majors;
            emitSucceeded();
            return;
    }

    setStatus(
        tr("Fetching Java versions from %1").arg(providerName(m_provider)));
    m_job.reset(new NetJob(tr("Java version list"), APPLICATION->network()));
    m_job->addNetAction(Net::Download::makeByteArray(url, &m_data));
    connect(m_job.get(), &Task::succeeded, this,
            &VersionListTask::jobSucceeded);
    connect(m_job.get(), &Task::failed, this, &VersionListTask::jobFailed);
    connect(m_job.get(), &Task::progress, this, &Task::setProgress);
    connect(m_job.get(), &Task::details, this, &Task::details);
    m_job->start();
}

void VersionListTask::jobSucceeded()
{
    m_job.reset();
    parse();
    emitSucceeded();
}

void VersionListTask::jobFailed(QString reason)
{
    m_job.reset();
    emitFailed(reason);
}

void VersionListTask::parse()
{
    const auto doc = parseJson(m_data);
    std::set<int> majors;

    switch (m_provider)
    {
        case Provider::Mojang:
        {
            const auto platform =
                doc.object().value(mojangPlatform()).toObject();
            for (auto it = platform.begin(); it != platform.end(); ++it)
            {
                const auto entries = it.value().toArray();
                if (!entries.isEmpty() && isMojangRuntimeComponent(it.key()))
                {
                    majors.insert(majorFromVersionName(entries[0]
                                                           .toObject()
                                                           .value("version"_L1)
                                                           .toObject()
                                                           .value("name"_L1)
                                                           .toString()));
                }
            }
            break;
        }
        case Provider::Adoptium:
            for (const auto value :
                 doc.object().value("available_releases"_L1).toArray())
            {
                majors.insert(value.toInt());
            }
            break;
        case Provider::Azul:
            for (const auto value : doc.array())
            {
                const auto version =
                    value.toObject().value("java_version"_L1).toArray();
                if (!version.isEmpty())
                {
                    majors.insert(version[0].toInt());
                }
            }
            break;
        case Provider::Semeru:
            break;
    }

    for (auto it = majors.rbegin(); it != majors.rend(); ++it)
    {
        if (*it >= 8)
        {
            m_majors.append(*it);
        }
    }
}

// ---------------------------------------------------------------------------------------------------------------------

ReleaseListTask::ReleaseListTask(Provider provider, int major)
    : Task(nullptr), m_provider(provider), m_major(major)
{
    setAbortable(true);
}

bool ReleaseListTask::abort()
{
    if (m_job)
    {
        m_job->abort();
    }
    if (m_metaTask)
    {
        disconnect(m_metaTask.data(), nullptr, this, nullptr);
    }
    emitAborted();
    return true;
}

void ReleaseListTask::executeTask()
{
    if (!platformSupported())
    {
        emitFailed(tr("Downloading Java is not supported on this platform."));
        return;
    }

    // Like the version list, the metadata server comes first when it lists
    // the provider's runtimes
    setStatus(tr("Fetching Java %1 builds").arg(m_major));
    m_metaTask = loadMetaIndex();
    if (m_metaTask)
    {
        connect(m_metaTask.data(), &Task::finished, this,
                &ReleaseListTask::metaIndexLoaded, Qt::QueuedConnection);
        return;
    }
    metaIndexLoaded();
}

void ReleaseListTask::metaIndexLoaded()
{
    m_metaTask.clear();
    auto* index = APPLICATION->metadataIndex();
    const QString uid = metaUid(m_provider);
    if (!index->isLoaded() || !index->hasUid(uid))
    {
        fetchFromProvider();
        return;
    }

    setStatus(tr("Fetching Java %1 builds from metadata server").arg(m_major));
    auto list = index->get(uid);
    list->load(Net::Mode::Online);
    m_metaTask = list->getCurrentTask();
    if (m_metaTask)
    {
        connect(m_metaTask.data(), &Task::finished, this,
                &ReleaseListTask::metaListLoaded, Qt::QueuedConnection);
        return;
    }
    metaListLoaded();
}

void ReleaseListTask::metaListLoaded()
{
    m_metaTask.clear();
    const QString uid = metaUid(m_provider);
    auto list = APPLICATION->metadataIndex()->get(uid);
    if (!list->isLoaded())
    {
        emitFailed(
            tr("Could not load the Java versions from the metadata server."));
        return;
    }
    // The metadata server is the source for this provider now, so a major it
    // doesn't list has no builds
    const QString id = u"java%1"_s.arg(m_major);
    if (!list->hasVersion(id))
    {
        emitSucceeded();
        return;
    }

    auto version = APPLICATION->metadataIndex()->get(uid, id);
    version->load(Net::Mode::Online);
    m_metaTask = version->getCurrentTask();
    if (m_metaTask)
    {
        connect(m_metaTask.data(), &Task::finished, this,
                &ReleaseListTask::metaVersionLoaded, Qt::QueuedConnection);
        return;
    }
    metaVersionLoaded();
}

void ReleaseListTask::metaVersionLoaded()
{
    m_metaTask.clear();
    auto version = APPLICATION->metadataIndex()->get(
        metaUid(m_provider), u"java%1"_s.arg(m_major));
    const auto data = version->data();
    if (!data)
    {
        emitFailed(
            tr("Could not load the Java %1 builds from the metadata server.")
                .arg(m_major));
        return;
    }
    m_releases = parseMeta(data->runtimes, m_provider, m_major);
    std::stable_sort(m_releases.begin(), m_releases.end(), newerRelease);
    emitSucceeded();
}

void ReleaseListTask::fetchFromProvider()
{
    setStatus(tr("Fetching Java %1 builds from %2")
                  .arg(m_major)
                  .arg(providerName(m_provider)));
    m_job.reset(new NetJob(tr("Java release list"), APPLICATION->network()));
    m_job->addNetAction(Net::Download::makeByteArray(
        releaseListUrl(m_provider, m_major), &m_data));
    connect(m_job.get(), &Task::succeeded, this,
            &ReleaseListTask::jobSucceeded);
    connect(m_job.get(), &Task::failed, this, &ReleaseListTask::jobFailed);
    connect(m_job.get(), &Task::progress, this, &Task::setProgress);
    connect(m_job.get(), &Task::details, this, &Task::details);
    m_job->start();
}

void ReleaseListTask::jobSucceeded()
{
    m_job.reset();
    parse();
    emitSucceeded();
}

void ReleaseListTask::jobFailed(QString reason)
{
    m_job.reset();
    emitFailed(reason);
}

void ReleaseListTask::parse()
{
    const auto doc = parseJson(m_data);
    switch (m_provider)
    {
        case Provider::Mojang:
            m_releases = parseMojang(doc, m_major);
            break;
        case Provider::Adoptium:
            m_releases = parseAdoptium(doc, m_major);
            break;
        case Provider::Azul:
            m_releases = parseAzul(doc, m_major);
            break;
        case Provider::Semeru:
            m_releases = parseSemeru(doc, m_major);
            break;
    }
    std::stable_sort(m_releases.begin(), m_releases.end(), newerRelease);
}

std::optional<Release> ReleaseListTask::recommended() const
{
    // the list is sorted newest first. Snapshot components come last, some
    // platforms only have those.
    for (const bool snapshots : {false, true})
    {
        for (const auto& type : {u"jre"_s, u"jdk"_s})
        {
            for (const auto& release : m_releases)
            {
                if (release.type == type &&
                    release.mojangComponent.endsWith("-snapshot"_L1) ==
                        snapshots)
                {
                    return release;
                }
            }
        }
    }
    return std::nullopt;
}

// ---------------------------------------------------------------------------------------------------------------------

InstallTask::InstallTask(Release release)
    : Task(nullptr),
      m_provider(release.provider),
      m_release(std::move(release)),
      m_progress_reporter(this, this)
{
    setAbortable(true);
    connect(&m_extractWatcher, &QFutureWatcher<QString>::finished, this,
            &InstallTask::extractFinished);
    connect(&m_installWatcher, &QFutureWatcher<InstallOutcome>::finished, this,
            &InstallTask::installFinished);
}

InstallTask::InstallTask(Provider provider, QList<int> majors)
    : Task(nullptr),
      m_provider(provider),
      m_majors(std::move(majors)),
      m_progress_reporter(this, this)
{
    setAbortable(true);
    connect(&m_extractWatcher, &QFutureWatcher<QString>::finished, this,
            &InstallTask::extractFinished);
    connect(&m_installWatcher, &QFutureWatcher<InstallOutcome>::finished, this,
            &InstallTask::installFinished);
}

bool InstallTask::abort()
{
    if (!canAbort())
    {
        return false;
    }
    m_aborted = true;
    if (m_listTask)
    {
        disconnect(m_listTask.get(), nullptr, this, nullptr);
        m_listTask->abort();
    }
    if (m_job)
    {
        m_job->abort();
    }
    emitAborted();
    return true;
}

void InstallTask::runJob(NetJob::Ptr job, void (InstallTask::*next)())
{
    m_job = std::move(job);
    m_afterJob = next;
    connect(m_job.get(), &Task::succeeded, this, &InstallTask::jobSucceeded);
    connect(m_job.get(), &Task::failed, this, &InstallTask::jobFailed);
    connect(m_job.get(), &Task::status, this, &Task::setStatus);
    connect(m_job.get(), &Task::progress, this, &Task::setProgress);
    connect(m_job.get(), &Task::progressFormat, this, &Task::setProgressFormat);
    connect(m_job.get(), &Task::details, this, &Task::details);
    m_job->start();
}

void InstallTask::jobSucceeded()
{
    m_job.reset();
    if (!m_aborted)
    {
        (this->*m_afterJob)();
    }
}

void InstallTask::jobFailed(QString reason)
{
    m_job.reset();
    if (!m_aborted)
    {
        emitFailed(reason);
    }
}

void InstallTask::executeTask()
{
    if (!platformSupported())
    {
        emitFailed(tr("Downloading Java is not supported on this platform."));
        return;
    }
    if (!m_release.url.isEmpty())
    {
        download();
        return;
    }
    if (m_majors.isEmpty())
    {
        emitFailed(tr("No Java version was requested."));
        return;
    }
    resolveNext();
}

void InstallTask::resolveNext()
{
    if (m_majorIndex >= m_majors.size())
    {
        QStringList majors;
        for (const int major : m_majors)
        {
            majors.append(QString::number(major));
        }
        QString message = tr("%1 does not provide Java %2 for this platform.")
                              .arg(providerName(m_provider),
                                   majors.join(u", "_s));
        if (!m_lastError.isEmpty())
        {
            message += u"\n"_s + tr("Last error: %1").arg(m_lastError);
        }
        emitFailed(message);
        return;
    }

    const int major = m_majors[m_majorIndex];
    setStatus(tr("Looking for Java %1 from %2")
                  .arg(major)
                  .arg(providerName(m_provider)));
    setProgressFormat(QString());
    setProgress(0, 0);
    m_listTask.reset(new ReleaseListTask(m_provider, major));
    connect(m_listTask.get(), &Task::finished, this,
            &InstallTask::releaseListFinished);
    connect(m_listTask.get(), &Task::progress, this, &Task::setProgress);
    connect(m_listTask.get(), &Task::progressFormat, this,
            &Task::setProgressFormat);
    connect(m_listTask.get(), &Task::status, this, &Task::setStatus);
    connect(m_listTask.get(), &Task::details, this, &Task::details);
    m_listTask->start();
}

void InstallTask::releaseListFinished()
{
    auto task = std::move(m_listTask);
    if (m_aborted)
    {
        return;
    }
    const auto release =
        task->wasSuccessful() ? task->recommended() : std::nullopt;
    if (!task->wasSuccessful())
    {
        m_lastError = task->failReason();
    }
    if (release)
    {
        m_release = *release;
        download();
        return;
    }
    // a missing version is not fatal, the next compatible major might be
    // available
    m_majorIndex++;
    resolveNext();
}

void InstallTask::download()
{
    if (!FS::ensureFolderPathExists(runtimesRoot()))
    {
        emitFailed(tr("Could not create %1").arg(runtimesRoot()));
        return;
    }
    // inside the runtimes folder, so the final move is a cheap rename on the
    // same file system
    m_tempDir = std::make_shared<QTemporaryDir>(
        QDir(runtimesRoot()).absoluteFilePath(u".download-XXXXXX"_s));
    if (!m_tempDir->isValid())
    {
        emitFailed(tr("Could not create a temporary folder in %1: %2")
                       .arg(runtimesRoot(), m_tempDir->errorString()));
        return;
    }

    if (m_release.manifest)
    {
        setStatus(tr("Fetching file list for Java %1").arg(m_release.version));
        m_data.clear();
        auto action =
            Net::Download::makeByteArray(QUrl(m_release.url), &m_data);
        if (!m_release.sha1.isEmpty())
        {
            action->addValidator(new Net::ChecksumValidator(
                QCryptographicHash::Sha1, m_release.sha1));
        }
        NetJob::Ptr job(
            new NetJob(tr("Java manifest"), APPLICATION->network()));
        job->setStatusSubject(
            tr("Fetching file list for Java %1").arg(m_release.version));
        job->addNetAction(std::move(action));
        runJob(std::move(job), &InstallTask::downloadMojangFiles);
        return;
    }
    downloadArchive();
}

void InstallTask::downloadArchive()
{
    const QString archive = m_tempDir->filePath(u"archive"_s);
    auto action = Net::Download::makeFile(QUrl(m_release.url), archive);
    if (!m_release.sha256.isEmpty())
    {
        action->addValidator(new Net::ChecksumValidator(
            QCryptographicHash::Sha256, m_release.sha256));
    }
    else if (!m_release.sha1.isEmpty())
    {
        action->addValidator(new Net::ChecksumValidator(
            QCryptographicHash::Sha1, m_release.sha1));
    }
    NetJob::Ptr job(new NetJob(tr("Java download"), APPLICATION->network()));
    job->setStatusSubject(
        tr("Downloading %1 Java %2")
            .arg(providerName(m_provider), m_release.version));
    job->addNetAction(std::move(action));
    runJob(std::move(job), &InstallTask::extract);
}

QString InstallTask::extractArchive(
    [[maybe_unused]] std::shared_ptr<QTemporaryDir> tempdir, QString archive,
    QString files, std::shared_ptr<TransferProgress> progress)
{
    const QString error =
        ArchiveExtractor::extract(archive, files, std::move(progress));
    QFile::remove(archive);
    return error;
}

void InstallTask::extract()
{
    const QString prefix = tr("Extracting Java %1").arg(m_release.version);
    setStatus(prefix);
    setProgressFormat(QString());
    setProgress(0, 0);
    Q_EMIT details(QString());
    setAbortable(false);
    const QString archive = m_tempDir->filePath(u"archive"_s);
    const QString files = m_tempDir->filePath(u"files"_s);
    auto progress = std::make_shared<TransferProgress>();
    m_progress_reporter.start(progress, prefix);
    m_extractWatcher.setFuture(QtConcurrent::run(&InstallTask::extractArchive,
                                                 m_tempDir, archive, files,
                                                 std::move(progress)));
}

void InstallTask::extractFinished()
{
    m_progress_reporter.stop();
    setAbortable(true);
    const QString error = m_extractWatcher.result();
    if (!error.isEmpty())
    {
        emitFailed(error);
        return;
    }
    install();
}

void InstallTask::downloadMojangFiles()
{
    const auto files = parseJson(m_data).object().value("files"_L1).toObject();
    if (files.isEmpty())
    {
        emitFailed(tr("The Mojang Java manifest is empty."));
        return;
    }

    const QDir root(m_tempDir->filePath(u"files"_s));
    FS::ensureFolderPathExists(root.absolutePath());

    m_links.clear();
    m_executables.clear();

    NetJob::Ptr job(
        new NetJob(tr("Java download"), APPLICATION->network(), nullptr, 16));
    for (auto it = files.begin(); it != files.end(); ++it)
    {
        const auto resolved =
            it.key().contains(u'\\')
                ? std::nullopt
                : FS::resolvePathInside(root.absolutePath(), it.key());
        if (!resolved)
        {
            emitFailed(
                tr("The Mojang Java manifest contains an invalid path: %1")
                    .arg(it.key()));
            return;
        }
        const QString path = *resolved;
        const auto entry = it.value().toObject();
        const auto type = entry.value("type"_L1).toString();
        if (type == "directory"_L1)
        {
            FS::ensureFolderPathExists(path);
        }
        else if (type == "file"_L1)
        {
            const auto raw = entry.value("downloads"_L1)
                                 .toObject()
                                 .value("raw"_L1)
                                 .toObject();
            const auto url = raw.value("url"_L1).toString();
            if (url.isEmpty())
            {
                emitFailed(tr("The Mojang Java manifest has no download for %1")
                               .arg(it.key()));
                return;
            }
            FS::ensureFilePathExists(path);
            auto action = Net::Download::makeFile(QUrl(url), path);
            const qint64 raw_size = raw.value("size"_L1).toInteger(0);
            if (raw_size > 0)
            {
                action->setExpectedSize(raw_size);
            }
            action->addValidator(new Net::ChecksumValidator(
                QCryptographicHash::Sha1,
                QByteArray::fromHex(
                    raw.value("sha1"_L1).toString().toLatin1())));
            job->addNetAction(std::move(action));
            if (entry.value("executable"_L1).toBool())
            {
                m_executables.append(path);
            }
        }
        else if (type == "link"_L1)
        {
            const auto target = entry.value("target"_L1).toString();
            bool valid_link = !target.isEmpty() && !target.contains(u'\\') &&
                              !QDir::isAbsolutePath(target);
#ifdef Q_OS_WIN
            if (target.contains(u':'))
            {
                valid_link = false;
            }
#endif
            const QString resolved_target = QDir::cleanPath(
                QFileInfo(path).absoluteDir().absoluteFilePath(target));
            if (!valid_link ||
                !FS::isPathInside(root.absolutePath(), resolved_target))
            {
                emitFailed(
                    tr("The Mojang Java manifest contains an invalid link: %1")
                        .arg(it.key()));
                return;
            }
            m_links.append({path, target});
        }
    }

    job->setStatusSubject(
        tr("Downloading Mojang Java %1").arg(m_release.version), tr("file"),
        tr("files"));
    runJob(std::move(job), &InstallTask::finishMojangFiles);
}

void InstallTask::finishMojangFiles()
{
    install();
}

InstallTask::InstallOutcome InstallTask::installRuntimeFiles(
    std::shared_ptr<QTemporaryDir> tempdir, Provider provider, Release release,
    QString destination, QStringList executables, QList<Link> links)
{
    InstallOutcome outcome;

    const QString files_root = tempdir->filePath(u"files"_s);
    for (const auto& path : std::as_const(executables))
    {
        makeExecutable(path);
    }
    for (const auto& link : std::as_const(links))
    {
        if (!FS::isPathInside(files_root, link.path))
        {
            outcome.error =
                tr("The Mojang Java manifest contains an invalid link: %1")
                    .arg(link.path);
            return outcome;
        }
        FS::ensureFilePathExists(link.path);
        const QString link_parent =
            QFileInfo(link.path).absoluteDir().canonicalPath();
        if (link_parent.isEmpty() ||
            !FS::isPathInside(files_root, link_parent + u'/' + link.target))
        {
            outcome.error =
                tr("The Mojang Java manifest contains an invalid link: %1")
                    .arg(link.path);
            return outcome;
        }
        if (!QFile::link(link.target, link.path))
        {
            qCWarning(lcJava) << "Could not create link" << link.path << "->"
                       << link.target;
        }
    }

    // archives usually wrap everything in a single folder, use that as the
    // runtime root
    QString source = files_root;
    const auto entries = QDir(source).entryInfoList(
        QDir::AllEntries | QDir::NoDotAndDotDot | QDir::Hidden | QDir::System);
    if (entries.size() == 1 && entries[0].isDir() && !entries[0].isSymLink() &&
        !entries[0].isJunction())
    {
        source = entries[0].absoluteFilePath();
    }

    if (findJavaBinary(source).isEmpty())
    {
        outcome.error = tr("The downloaded Java %1 does not contain %2.")
                            .arg(release.version, javaBinaryName());
        return outcome;
    }

    const QDir root(destination);
    const QString folder = runtimeFolderName(
        provider, release.type, release.version, release.mojangComponent);
    const QString target = root.absoluteFilePath(folder);
    if (QFileInfo::exists(target) && !FS::deletePath(target))
    {
        outcome.error =
            tr("Could not replace %1. Is it still in use?").arg(target);
        return outcome;
    }
    if (!FS::move(source, target))
    {
        outcome.error = tr("Could not move Java into %1").arg(target);
        return outcome;
    }

    outcome.runtime.provider = provider;
    outcome.runtime.major = release.major;
    outcome.runtime.version = release.version;
    outcome.runtime.arch = hostArch();
    outcome.runtime.type = release.type;
    outcome.runtime.directory = target;
    outcome.runtime.javaPath = findJavaBinary(target);
#ifndef Q_OS_WIN
    for (const auto& entry :
         QDir(QFileInfo(outcome.runtime.javaPath).absolutePath())
             .entryInfoList(QDir::Files))
    {
        makeExecutable(entry.absoluteFilePath());
    }
#endif

    if (!writeMetadata(outcome.runtime))
    {
        outcome.error =
            tr("Could not write the metadata of Java %1.").arg(release.version);
        return outcome;
    }
    return outcome;
}

void InstallTask::install()
{
    setStatus(tr("Installing Java %1").arg(m_release.version));
    setProgressFormat(QString());
    setProgress(0, 0);
    Q_EMIT details(QString());
    setAbortable(false);
    QStringList executables;
    executables.swap(m_executables);
    QList<Link> links;
    links.swap(m_links);
    m_installWatcher.setFuture(QtConcurrent::run(
        &InstallTask::installRuntimeFiles, m_tempDir, m_provider, m_release,
        runtimesRoot(), std::move(executables), std::move(links)));
}

void InstallTask::installFinished()
{
    setAbortable(true);
    auto outcome = m_installWatcher.result();
    if (!outcome.error.isEmpty())
    {
        emitFailed(outcome.error);
        return;
    }
    m_result = std::move(outcome.runtime);
    m_tempDir.reset();
    emitSucceeded();
}

}  // namespace JavaRuntime
