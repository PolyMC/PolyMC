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

#include <QDebug>
#include <QDirIterator>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRegularExpression>
#include <QSet>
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

namespace JavaRuntime
{

namespace
{

const QString MOJANG_INDEX =
    "https://launchermeta.mojang.com/v1/products/java-runtime/"
    "2ec0cc96c44e5a76b9c8b7c39df7210883d12871/all.json";
const QString ADOPTIUM_API = "https://api.adoptium.net/v3";
const QString AZUL_API = "https://api.azul.com/metadata/v1/zulu/packages/";
// IBM no longer runs a Semeru metadata API, the GitHub releases are the source
// of truth.
const QString SEMERU_RELEASES =
    "https://api.github.com/repos/ibmruntimes/semeru%1-binaries/releases";
const QList<int> SEMERU_MAJORS = {25, 21, 17, 11, 8};

QString mojangPlatform()
{
    auto arch = hostArch();
#if defined(Q_OS_WIN)
    if (arch == "x64")
    {
        return "windows-x64";
    }
    if (arch == "x86")
    {
        return "windows-x86";
    }
    if (arch == "aarch64")
    {
        return "windows-arm64";
    }
#elif defined(Q_OS_MACOS)
    if (arch == "aarch64")
    {
        return "mac-os-arm64";
    }
    if (arch == "x64")
    {
        return "mac-os";
    }
#elif defined(Q_OS_LINUX)
    if (arch == "x64")
    {
        return "linux";
    }
    if (arch == "x86")
    {
        return "linux-i386";
    }
#endif
    return {};
}

QString vendorOs()
{
#if defined(Q_OS_WIN)
    return "windows";
#elif defined(Q_OS_MACOS)
    return "mac";
#elif defined(Q_OS_LINUX)
    return "linux";
#else
    return {};
#endif
}

QString azulOs()
{
#if defined(Q_OS_WIN)
    return "windows";
#elif defined(Q_OS_MACOS)
    return "macos";
#elif defined(Q_OS_LINUX)
    return "linux-glibc";
#else
    return {};
#endif
}

QString archiveType()
{
#ifdef Q_OS_WIN
    return "zip";
#else
    return "tar.gz";
#endif
}

bool platformSupported()
{
    return !hostArch().isEmpty() && !vendorOs().isEmpty();
}

QUrl azulUrl(std::optional<int> major)
{
    QUrl url(AZUL_API);
    QUrlQuery query;
    if (major)
    {
        query.addQueryItem("java_version", QString::number(*major));
    }
    query.addQueryItem("os", azulOs());
    query.addQueryItem("arch", hostArch());
    query.addQueryItem("archive_type", archiveType());
    query.addQueryItem("javafx_bundled", "false");
    query.addQueryItem("crac_supported", "false");
    query.addQueryItem("release_status", "ga");
    query.addQueryItem("availability_types", "CA");
    if (major)
    {
        query.addQueryItem("page_size", "40");
        query.addQueryItem("include_fields",
                           "java_package_type,build_date,sha256_hash");
    }
    else
    {
        query.addQueryItem("latest", "true");
        query.addQueryItem("page_size", "1000");
    }
    url.setQuery(query);
    return url;
}

QUrl releaseListUrl(Provider provider, int major)
{
    switch (provider)
    {
        case Provider::Mojang:
            return QUrl(MOJANG_INDEX);
        case Provider::Adoptium:
        {
            QUrl url(QString("%1/assets/feature_releases/%2/ga")
                         .arg(ADOPTIUM_API)
                         .arg(major));
            QUrlQuery query;
            query.addQueryItem("os", vendorOs());
            query.addQueryItem("architecture", hostArch());
            query.addQueryItem("jvm_impl", "hotspot");
            query.addQueryItem("page_size", "20");
            query.addQueryItem("sort_order", "DESC");
            url.setQuery(query);
            return url;
        }
        case Provider::Azul:
            return azulUrl(major);
        case Provider::Semeru:
            return QUrl(QString(SEMERU_RELEASES + "?per_page=20").arg(major));
    }
    return {};
}

// Mojang's index also lists things that are not Java runtimes, like
// minecraft-java-exe on Windows
bool isMojangRuntimeComponent(const QString& component)
{
    return component.startsWith("java-runtime-") ||
           component.startsWith("jre-");
}

// "8u202", "1.8.0_51", "17.0.15" -> major version
int majorFromVersionName(const QString& name)
{
    auto parts = name.split(QRegularExpression("[^0-9]+"), Qt::SkipEmptyParts);
    if (parts.isEmpty())
    {
        return 0;
    }
    int first = parts[0].toInt();
    if (first == 1 && parts.size() > 1)
    {
        return parts[1].toInt();
    }
    return first;
}

QJsonDocument parseJson(const QByteArray& data)
{
    QJsonParseError error;
    auto doc = QJsonDocument::fromJson(data, &error);
    if (error.error != QJsonParseError::NoError)
    {
        qWarning() << "Could not parse Java metadata:" << error.errorString();
    }
    return doc;
}

QDateTime parseDate(const QString& text)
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
        auto path = it.next();
        if (QFileInfo(path).dir().dirName() != "bin")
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
    auto platform = doc.object().value(mojangPlatform()).toObject();
    for (auto it = platform.begin(); it != platform.end(); ++it)
    {
        auto entries = it.value().toArray();
        if (entries.isEmpty() || !isMojangRuntimeComponent(it.key()))
        {
            continue;
        }
        auto entry = entries[0].toObject();
        auto version = entry.value("version").toObject();
        if (majorFromVersionName(version.value("name").toString()) != major)
        {
            continue;
        }
        auto manifest = entry.value("manifest").toObject();
        Release release;
        release.provider = Provider::Mojang;
        release.major = major;
        release.version = version.value("name").toString();
        release.name = it.key();
        release.released = parseDate(version.value("released").toString());
        release.type = "jre";
        release.url = manifest.value("url").toString();
        release.sha1 =
            QByteArray::fromHex(manifest.value("sha1").toString().toLatin1());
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
    for (auto value : doc.array())
    {
        auto obj = value.toObject();
        for (auto binaryValue : obj.value("binaries").toArray())
        {
            auto binary = binaryValue.toObject();
            auto type = binary.value("image_type").toString();
            if (type != "jre" && type != "jdk")
            {
                continue;
            }
            auto package = binary.value("package").toObject();
            Release release;
            release.provider = Provider::Adoptium;
            release.major = major;
            release.version = obj.value("version_data")
                                  .toObject()
                                  .value("openjdk_version")
                                  .toString();
            release.name = obj.value("release_name").toString();
            release.released = parseDate(binary.value("updated_at").toString());
            if (!release.released.isValid())
            {
                release.released = parseDate(obj.value("timestamp").toString());
            }
            release.type = type;
            release.url = package.value("link").toString();
            release.sha256 = QByteArray::fromHex(
                package.value("checksum").toString().toLatin1());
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
    auto suffix = "." + archiveType();
    for (auto value : doc.array())
    {
        auto obj = value.toObject();
        auto type = obj.value("java_package_type").toString();
        if (type != "jre" && type != "jdk")
        {
            continue;
        }
        QStringList version;
        for (auto part : obj.value("java_version").toArray())
        {
            version.append(QString::number(part.toInt()));
        }
        Release release;
        release.provider = Provider::Azul;
        release.major = major;
        release.version = version.join('.');
        release.name = obj.value("name").toString();
        if (release.name.endsWith(suffix))
        {
            release.name.chop(suffix.size());
        }
        release.released = parseDate(obj.value("build_date").toString());
        release.type = type;
        release.url = obj.value("download_url").toString();
        release.sha256 =
            QByteArray::fromHex(obj.value("sha256_hash").toString().toLatin1());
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
    auto suffix = "." + archiveType();
    for (auto value : doc.array())
    {
        auto obj = value.toObject();
        if (obj.value("draft").toBool() || obj.value("prerelease").toBool())
        {
            continue;
        }
        for (auto type : {QString("jre"), QString("jdk")})
        {
            auto prefix = QString("ibm-semeru-open-%1_%2_%3_")
                              .arg(type, hostArch(), vendorOs());
            for (auto assetValue : obj.value("assets").toArray())
            {
                auto asset = assetValue.toObject();
                auto name = asset.value("name").toString();
                if (!name.startsWith(prefix) || !name.endsWith(suffix))
                {
                    continue;
                }
                Release release;
                release.provider = Provider::Semeru;
                release.major = major;
                release.version = name.mid(
                    prefix.size(), name.size() - prefix.size() - suffix.size());
                release.name = obj.value("tag_name").toString();
                release.released =
                    parseDate(obj.value("published_at").toString());
                release.type = type;
                release.url = asset.value("browser_download_url").toString();
                auto digest = asset.value("digest").toString();
                if (digest.startsWith("sha256:"))
                {
                    release.sha256 =
                        QByteArray::fromHex(digest.mid(7).toLatin1());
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
    auto arch = hostArch();
#if defined(Q_OS_WIN)
    QString os = "windows";
#elif defined(Q_OS_MACOS)
    QString os = "mac-os";
#elif defined(Q_OS_LINUX)
    QString os = "linux";
#else
    QString os;
#endif
    if (os.isEmpty() || arch.isEmpty())
    {
        return {};
    }
    if (arch == "aarch64")
    {
        return os + "-arm64";
    }
    if (arch == "arm")
    {
        return os + "-arm32";
    }
    return os + "-" + arch;
}

// Java components name their versions after the major: java8, java21...
int metaMajor(const QString& version)
{
    if (!version.startsWith("java"))
    {
        return 0;
    }
    return version.mid(4).toInt();
}

QList<Release> parseMeta(const QJsonArray& runtimes, Provider provider,
                         int major)
{
    QList<Release> result;
    QSet<QString> urls;
    auto os = metaRuntimeOs();
    for (const auto& value : runtimes)
    {
        auto runtime = value.toObject();
        auto download_type = runtime.value("downloadType").toString();
        if (runtime.value("runtimeOS").toString() != os ||
            (download_type != "manifest" && download_type != "archive"))
        {
            continue;
        }

        Release release;
        release.provider = provider;
        release.major = major;
        release.name = runtime.value("name").toString();
        auto version = runtime.value("version").toObject();
        release.version = version.value("name").toString();
        if (release.version.isEmpty())
        {
            release.version = QString("%1.%2.%3")
                                  .arg(version.value("major").toInt())
                                  .arg(version.value("minor").toInt())
                                  .arg(version.value("security").toInt());
            if (version.contains("build"))
            {
                release.version +=
                    QString("+%1").arg(version.value("build").toInt());
            }
        }
        release.released = parseDate(runtime.value("releaseTime").toString());
        release.type = runtime.value("packageType").toString("jre");
        release.url = runtime.value("url").toString();
        release.manifest = download_type == "manifest";
        auto checksum = runtime.value("checksum").toObject();
        auto hash =
            QByteArray::fromHex(checksum.value("hash").toString().toLatin1());
        if (checksum.value("type").toString() == "sha256")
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
    auto index = APPLICATION->metadataIndex();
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
    auto index = APPLICATION->metadataIndex();
    auto uid = metaUid(m_provider);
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
        int major = metaMajor(version->version());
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
            url = QUrl(MOJANG_INDEX);
            break;
        case Provider::Adoptium:
            url = QUrl(ADOPTIUM_API + "/info/available_releases");
            break;
        case Provider::Azul:
            url = azulUrl(std::nullopt);
            break;
        case Provider::Semeru:
            m_majors = SEMERU_MAJORS;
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
    auto doc = parseJson(m_data);
    std::set<int> majors;

    switch (m_provider)
    {
        case Provider::Mojang:
        {
            auto platform = doc.object().value(mojangPlatform()).toObject();
            for (auto it = platform.begin(); it != platform.end(); ++it)
            {
                auto entries = it.value().toArray();
                if (!entries.isEmpty() && isMojangRuntimeComponent(it.key()))
                {
                    majors.insert(majorFromVersionName(entries[0]
                                                           .toObject()
                                                           .value("version")
                                                           .toObject()
                                                           .value("name")
                                                           .toString()));
                }
            }
            break;
        }
        case Provider::Adoptium:
            for (auto value :
                 doc.object().value("available_releases").toArray())
            {
                majors.insert(value.toInt());
            }
            break;
        case Provider::Azul:
            for (auto value : doc.array())
            {
                auto version = value.toObject().value("java_version").toArray();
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
    auto index = APPLICATION->metadataIndex();
    auto uid = metaUid(m_provider);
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
    auto uid = metaUid(m_provider);
    auto list = APPLICATION->metadataIndex()->get(uid);
    if (!list->isLoaded())
    {
        emitFailed(
            tr("Could not load the Java versions from the metadata server."));
        return;
    }
    // The metadata server is the source for this provider now, so a major it
    // doesn't list has no builds
    auto id = QString("java%1").arg(m_major);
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
        metaUid(m_provider), QString("java%1").arg(m_major));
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
    auto doc = parseJson(m_data);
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
    for (bool snapshots : {false, true})
    {
        for (auto type : {QString("jre"), QString("jdk")})
        {
            for (auto& release : m_releases)
            {
                if (release.type == type &&
                    release.mojangComponent.endsWith("-snapshot") == snapshots)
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
        for (int major : m_majors)
        {
            majors.append(QString::number(major));
        }
        auto message = tr("%1 does not provide Java %2 for this platform.")
                           .arg(providerName(m_provider), majors.join(", "));
        if (!m_lastError.isEmpty())
        {
            message += "\n" + tr("Last error: %1").arg(m_lastError);
        }
        emitFailed(message);
        return;
    }

    int major = m_majors[m_majorIndex];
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
    auto release = task->wasSuccessful() ? task->recommended() : std::nullopt;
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
        QDir(runtimesRoot()).absoluteFilePath(".download-XXXXXX"));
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
        auto dl =
            Net::Download::makeByteArray(QUrl(m_release.url), &m_data);
        if (!m_release.sha1.isEmpty())
        {
            dl->addValidator(new Net::ChecksumValidator(
                QCryptographicHash::Sha1, m_release.sha1));
        }
        NetJob::Ptr job(
            new NetJob(tr("Java manifest"), APPLICATION->network()));
        job->setStatusSubject(
            tr("Fetching file list for Java %1").arg(m_release.version));
        job->addNetAction(std::move(dl));
        runJob(std::move(job), &InstallTask::downloadMojangFiles);
        return;
    }
    downloadArchive();
}

void InstallTask::downloadArchive()
{
    auto archive = m_tempDir->filePath("archive");
    auto dl = Net::Download::makeFile(QUrl(m_release.url), archive);
    if (!m_release.sha256.isEmpty())
    {
        dl->addValidator(new Net::ChecksumValidator(QCryptographicHash::Sha256,
                                                    m_release.sha256));
    }
    else if (!m_release.sha1.isEmpty())
    {
        dl->addValidator(new Net::ChecksumValidator(QCryptographicHash::Sha1,
                                                    m_release.sha1));
    }
    NetJob::Ptr job(new NetJob(tr("Java download"), APPLICATION->network()));
    job->setStatusSubject(
        tr("Downloading %1 Java %2")
            .arg(providerName(m_provider), m_release.version));
    job->addNetAction(std::move(dl));
    runJob(std::move(job), &InstallTask::extract);
}

QString InstallTask::extractArchive(std::shared_ptr<QTemporaryDir> tempDir,
                                    QString archive, QString files,
                                    std::shared_ptr<TransferProgress> progress)
{
    Q_UNUSED(tempDir);
    auto error = ArchiveExtractor::extract(archive, files, std::move(progress));
    QFile::remove(archive);
    return error;
}

void InstallTask::extract()
{
    const QString prefix = tr("Extracting Java %1").arg(m_release.version);
    setStatus(prefix);
    setProgressFormat(QString());
    setProgress(0, 0);
    emit details(QString());
    setAbortable(false);
    auto archive = m_tempDir->filePath("archive");
    auto files = m_tempDir->filePath("files");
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
    auto error = m_extractWatcher.result();
    if (!error.isEmpty())
    {
        emitFailed(error);
        return;
    }
    install();
}

void InstallTask::downloadMojangFiles()
{
    auto files = parseJson(m_data).object().value("files").toObject();
    if (files.isEmpty())
    {
        emitFailed(tr("The Mojang Java manifest is empty."));
        return;
    }

    QDir root(m_tempDir->filePath("files"));
    FS::ensureFolderPathExists(root.absolutePath());

    m_links.clear();
    m_executables.clear();

    NetJob::Ptr job(
        new NetJob(tr("Java download"), APPLICATION->network(), nullptr, 16));
    for (auto it = files.begin(); it != files.end(); ++it)
    {
        const auto resolved =
            it.key().contains('\\')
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
        auto entry = it.value().toObject();
        auto type = entry.value("type").toString();
        if (type == "directory")
        {
            FS::ensureFolderPathExists(path);
        }
        else if (type == "file")
        {
            auto raw =
                entry.value("downloads").toObject().value("raw").toObject();
            auto url = raw.value("url").toString();
            if (url.isEmpty())
            {
                emitFailed(tr("The Mojang Java manifest has no download for %1")
                               .arg(it.key()));
                return;
            }
            FS::ensureFilePathExists(path);
            auto dl = Net::Download::makeFile(QUrl(url), path);
            const qint64 raw_size = raw.value("size").toInteger(0);
            if (raw_size > 0)
            {
                dl->setExpectedSize(raw_size);
            }
            dl->addValidator(new Net::ChecksumValidator(
                QCryptographicHash::Sha1,
                QByteArray::fromHex(raw.value("sha1").toString().toLatin1())));
            job->addNetAction(std::move(dl));
            if (entry.value("executable").toBool())
            {
                m_executables.append(path);
            }
        }
        else if (type == "link")
        {
            auto target = entry.value("target").toString();
            bool valid_link = !target.isEmpty() && !target.contains('\\') &&
                              !QDir::isAbsolutePath(target);
#ifdef Q_OS_WIN
            if (target.contains(':'))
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
    std::shared_ptr<QTemporaryDir> tempDir, Provider provider, Release release,
    QString targetRoot, QStringList executables, QList<Link> links)
{
    InstallOutcome outcome;

    const QString filesRoot = tempDir->filePath("files");
    for (const auto& path : std::as_const(executables))
    {
        makeExecutable(path);
    }
    for (const auto& link : std::as_const(links))
    {
        if (!FS::isPathInside(filesRoot, link.path))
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
            !FS::isPathInside(filesRoot, link_parent + '/' + link.target))
        {
            outcome.error =
                tr("The Mojang Java manifest contains an invalid link: %1")
                    .arg(link.path);
            return outcome;
        }
        if (!QFile::link(link.target, link.path))
        {
            qWarning() << "Could not create link" << link.path << "->"
                       << link.target;
        }
    }

    // archives usually wrap everything in a single folder, use that as the
    // runtime root
    QString source = filesRoot;
    auto entries = QDir(source).entryInfoList(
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

    QDir root(targetRoot);
    auto folder = runtimeFolderName(provider, release.type, release.version,
                                    release.mojangComponent);
    auto target = root.absoluteFilePath(folder);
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
    emit details(QString());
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
