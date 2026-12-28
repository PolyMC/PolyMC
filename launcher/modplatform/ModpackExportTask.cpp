// SPDX-License-Identifier: GPL-3.0-only

#include "ModpackExportTask.h"

#include "ArchiveReader.h"
#include "FileSystem.h"
#include "Json.h"
#include "Logging.h"
#include "MMCZip.h"
#include "minecraft/MinecraftInstance.h"
#include "SeparatorPrefixTree.h"
#include "modplatform/flame/FlameAPI.h"
#include "modplatform/helpers/DownloadRecord.h"
#include "modplatform/helpers/HashUtils.h"
#include "modplatform/modrinth/ModrinthAPI.h"
#include "modplatform/modrinth/ModrinthPackManifest.h"

#include <QDebug>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSet>
#include <QtConcurrentMap>
#include <QtConcurrentRun>

#include <functional>
#include <utility>

using namespace Qt::StringLiterals;

namespace ModpackExport
{

namespace
{

const QString disabledSuffix = QStringLiteral(".disabled");

bool isDisabled(const QString& path)
{
    return path.endsWith(disabledSuffix);
}

QString enabledPath(const QString& path)
{
    return isDisabled(path) ? path.chopped(disabledSuffix.size()) : path;
}

// Whether the launcher disabled this mod or pack. Other files can have the same
// suffix for their own reasons.
bool isDisabledContent(const QString& path)
{
    static const QSet<QString> folders{u"mods"_s, u"coremods"_s, u"resourcepacks"_s,
                                       u"texturepacks"_s, u"shaderpacks"_s};
    return isDisabled(path) && folders.contains(path.section(u'/', 0, 0));
}

// The launcher's own mod metadata, which is generated again on import
bool isLauncherMetadata(const QString& path)
{
    return path.section(u'/', 1, 1) == ".index"_L1;
}

QByteArray createModrinthIndex(const Options& options,
                               const QList<LocalFile>& files,
                               const RemoteFiles& remote)
{
    QJsonArray files_arr;
    for (const auto& file : files)
    {
        auto it = remote.constFind(file.hash);
        if (it == remote.constEnd())
        {
            continue;
        }

        const QString support = isDisabled(file.path) ? u"optional"_s : u"required"_s;
        files_arr.append(QJsonObject{
            {u"path"_s, enabledPath(file.path)},
            {u"hashes"_s, QJsonObject{{u"sha1"_s, it->sha1}, {u"sha512"_s, it->sha512}}},
            {u"env"_s,
             QJsonObject{
                 {u"client"_s, support},
                 {u"server"_s, it->serverSupported ? support : u"unsupported"_s}}},
            {u"downloads"_s, QJsonArray{it->url}},
            {u"fileSize"_s, it->size}});
    }

    QJsonObject dependencies{{u"minecraft"_s, options.minecraftVersion}};
    const std::pair<QString, QString> loaders[] = {
        {u"forge"_s, options.forgeVersion},
        {u"neoforge"_s, options.neoforgeVersion},
        {u"fabric-loader"_s, options.fabricVersion},
        {u"quilt-loader"_s, options.quiltVersion}};
    for (const auto& [id, version] : loaders)
    {
        if (!version.isEmpty())
        {
            dependencies[id] = version;
        }
    }

    QJsonObject index{
        {u"formatVersion"_s, 1},           {u"game"_s, u"minecraft"_s},
        {u"versionId"_s, options.version}, {u"name"_s, options.name},
        {u"files"_s, files_arr},           {u"dependencies"_s, dependencies}};
    if (!options.summary.isEmpty())
    {
        index["summary"_L1] = options.summary;
    }
    return QJsonDocument(index).toJson();
}

QByteArray createFlameManifest(const Options& options,
                               const QList<LocalFile>& files,
                               const RemoteFiles& remote)
{
    QJsonArray files_arr;
    for (const auto& file : files)
    {
        auto it = remote.constFind(file.hash);
        if (it == remote.constEnd())
        {
            continue;
        }
        files_arr.append(QJsonObject{{u"projectID"_s, it->flameProjectId},
                                     {u"fileID"_s, it->flameFileId},
                                     {u"required"_s, !isDisabled(file.path)}});
    }

    // CurseForge has the Minecraft version in the IDs of NeoForge for 1.20.1,
    // but not in later ones
    const QString neoforge_prefix =
        options.minecraftVersion == "1.20.1"_L1 ? u"neoforge-1.20.1-"_s : u"neoforge-"_s;
    const std::pair<QString, QString> loaders[] = {
        {u"forge-"_s, options.forgeVersion},
        {neoforge_prefix, options.neoforgeVersion},
        {u"fabric-"_s, options.fabricVersion},
        {u"quilt-"_s, options.quiltVersion}};
    QJsonArray loaders_arr;
    for (const auto& [prefix, version] : loaders)
    {
        if (!version.isEmpty())
        {
            loaders_arr.append(QJsonObject{{u"id"_s, QString(prefix + version)},
                                           {u"primary"_s, loaders_arr.isEmpty()}});
        }
    }

    const QJsonObject manifest{
        {u"minecraft"_s, QJsonObject{{u"version"_s, options.minecraftVersion},
                                  {u"modLoaders"_s, loaders_arr}}},
        {u"manifestType"_s, u"minecraftModpack"_s},
        {u"manifestVersion"_s, 1},
        {u"name"_s, options.name},
        {u"version"_s, options.version},
        {u"author"_s, options.author},
        {u"files"_s, files_arr},
        {u"overrides"_s, u"overrides"_s}};
    return QJsonDocument(manifest).toJson();
}

bool writeZip(const QString& zip_path, const QString& manifest_name,
              const QByteArray& manifest, const QList<LocalFile>& overrides,
              const std::atomic_bool& aborted)
{
    Archive::ZipWriter zip;
    if (!zip.open(zip_path) || !zip.addData(manifest_name, manifest))
    {
        qCCritical(lcModPlatform) << "Failed to create" << zip_path;
        return false;
    }

    for (const auto& file : overrides)
    {
        if (aborted)
        {
            return false;
        }
        if (!zip.addDiskFile(QFileInfo(file.absolutePath),
                             u"overrides/"_s + file.path))
        {
            qCCritical(lcModPlatform) << "Failed to add" << file.absolutePath
                                      << "to the modpack";
            return false;
        }
    }

    return zip.close();
}

// Hashes the files that can be linked to
struct FileHasher
{
    const Options& options;
    const std::atomic_bool& aborted;
    // By SHA-512
    const QHash<QString, QString>& recorded_urls;

    void operator()(LocalFile& file) const
    {
        if (aborted || !canLink(options.format, file.path))
        {
            return;
        }
        if (options.format == Format::CurseForge)
        {
            file.hash = Hashing::FlameHasher(file.absolutePath).computeHash();
            return;
        }

        file.hash = Hashing::ModrinthHasher(file.absolutePath).computeHash();
        QFile device(file.absolutePath);
        if (recorded_urls.contains(file.hash) && device.open(QFile::ReadOnly))
        {
            file.recordedUrl = recorded_urls.value(file.hash);
            file.sha1 = ModPlatform::ProviderCapabilities::hash(
                ModPlatform::Provider::MODRINTH, &device, u"sha1"_s);
        }
    }
};

}  // namespace

QStringList defaultBlockedPaths()
{
    return {u".cache"_s,
            u".fabric"_s,
            u".mixin.out"_s,
            u"Distant_Horizons_server_data"_s,
            u"TCNodeTracker"_s,
            u"XaeroWaypoints"_s,
            u"XaeroWorldMap"_s,
            u"backups"_s,
            u"command_history.txt"_s,
            u"crash-reports"_s,
            u"downloads"_s,
            u"journeymap"_s,
            u"logs"_s,
            u"realms_persistence.json"_s,
            u"replay_recordings"_s,
            u"saves"_s,
            u"schematics"_s,
            u"screenshots"_s,
            u"server-resource-packs"_s,
            u"servers.dat"_s,
            u"servers.dat_old"_s,
            u"simplebackups"_s,
            u"usercache.json"_s,
            u"usernamecache.json"_s,
            u"visualprospecting"_s,
            u"xaero"_s};
}

QStringList defaultBlockedPaths(const MinecraftInstance& instance,
                                const QStringList& included_worlds)
{
    const auto game_folder =
        QDir(instance.instanceRoot()).relativeFilePath(instance.gameRoot());
    QStringList blocked;
    for (const auto& path : defaultBlockedPaths())
    {
        if (path != "saves"_L1 || included_worlds.isEmpty())
        {
            blocked.append(FS::pathCombine(game_folder, path));
            continue;
        }
        // Block everything else in the folder instead
        const auto saves = QDir(FS::pathCombine(instance.gameRoot(), path))
                               .entryList(QDir::AllEntries | QDir::Hidden |
                                          QDir::System | QDir::NoDotAndDotDot);
        for (const auto& name : saves)
        {
            if (!included_worlds.contains(name))
            {
                blocked.append(FS::pathCombine(game_folder, path, name));
            }
        }
    }
    return blocked;
}

bool canLink(Format format, const QString& path)
{
    const auto folder = path.section(u'/', 0, 0);
    const bool is_mod = enabledPath(path).endsWith(".jar"_L1);
    const bool is_pack = enabledPath(path).endsWith(".zip"_L1);

    switch (format)
    {
        case Format::Modrinth:
            return (folder == "mods"_L1 && (is_mod || is_pack)) ||
                   ((folder == "resourcepacks"_L1 || folder == "shaderpacks"_L1) &&
                    is_pack);
        case Format::CurseForge:
            // The manifest has no paths. Launchers put mods and resource packs
            // right into their folders, and not all of them know shader packs.
            return path.count(u'/') == 1 &&
                   ((folder == "mods"_L1 && is_mod) ||
                    (folder == "resourcepacks"_L1 && is_pack));
    }
    return false;
}

QList<LocalFile> collectFiles(const Options& options,
                              const std::atomic_bool& aborted)
{
    QFileInfoList all_files;
    // An instance that was never launched may not have a game folder yet
    if (QFileInfo::exists(options.gameRoot))
    {
        MMCZip::collectFileListRecursively(options.gameRoot, QString(),
                                           &all_files);
    }

    const SeparatorPrefixTree<'/'> blocked(options.blockedPaths);
    const QDir instance_dir(options.instanceRoot);
    const QDir game_dir(options.gameRoot);
    const auto output_path = QFileInfo(options.outputPath).absoluteFilePath();

    QList<LocalFile> files;
    for (const auto& info : std::as_const(all_files))
    {
        const auto absolute_path = info.absoluteFilePath();
        const auto path = game_dir.relativeFilePath(absolute_path);
        // The pack may be replacing an older one saved in the game folder
        if (absolute_path == output_path || isLauncherMetadata(path) ||
            (!options.includeDisabled && isDisabledContent(path)) ||
            blocked.covers(instance_dir.relativeFilePath(absolute_path)))
        {
            continue;
        }
        LocalFile file;
        file.absolutePath = absolute_path;
        file.path = path;
        file.size = info.size();
        files.append(file);
    }

    // By hash, the user may have renamed or replaced the files
    QHash<QString, QString> recorded_urls;
    if (options.format == Format::Modrinth)
    {
        const auto record = DownloadRecord::load(options.instanceRoot);
        for (const auto& file : record.files)
        {
            if (!file.sha512.isEmpty() &&
                Modrinth::validateDownloadUrl(QUrl(file.url)))
            {
                recorded_urls.insert(file.sha512, file.url);
            }
        }
    }

    QtConcurrent::blockingMap(files,
                              FileHasher{options, aborted, recorded_urls});
    return files;
}

Result<RemoteFiles> parseModrinthVersions(const QByteArray& response)
{
    RemoteFiles remote;
    const auto doc = Json::requireDocument(response, u"Modrinth"_s);
    if (!doc)
    {
        return Unexpected(doc.error());
    }
    const auto versions_res = Json::requireObject(doc.value(), u"Modrinth"_s);
    if (!versions_res)
    {
        return Unexpected(versions_res.error());
    }
    const auto& versions = versions_res.value();
    for (auto it = versions.begin(); it != versions.end(); ++it)
    {
        const auto version = it->toObject();
        // A version can have more files than the one we asked for
        const auto version_files = version["files"_L1].toArray();
        for (const auto& value : version_files)
        {
            const auto obj = value.toObject();
            const auto hashes = obj["hashes"_L1].toObject();

            RemoteFile file;
            file.projectId = version["project_id"_L1].toString();
            file.sha1 = hashes["sha1"_L1].toString();
            file.sha512 = hashes["sha512"_L1].toString();
            file.url = obj["url"_L1].toString();
            file.size = obj["size"_L1].toInteger();
            if (file.sha512 == it.key() && !file.sha1.isEmpty() &&
                Modrinth::isModrinthCdnUrl(QUrl(file.url)))
            {
                remote.insert(it.key(), file);
                break;
            }
        }
    }
    return remote;
}

Result<> parseModrinthProjects(const QByteArray& response, RemoteFiles& remote)
{
    QSet<QString> client_only;
    QHash<QString, QString> titles;
    const auto doc = Json::requireDocument(response, u"Modrinth"_s);
    if (!doc)
    {
        return Unexpected(doc.error());
    }
    const auto projects = Json::requireArray(doc.value(), u"Modrinth"_s);
    if (!projects)
    {
        return Unexpected(projects.error());
    }
    for (const auto& value : projects.value())
    {
        const auto project = value.toObject();
        titles.insert(project["id"_L1].toString(), project["title"_L1].toString());
        if (project["server_side"_L1].toString() == "unsupported"_L1)
        {
            client_only.insert(project["id"_L1].toString());
        }
    }

    for (auto& file : remote)
    {
        file.serverSupported = !client_only.contains(file.projectId);
        file.title = titles.value(file.projectId);
    }
    return {};
}

void addRecordedFiles(const QList<LocalFile>& files, RemoteFiles& remote)
{
    for (const auto& local : files)
    {
        if (local.recordedUrl.isEmpty() || local.sha1.isEmpty() ||
            remote.contains(local.hash))
        {
            continue;
        }
        RemoteFile file;
        file.sha1 = local.sha1;
        file.sha512 = local.hash;
        file.url = local.recordedUrl;
        file.title = QUrl(local.recordedUrl).host();
        file.size = local.size;
        remote.insert(local.hash, file);
    }
}

Result<RemoteFiles> parseFingerprintMatches(const QByteArray& response)
{
    RemoteFiles remote;
    const auto doc = Json::requireDocument(response, u"CurseForge"_s);
    if (!doc)
    {
        return Unexpected(doc.error());
    }
    const auto root = Json::requireObject(doc.value(), u"CurseForge"_s);
    if (!root)
    {
        return Unexpected(root.error());
    }
    const auto data = Json::requireObject(root.value(), "data");
    if (!data)
    {
        return Unexpected(data.error());
    }
    const auto matches = Json::requireArray(data.value(), "exactMatches");
    if (!matches)
    {
        return Unexpected(matches.error());
    }
    for (const auto& value : matches.value())
    {
        const auto obj = value.toObject()["file"_L1].toObject();

        RemoteFile file;
        file.flameProjectId = obj["modId"_L1].toInteger();
        file.flameFileId = obj["id"_L1].toInteger();
        file.fileName = obj["fileName"_L1].toString();
        file.title = obj["displayName"_L1].toString();
        if (file.flameProjectId == 0 || file.flameFileId == 0 ||
            !obj["isAvailable"_L1].toBool(true))
        {
            continue;
        }
        remote.insert(QString::number(obj["fileFingerprint"_L1].toInteger()),
                      file);
    }
    return remote;
}

QByteArray createManifest(const Options& options, const QList<LocalFile>& files,
                          const RemoteFiles& remote)
{
    return options.format == Format::Modrinth
               ? createModrinthIndex(options, files, remote)
               : createFlameManifest(options, files, remote);
}

QList<LocalFile> overrides(const QList<LocalFile>& files,
                           const RemoteFiles& remote)
{
    QList<LocalFile> result;
    for (const auto& file : files)
    {
        if (!remote.contains(file.hash))
        {
            result.append(file);
        }
    }
    return result;
}

QList<ReviewEntry> reviewEntries(const QList<LocalFile>& files,
                                 const RemoteFiles& remote)
{
    QList<ReviewEntry> entries;
    for (const auto& file : files)
    {
        if (file.hash.isEmpty())
        {
            continue;
        }

        ReviewEntry entry;
        entry.path = enabledPath(file.path);
        entry.disabled = isDisabled(file.path);
        entry.size = file.size;
        auto it = remote.constFind(file.hash);
        if (it != remote.constEnd())
        {
            entry.source = ReviewEntry::Source::Platform;
            entry.title = it->title;
            if (it->flameProjectId != 0)
            {
                entry.pageUrl =
                    u"https://www.curseforge.com/projects/%1"_s
                        .arg(it->flameProjectId);
            }
            else if (!it->projectId.isEmpty())
            {
                entry.pageUrl = u"https://modrinth.com/project/"_s + it->projectId;
            }
            else
            {
                // Only the recorded files have no project
                entry.source = ReviewEntry::Source::Recorded;
                entry.pageUrl = it->url;
            }
        }
        entries.append(entry);
    }
    return entries;
}

bool writePack(const Options& options, const QByteArray& manifest,
               const QList<LocalFile>& overrides,
               const std::atomic_bool& aborted)
{
    const QString manifest_name = options.format == Format::Modrinth
                                      ? u"modrinth.index.json"_s
                                      : u"manifest.json"_s;
    // Don't lose the previous export if this one fails
    const QString part_path = options.outputPath + u".part"_s;
    if (!writeZip(part_path, manifest_name, manifest, overrides, aborted) ||
        aborted)
    {
        QFile::remove(part_path);
        return false;
    }

    if (QFile::exists(options.outputPath) && !QFile::remove(options.outputPath))
    {
        qCCritical(lcModPlatform) << "Failed to replace" << options.outputPath;
        QFile::remove(part_path);
        return false;
    }
    if (!QFile::rename(part_path, options.outputPath))
    {
        qCCritical(lcModPlatform) << "Failed to rename" << part_path;
        QFile::remove(part_path);
        return false;
    }
    return true;
}

}  // namespace ModpackExport

using ModpackExport::Format;

ModpackExportTask::ModpackExportTask(ModpackExport::Options options,
                                     QObject* parent)
    : Task(parent), m_options(std::move(options))
{
    setAbortable(true);
    connect(&m_collect_watcher, &QFutureWatcherBase::finished, this,
            &ModpackExportTask::onFilesCollected);
    connect(&m_write_watcher, &QFutureWatcherBase::finished, this,
            &ModpackExportTask::onPackWritten);
}

ModpackExportTask::~ModpackExportTask()
{
    m_aborted = true;
    // The workers use our members
    m_collect_watcher.waitForFinished();
    m_write_watcher.waitForFinished();
}

bool ModpackExportTask::abort()
{
    if (!isRunning())
    {
        return true;
    }
    // Each step checks this when it finishes
    m_aborted = true;
    setStatus(tr("Aborting..."));
    if (m_net_job)
    {
        m_net_job->abort();
    }
    return true;
}

void ModpackExportTask::executeTask()
{
    if (m_options.minecraftVersion.isEmpty())
    {
        emitFailed(tr("The instance has no Minecraft version."));
        return;
    }

    setStatus(tr("Reading the files of the instance..."));
    setProgress(0, 0);
    m_collect_watcher.setFuture(QtConcurrent::run(
        &ModpackExport::collectFiles, std::cref(m_options),
        std::cref(m_aborted)));
}

void ModpackExportTask::onFilesCollected()
{
    if (m_aborted)
    {
        emitAborted();
        return;
    }
    m_files = m_collect_watcher.result();

    QSet<QString> hashes;
    for (const auto& file : std::as_const(m_files))
    {
        if (!file.hash.isEmpty())
        {
            hashes.insert(file.hash);
        }
    }
    if (hashes.isEmpty())
    {
        writePack();
        return;
    }

    if (m_options.format == Format::Modrinth)
    {
        setStatus(tr("Looking up files on Modrinth..."));
        m_net_job = ModrinthAPI().currentVersions(hashes.values(), u"sha512"_s,
                                                  &m_response);
    }
    else
    {
        setStatus(tr("Looking up files on CurseForge..."));
        QList<uint> fingerprints;
        for (const auto& hash : std::as_const(hashes))
        {
            fingerprints.append(hash.toUInt());
        }
        m_net_job = FlameAPI().matchFingerprints(fingerprints, &m_response);
    }
    connect(m_net_job.get(), &Task::finished, this,
            &ModpackExportTask::onLookupFinished);
    m_net_job->start();
}

void ModpackExportTask::onLookupFinished()
{
    auto job = std::move(m_net_job);
    if (m_aborted)
    {
        emitAborted();
        return;
    }

    // Don't go on without the lookup, the pack would contain every mod then
    const QString platform =
        m_options.format == Format::Modrinth ? u"Modrinth"_s : u"CurseForge"_s;
    if (!job->wasSuccessful())
    {
        emitFailed(tr("Couldn't look up the files on %1:\n%2")
                       .arg(platform, job->failReason()));
        return;
    }
    auto remote = m_options.format == Format::Modrinth
                      ? ModpackExport::parseModrinthVersions(m_response)
                      : ModpackExport::parseFingerprintMatches(m_response);
    if (!remote)
    {
        emitFailed(tr("Couldn't understand the response from %1:\n%2")
                       .arg(platform, remote.error()));
        return;
    }
    m_remote = std::move(remote).value();

    if (m_options.format != Format::Modrinth || m_remote.isEmpty())
    {
        writePack();
        return;
    }

    // Only the projects know if servers need the files
    QSet<QString> projects;
    for (const auto& file : std::as_const(m_remote))
    {
        projects.insert(file.projectId);
    }
    m_response.clear();
    m_net_job = ModrinthAPI().getProjects(projects.values(), &m_response);
    connect(m_net_job.get(), &Task::finished, this,
            &ModpackExportTask::onProjectsFinished);
    m_net_job->start();
}

void ModpackExportTask::onProjectsFinished()
{
    auto job = std::move(m_net_job);
    if (m_aborted)
    {
        emitAborted();
        return;
    }

    // The pack still works without this, servers just download more
    if (job->wasSuccessful())
    {
        const auto parsed =
            ModpackExport::parseModrinthProjects(m_response, m_remote);
        if (!parsed)
        {
            qCWarning(lcModPlatform)
                << "Couldn't read the projects of the modpack's files:"
                << parsed.error();
        }
    }
    else
    {
        qCWarning(lcModPlatform) << "Couldn't look up the projects of the modpack's files:"
                   << job->failReason();
    }
    writePack();
}

void ModpackExportTask::writePack()
{
    if (m_options.format == Format::CurseForge)
    {
        // Importers choose the folder by the name of the file on CurseForge
        for (const auto& file : std::as_const(m_files))
        {
            auto it = m_remote.constFind(file.hash);
            if (it != m_remote.constEnd() &&
                it->fileName.endsWith(".zip"_L1) !=
                    ModpackExport::enabledPath(file.path).endsWith(".zip"_L1))
            {
                m_remote.erase(it);
            }
        }
    }
    else
    {
        ModpackExport::addRecordedFiles(m_files, m_remote);
    }

    const auto overrides = ModpackExport::overrides(m_files, m_remote);
    const auto entries = ModpackExport::reviewEntries(m_files, m_remote);
    if (m_review && !entries.isEmpty() && !m_review(m_options.format, entries, m_review_parent))
    {
        emitAborted();
        return;
    }
    const auto manifest =
        ModpackExport::createManifest(m_options, m_files, m_remote);

    setStatus(tr("Writing the modpack..."));
    m_write_watcher.setFuture(QtConcurrent::run(
        &ModpackExport::writePack, std::cref(m_options), manifest, overrides,
        std::cref(m_aborted)));
}

void ModpackExportTask::onPackWritten()
{
    if (m_write_watcher.result())
    {
        emitSucceeded();
    }
    else if (m_aborted)
    {
        emitAborted();
    }
    else
    {
        emitFailed(tr("Unable to write the modpack."));
    }
}

#include "moc_ModpackExportTask.cpp"
