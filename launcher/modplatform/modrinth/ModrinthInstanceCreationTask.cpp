#include "ModrinthInstanceCreationTask.h"
#include "Logging.h"

#include "Application.h"
#include "FileSystem.h"
#include "InstanceList.h"
#include "Json.h"
#include "Result.h"

#include "minecraft/AssetsUtils.h"
#include "minecraft/MinecraftInstance.h"
#include "minecraft/PackProfile.h"
#include "minecraft/mod/Resource.h"

#include "modplatform/helpers/ModpackMetadata.h"
#include "modplatform/helpers/OverrideUtils.h"

#include "net/ChecksumValidator.h"
#include "net/NetAction.h"

#include "settings/SettingsObject.h"

#include "ui/dialogs/CustomMessageBox.h"
#include "ui/dialogs/UntrustedModsDialog.h"

#include <QAbstractButton>
#include <QCheckBox>
#include <QCryptographicHash>
#include <QDebug>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonObject>
#include <QJsonValue>
#include <QMessageBox>
#include <QPushButton>
#include <QUrl>

#include <memory>
#include <optional>
#include <utility>

using namespace Qt::StringLiterals;

namespace
{

class FallbackNetJob : public NetJob
{
public:
    using NetJob::NetJob;

    void addFallbackAction(NetAction::Ptr action)
    {
        addRunningAction(std::move(action));
    }
};

bool isSourceHostUrl(const QUrl& url, const QStringList& hosts)
{
    const auto host = url.host().toLower();
    if (!url.isValid() || !hosts.contains(host))
    {
        return false;
    }

    // Like the source itself, HTTP is only fine on this machine or network
    const auto scheme = url.scheme().toLower();
    return scheme == "https"_L1 ||
           (scheme == "http"_L1 && AssetsUtils::isLocalMetadataHost(host));
}

bool isAllowedPackDownloadUrl(const QUrl& url, const QStringList& hosts)
{
    return Modrinth::validateDownloadUrl(url) || isSourceHostUrl(url, hosts);
}

Result<QJsonObject> loadModrinthIndexRoot(const QString& path)
{
    PTRY_VAR(const auto doc, Json::requireDocument(path));
    PTRY_VAR(auto obj, Json::requireObject(doc, u"modrinth.index.json"_s));
    PTRY_VAR(const auto format_version,
             Json::requireInteger(obj, "formatVersion",
                                  u"modrinth.index.json"_s));
    if (format_version != 1)
    {
        return Unexpected(u"Unknown format version: %1"_s.arg(format_version));
    }

    PTRY_VAR(const auto game,
             Json::requireString(obj, "game", u"modrinth.index.json"_s));
    if (game != "minecraft"_L1)
    {
        return Unexpected(u"Unknown game: "_s + game);
    }

    return obj;
}

Result<> appendManifestFileEntry(const QJsonValue& value,
                                 const QStringList& hosts, QWidget* parent,
                                 bool prompt, bool& hadoptional,
                                 bool checkdownloads,
                                 std::vector<Modrinth::File>& out)
{
    PTRY_VAR(const auto mod_info,
             Json::requireObject(value, u"modrinth.index.json"_s));

    Modrinth::File file;
    PTRY_VAR(const auto raw_path, Json::requireString(mod_info, "path"));
    file.path = FS::cleanRelativePath(raw_path);
    file.fileSize = Json::ensureInteger64(mod_info, "fileSize", 0);

    if (file.path.isEmpty())
    {
        qCDebug(lcModPlatform)
            << "Skipped file that tries to place itself in an "
               "absolute location or in a parent directory.";
        return {};
    }

    const auto env = Json::ensureObject(mod_info, "env");
    // 'env' field is optional; only skip if explicitly marked unsupported on
    // the client.
    if (!env.isEmpty())
    {
        const QString support =
            Json::ensureString(env, "client", u"required"_s);
        if (support == "unsupported"_L1)
        {
            return {};
        }
        else if (support == "optional"_L1)
        {
            // TODO: Make a review dialog for choosing which ones
            // the user wants!
            if (!hadoptional && prompt)
            {
                hadoptional = true;
                auto* info = CustomMessageBox::selectable(
                    parent, ModrinthCreationTask::tr("Optional mod detected!"),
                    ModrinthCreationTask::tr(
                        "One or more mods from this modpack are "
                        "optional. They will be downloaded, but "
                        "disabled by default!"),
                    QMessageBox::Information);
                info->exec();
            }

            if (file.path.endsWith(".jar"_L1))
            {
                file.path = Resource::withDisabledSuffix(std::move(file.path));
            }
        }
    }

    PTRY_VAR(const QJsonObject hashes, Json::requireObject(mod_info, "hashes"));
    QString hash = Json::ensureString(hashes, "sha1");
    QCryptographicHash::Algorithm hash_algorithm = QCryptographicHash::Sha1;
    if (hash.isEmpty())
    {
        hash = Json::ensureString(hashes, "sha512");
        hash_algorithm = QCryptographicHash::Sha512;
        if (hash.isEmpty())
        {
            hash = Json::ensureString(hashes, "sha256");
            hash_algorithm = QCryptographicHash::Sha256;
            if (hash.isEmpty())
            {
                return Unexpected(u"No hash found for: "_s + file.path);
            }
        }
    }
    file.hash = QByteArray::fromHex(hash.toLatin1());
    file.hashAlgorithm = hash_algorithm;

    if (!checkdownloads)
    {
        out.push_back(std::move(file));
        return {};
    }

    // Use QUrl's default TolerantMode because Modrinth CDN URLs can contain
    // unescaped spaces.

    const auto downloads = Json::ensureArray(mod_info, "downloads");
    bool had_rejected_url = false;
    for (const QJsonValue& download : downloads)
    {
        const QUrl download_url(download.toString());

        if (!download_url.isValid())
        {
            qCWarning(lcModPlatform) << u"Download URL (%1) for %2 is not a "
                                        "correctly formatted URL"_s.arg(
                                            download.toString(), file.path);
            had_rejected_url = true;
        }
        else if (!isAllowedPackDownloadUrl(download_url, hosts))
        {
            qCWarning(lcModPlatform)
                << u"Download URL (%1) for %2 is not from a "
                   "domain allowed by the .mrpack format"_s.arg(
                       download_url.toString(), file.path);
            had_rejected_url = true;
        }
        else
        {
            file.downloads.push_back(download_url);
        }
    }

    // Downloading takes the first URL without checking, there has
    // to be one
    if (file.downloads.isEmpty())
    {
        if (had_rejected_url && hosts.isEmpty())
        {
            return Unexpected(
                ModrinthCreationTask::tr(
                    "No allowed download URL found for %1. Only "
                    "HTTPS URLs from cdn.modrinth.com, github.com, "
                    "raw.githubusercontent.com and gitlab.com are "
                    "allowed.")
                    .arg(file.path));
        }
        if (had_rejected_url)
        {
            return Unexpected(
                ModrinthCreationTask::tr(
                    "No allowed download URL found for %1. Only "
                    "HTTPS URLs from cdn.modrinth.com, github.com, "
                    "raw.githubusercontent.com, gitlab.com and %2 "
                    "are allowed.")
                    .arg(file.path, hosts.join(u", "_s)));
        }
        return Unexpected(ModrinthCreationTask::tr("No downloads found for %1")
                              .arg(file.path));
    }

    out.push_back(std::move(file));
    return {};
}

Result<> parseManifestDependencies(const QJsonObject& obj, QString& minecraft,
                                   QString& fabric, QString& quilt,
                                   QString& forge, QString& neoforge)
{
    PTRY_VAR(const auto dependencies,
             Json::requireObject(obj, "dependencies", u"modrinth.index.json"_s));
    for (auto it = dependencies.begin(), end = dependencies.end(); it != end;
         ++it)
    {
        const QString name = it.key();
        if (name == "minecraft"_L1)
        {
            PTRY_ASSIGN(minecraft,
                        Json::requireString(*it, u"Minecraft version"_s));
        }
        else if (name == "fabric-loader"_L1)
        {
            PTRY_ASSIGN(fabric,
                        Json::requireString(*it, u"Fabric Loader version"_s));
        }
        else if (name == "quilt-loader"_L1)
        {
            PTRY_ASSIGN(quilt,
                        Json::requireString(*it, u"Quilt Loader version"_s));
        }
        else if (name == "forge"_L1)
        {
            PTRY_ASSIGN(forge, Json::requireString(*it, u"Forge version"_s));
        }
        else if (name == "neoforge"_L1)
        {
            PTRY_ASSIGN(neoforge,
                        Json::requireString(*it, u"NeoForge version"_s));
        }
        else
        {
            return Unexpected(u"Unknown dependency type: "_s + name);
        }
    }
    return {};
}

}  // namespace

ModrinthCreationTask::~ModrinthCreationTask()
{
    stopSubtasks();
}

void ModrinthCreationTask::stopSubtasks()
{
    if (m_files_job)
    {
        disconnect(m_files_job.get(), nullptr, this, nullptr);
        if (m_files_job->isRunning())
        {
            m_files_job->abort();
        }
        m_files_job.reset();
    }
    m_fallback_downloads.clear();
    m_metadata_entries.clear();
    if (m_metadata_task)
    {
        disconnect(m_metadata_task.get(), nullptr, this, nullptr);
        if (m_metadata_task->isRunning())
        {
            m_metadata_task->abort();
        }
        m_metadata_task.reset();
    }
}

bool ModrinthCreationTask::abort()
{
    requestAbort();
    m_abort = true;
    if (!canAbort())
    {
        return false;
    }

    stopSubtasks();
    return Task::abort();
}

void ModrinthCreationTask::startUpdate()
{
    auto* instance_list = APPLICATION->instances();
    m_explicit_target = !m_target_instance_id.isEmpty();

    const QString index_path =
        FS::pathCombine(m_stagingPath, u"modrinth.index.json"_s);

    InstancePtr instance;
    if (m_explicit_target)
    {
        instance = instance_list->getInstanceById(m_target_instance_id);
        if (!instance)
        {
            finishUpdate(Unexpected(tr("Target instance no longer exists.")));
            return;
        }
    }
    else
    {
        const auto root_res = loadModrinthIndexRoot(index_path);
        if (!root_res)
        {
            finishUpdate(Unexpected(tr("Could not understand pack index:\n%1")
                                        .arg(root_res.error())));
            return;
        }

        const QString manifest_name =
            Json::ensureString(root_res.value(), "name");
        const bool match_source = !m_pack_source.isOfficial() ||
                                  !m_project_id.isEmpty() ||
                                  !QUrl(m_source_url).isLocalFile();
        instance = instance_list->findManagedPackInstance(
            u"modrinth"_s, getManagedPackID(), {manifest_name, originalName()},
            m_pack_source.api_url, match_source);
        if (!instance)
        {
            finishUpdate(UpdateOutcome::NeedsCreation);
            return;
        }

        const auto action = promptExistingInstanceUpdate(
            m_parent, instance->getManagedPackVersionName());
        if (action == ExistingInstanceAction::CreateNew)
        {
            finishUpdate(UpdateOutcome::NeedsCreation);
            return;
        }
        if (action == ExistingInstanceAction::Cancel)
        {
            m_abort = true;
            emitAborted();
            return;
        }
    }

    if (auto res = parseManifest(index_path, m_files, true, false); !res)
    {
        finishUpdate(res.takeError());
        return;
    }

    // Remove repeated files, we don't need to download them!
    const QDir old_instance_dir(instance->instanceRoot());

    const QString old_index_folder(
        FS::pathCombine(old_instance_dir.absolutePath(), u"mrpack"_s));

    const QString old_index_path(
        FS::pathCombine(old_index_folder, u"modrinth.index.json"_s));
    const QFileInfo old_index_file(old_index_path);
    if (old_index_file.exists())
    {
        const QString old_game_root = instance->gameRoot();

        std::vector<Modrinth::File> old_files;
        if (const auto res =
                parseManifest(old_index_path, old_files, false, false, false);
            !res)
        {
            qCWarning(lcModPlatform)
                << "Couldn't read existing pack index:" << res.error();
        }

        // Let's remove all duplicated, identical resources (only if still
        // present on disk so missing pack files are repaired on update)!
        QHash<QString, std::vector<size_t>> old_files_by_path;
        for (size_t i = 0; i < old_files.size(); ++i)
        {
            old_files_by_path[old_files[i].path].push_back(i);
        }

        std::vector<bool> old_kept(old_files.size(), false);
        std::vector<Modrinth::File> files_to_download;
        files_to_download.reserve(m_files.size());

        for (auto& file : m_files)
        {
            bool matched = false;
            auto it = old_files_by_path.find(file.path);
            if (it != old_files_by_path.end())
            {
                for (const size_t index : it.value())
                {
                    const auto& old_file = old_files[index];
                    if (!old_kept[index] &&
                        old_file.hashAlgorithm == file.hashAlgorithm &&
                        old_file.hash == file.hash &&
                        InstanceTask::hasPackFile(old_game_root, file.path))
                    {
                        qCDebug(lcModPlatform) << "Removed file at" << file.path
                                               << "from list of downloads";
                        old_kept[index] = true;
                        matched = true;
                        break;
                    }
                }
            }
            if (!matched)
            {
                files_to_download.push_back(std::move(file));
            }
        }
        m_files = std::move(files_to_download);

        // Some files were removed from the old version, and some will be
        // downloaded in an updated version, so we're fine removing them!
        for (size_t i = 0; i < old_files.size(); ++i)
        {
            if (!old_kept[i])
            {
                InstanceTask::schedulePackFileRemoval(
                    old_game_root, old_files[i].path, m_files_to_remove);
            }
        }

        // We will remove all the previous overrides, to prevent duplicate
        // files!
        for (const QString& override_name :
             {u"overrides"_s, u"client-overrides"_s})
        {
            const auto entries =
                Override::readOverrides(override_name, old_index_folder);
            for (const auto& entry : entries)
            {
                InstanceTask::schedulePackFileRemoval(old_game_root, entry,
                                                      m_files_to_remove);
            }
        }
    }
    else if (!promptMissingIndexFile(m_parent))
    {
        if (m_install_policy.isHeadless())
        {
            emitFailed(m_action_required.message);
            return;
        }
        m_abort = true;
        emitAborted();
        return;
    }

    setOverride(true);
    setTargetInstanceId(instance->id());
    qCDebug(lcModPlatform) << "Will override instance!";

    m_instance = instance;

    // We let it go through the creation stage, just with a couple
    // modifications for updating
    finishUpdate(UpdateOutcome::NeedsCreation);
}

// https://docs.modrinth.com/docs/modpacks/format_definition/
void ModrinthCreationTask::startCreation()
{
    m_metadata_entries.clear();
    m_files_job.reset();
    m_metadata_task.reset();

    const QString parent_folder(FS::pathCombine(m_stagingPath, u"mrpack"_s));

    const QString index_path =
        FS::pathCombine(m_stagingPath, u"modrinth.index.json"_s);
    if (!m_manifest_parsed)
    {
        if (auto res = parseManifest(index_path, m_files, true,
                                     !m_install_policy.isHeadless());
            !res)
        {
            finishCreation(res.takeError());
            return;
        }
    }

    if (m_trusted_source && !confirmNonModrinthDownloads())
    {
        if (m_install_policy.isHeadless())
        {
            finishCreation(Unexpected(m_action_required.message));
            return;
        }
        m_abort = true;
        emitAborted();
        return;
    }

    // Keep index file in case we need it some other time (like when changing
    // versions)
    const QString new_index_path(
        FS::pathCombine(parent_folder, u"modrinth.index.json"_s));
    FS::ensureFilePathExists(new_index_path);
    FS::replaceFile(index_path, new_index_path);

    const QString minecraft_path = FS::pathCombine(
        m_stagingPath,
        InstanceTask::gameDirName(m_instance.get(), u".minecraft"));

    const QString override_path =
        FS::pathCombine(m_stagingPath, u"overrides"_s);
    if (QFile::exists(override_path))
    {
        // Create a list of overrides in "overrides.txt" inside mrpack/
        Override::createOverrides(u"overrides"_s, parent_folder, override_path);

        // Apply the overrides
        if (!FS::move(override_path, minecraft_path))
        {
            finishCreation(Unexpected(
                tr("Could not rename the overrides folder:\n%1")
                    .arg(u"overrides"_s)));
            return;
        }
    }

    // Do client overrides
    const QString client_override_path =
        FS::pathCombine(m_stagingPath, u"client-overrides"_s);
    if (QFile::exists(client_override_path))
    {
        // Create a list of overrides in "client-overrides.txt" inside mrpack/
        Override::createOverrides(u"client-overrides"_s, parent_folder,
                                  client_override_path);

        // Apply the overrides
        if (!FS::mergeFolders(minecraft_path, client_override_path))
        {
            finishCreation(Unexpected(
                tr("Could not overwrite or create files from client "
                   "overrides.")));
            return;
        }
        FS::deletePath(client_override_path);
    }

    if (!promptForUntrustedMods(minecraft_path))
    {
        if (m_install_policy.isHeadless())
        {
            finishCreation(Unexpected(m_action_required.message));
            return;
        }
        m_abort = true;
        emitAborted();
        return;
    }

    const QString config_path =
        FS::pathCombine(m_stagingPath, u"instance.cfg"_s);
    InstanceTask::copyInstanceConfig(m_instance.get(), m_stagingPath);
    auto instance_settings = std::make_shared<SettingsObject>(config_path);
    {
        MinecraftInstance instance(m_globalSettings, instance_settings,
                                   m_stagingPath);

        auto components = instance.getPackProfile();
        components->buildingFromScratch();
        components->setComponentVersion(u"net.minecraft"_s, minecraftVersion,
                                        true);

        if (!fabricVersion.isEmpty())
        {
            components->setComponentVersion(u"net.fabricmc.fabric-loader"_s,
                                            fabricVersion);
        }
        if (!quiltVersion.isEmpty())
        {
            components->setComponentVersion(u"org.quiltmc.quilt-loader"_s,
                                            quiltVersion);
        }
        if (!forgeVersion.isEmpty())
        {
            components->setComponentVersion(u"net.minecraftforge"_s,
                                            forgeVersion);
        }
        if (!neoforgeVersion.isEmpty())
        {
            components->setComponentVersion(u"net.neoforged.neoforge"_s,
                                            neoforgeVersion);
        }

        if (!m_instance)
        {
            if (m_instIcon != "default"_L1)
            {
                instance.setIconKey(m_instIcon);
            }
            else
            {
                instance.setIconKey(u"modrinth"_s);
            }
            instance.setName(name());
        }

        instance.setManagedPack(u"modrinth"_s, effectiveManagedPackID(),
                                m_managed_name, effectiveManagedVersionID(),
                                effectiveManagedVersionName());
        instance.setManagedPackSource(effectiveManagedPackSource());
        instance.saveNow();
    }

    m_files_job.reset(
        new FallbackNetJob(u"Modrinth::ModDownload"_s, APPLICATION->network()));
    m_files_job->setStatusSubject(tr("Downloading"), tr("mod"), tr("mods"));

    // Where the mods are looked up afterwards, decided before downloading
    // takes their URLs
    for (const auto& file : m_files)
    {
        const QFileInfo file_info(file.path);
        if (file_info.path() != "mods"_L1 || file.downloads.isEmpty())
        {
            continue;
        }
        const auto source = metadataSource(file.downloads.front());
        if (source)
        {
            m_metadata_entries.append({file_info.fileName(),
                                       ModPlatform::Provider::MODRINTH,
                                       *source});
        }
    }

    m_fallback_downloads.clear();
    for (auto& file : m_files)
    {
        const auto resolved = FS::resolvePathInside(minecraft_path, file.path);
        if (!resolved)
        {
            qCWarning(lcModPlatform)
                << "Refusing to download file outside instance:" << file.path;
            continue;
        }
        const QString path = *resolved;
        qCDebug(lcModPlatform)
            << "Will try to download" << file.downloads.front() << "to" << path;
        auto download = Net::Request::makeFile(file.downloads.dequeue(), path);
        if (file.fileSize > 0)
        {
            download->setExpectedSize(file.fileSize);
        }
        download->addValidator(
            new Net::ChecksumValidator(file.hashAlgorithm, file.hash));
        auto* download_ptr = download.get();
        m_files_job->addNetAction(std::move(download));

        if (!file.downloads.empty())
        {
            m_fallback_downloads.insert(
                download_ptr,
                {&file, path, QPointer<Net::Request>(download_ptr)});
            connect(download_ptr, &NetAction::failed, this,
                    &ModrinthCreationTask::onFileDownloadFailed);
        }
    }

    connect(m_files_job.get(), &NetJob::finished, this,
            &ModrinthCreationTask::onFilesJobFinished);
    connect(m_files_job.get(), &NetJob::status, this,
            &ModrinthCreationTask::setStatus);
    connect(m_files_job.get(), &NetJob::progress, this,
            &ModrinthCreationTask::setProgress);
    connect(m_files_job.get(), &NetJob::progressFormat, this,
            &ModrinthCreationTask::setProgressFormat);
    connect(m_files_job.get(), &NetJob::details, this, &Task::details);

    m_files_job->start();
}

void ModrinthCreationTask::onFilesJobFinished()
{
    auto job = std::move(m_files_job);
    m_fallback_downloads.clear();
    if (!isRunning())
    {
        return;
    }

    if (m_abort || isAbortRequested() ||
        (job && job->getState() == Task::State::AbortedByUser))
    {
        m_metadata_entries.clear();
        m_abort = true;
        emitAborted();
        return;
    }

    if (!job || !job->wasSuccessful())
    {
        if (job && job->getState() == Task::State::Failed)
        {
            setNetworkError(true);
        }
        m_metadata_entries.clear();
        finishCreation(Unexpected(job ? job->failReason() : QString()));
        return;
    }

    setAbortable(false);

    if (!APPLICATION->settings()->get(u"ModMetadataDisabled"_s).toBool())
    {
        m_metadata_task = ModpackMetadata::createTask(
            QDir(FS::pathCombine(
                m_stagingPath,
                InstanceTask::gameDirName(m_instance.get(), u".minecraft"),
                u"mods"_s)),
            m_metadata_entries);
        m_metadata_entries.clear();
        if (m_metadata_task)
        {
            setStatus(tr("Generating mod metadata"));
            setProgressFormat(QString());
            setProgress(0, 0);
            Q_EMIT details(QString());
            connect(m_metadata_task.get(), &Task::finished, this,
                    &ModrinthCreationTask::onMetadataFinished);
            connect(m_metadata_task.get(), &Task::progress, this,
                    &ModrinthCreationTask::setProgress);
            connect(m_metadata_task.get(), &Task::progressFormat, this,
                    &ModrinthCreationTask::setProgressFormat);
            connect(m_metadata_task.get(), &Task::status, this,
                    &ModrinthCreationTask::setStatus);
            connect(m_metadata_task.get(), &Task::details, this,
                    &Task::details);
            m_metadata_task->start();
            return;
        }
    }

    m_metadata_entries.clear();
    finalizeCreation();
}

void ModrinthCreationTask::onMetadataFinished()
{
    auto task = std::move(m_metadata_task);
    if (!isRunning())
    {
        return;
    }
    if (task && !task->wasSuccessful())
    {
        qCWarning(lcModPlatform) << "Couldn't look up the mods of the modpack:"
                                 << task->failReason();
    }

    finalizeCreation();
}

void ModrinthCreationTask::finalizeCreation()
{
    if (m_abort || isAbortRequested())
    {
        m_abort = true;
        emitAborted();
        return;
    }

    // Prepare deferred metadata updates for the already installed instance, if
    // any. Actual live instance.cfg mutations happen inside
    // applyPostCommitChanges() after commit succeeds.
    if (m_instance)
    {
        // Only change the name if it didn't use a custom name, so that the
        // previous custom name is preserved, but if we're using the original
        // one, we update the version string.
        const auto old_version = m_instance->getManagedPackVersionName();
        m_pending_rename = false;
        if (!m_install_policy.isHeadless() && !m_explicit_target &&
            !old_version.isEmpty() && m_instance->name().contains(old_version))
        {
            QPointer<ModrinthCreationTask> self(this);
            const auto change = askForChangingInstanceName(
                m_parent, m_instance->name(), name());
            if (!self || !isRunning())
            {
                return;
            }
            if (m_abort || isAbortRequested())
            {
                m_abort = true;
                emitAborted();
                return;
            }
            if (change == InstanceNameChange::ShouldChange)
            {
                m_pending_rename = true;
            }
        }

        m_pending_metadata_update = true;
        QFile::remove(FS::pathCombine(m_stagingPath, u"instance.cfg"_s));
    }

    finishCreation();
}

void ModrinthCreationTask::applyPostCommitChanges(MinecraftInstance* target)
{
    if (!target || !m_pending_metadata_update)
    {
        return;
    }
    if (m_pending_rename)
    {
        target->setName(name());
    }
    target->setManagedPack(u"modrinth"_s, effectiveManagedPackID(),
                           m_managed_name, effectiveManagedVersionID(),
                           effectiveManagedVersionName());
    target->setManagedPackSource(effectiveManagedPackSource());
    target->saveNow();
}

Result<> ModrinthCreationTask::parseManifest(
    const QString& path, std::vector<Modrinth::File>& files, bool managed,
    bool prompt, bool checkdownloads)
{
    auto obj_res = loadModrinthIndexRoot(path);
    if (!obj_res)
    {
        return Unexpected(
            tr("Could not understand pack index:\n%1").arg(obj_res.error()));
    }
    const auto obj = std::move(obj_res).value();

    if (managed)
    {
        m_managed_version_id = Json::ensureString(obj, "versionId");
        m_managed_name = Json::ensureString(obj, "name");
    }

    auto json_files_res =
        Json::requireArray(obj, "files", u"modrinth.index.json"_s);
    if (!json_files_res)
    {
        return Unexpected(tr("Could not understand pack index:\n%1")
                              .arg(json_files_res.error()));
    }

    const auto json_files = std::move(json_files_res).value();
    const auto source_hosts = sourceHosts();
    bool had_optional = false;
    for (const QJsonValue& file_value : json_files)
    {
        if (const auto file_res = appendManifestFileEntry(
                file_value, source_hosts, m_parent, prompt, had_optional,
                checkdownloads, files);
            !file_res)
        {
            if (managed)
            {
                return Unexpected(tr("Could not understand pack index:\n%1")
                                      .arg(file_res.error()));
            }
            qCWarning(lcModPlatform)
                << "Skipping unreadable entry in existing pack index:"
                << file_res.error();
        }
    }

    // Only take the versions from the pack we're installing. When updating,
    // the old pack's index is read too, and its (outdated) versions would
    // otherwise replace the new ones.
    if (managed)
    {
        if (const auto deps_res = parseManifestDependencies(
                obj, minecraftVersion, fabricVersion, quiltVersion,
                forgeVersion, neoforgeVersion);
            !deps_res)
        {
            return Unexpected(tr("Could not understand pack index:\n%1")
                                  .arg(deps_res.error()));
        }
        m_manifest_parsed = true;
    }

    return {};
}

bool ModrinthCreationTask::confirmNonModrinthDownloads()
{
    auto settings = APPLICATION->settings();
    if (!m_install_policy.isHeadless() &&
        settings->get(u"IgnoreNonModrinthDownloadsWarning"_s).toBool())
    {
        return true;
    }

    const auto source_hosts = sourceHosts();
    QStringList entries;
    QList<ModPlatform::UntrustedModInfo> untrusted;
    for (const auto& file : m_files)
    {
        QStringList external_urls;
        for (const auto& url : file.downloads)
        {
            if (!Modrinth::isModrinthCdnUrl(url) &&
                !isSourceDownloadUrl(url, source_hosts))
            {
                external_urls.append(url.toString());
            }
        }
        if (!external_urls.isEmpty())
        {
            untrusted.append({file.path, external_urls});
            entries.append(u"%1\n    %2"_s.arg(
                file.path, external_urls.join(u"\n    "_s)));
        }
    }

    if (entries.isEmpty())
    {
        return true;
    }

    m_untrusted_mods = untrusted;

    if (m_install_policy.isHeadless())
    {
        if (m_install_policy.allow_untrusted_mods)
        {
            return true;
        }
        ModPlatform::ModpackActionRequired action;
        action.kind = ModPlatform::ActionRequiredKind::UntrustedMods;
        action.message =
            tr("Modpack downloads files from outside Modrinth.");
        action.untrusted_mods = std::move(untrusted);
        setActionRequired(std::move(action));
        return false;
    }

    auto title = tr("Mods from outside Modrinth");
    auto text =
        tr("%n mod(s) in this modpack will be downloaded from outside of "
           "Modrinth.\n\n"
           "Modrinth does not host or check these files, so they could be "
           "unsafe. "
           "Only continue if you trust the creator of this modpack.\n\n"
           "Click \"Show Details...\" to see which mods and where they come "
           "from.",
           nullptr, entries.size());
    if (!m_pack_source.isOfficial())
    {
        const auto name = m_pack_source.displayName();
        title = tr("Mods from outside %1").arg(name);
        text =
            tr("%n mod(s) in this modpack will be downloaded from outside "
               "of %1 and Modrinth.\n\n"
               "Neither %1 nor Modrinth hosts or checks these files, so they "
               "could be unsafe. "
               "Only continue if you trust the creator of this "
               "modpack.\n\n"
               "Click \"Show Details...\" to see which mods and where they "
               "come from.",
               nullptr, entries.size())
                .arg(name);
    }

    const QPointer<QMessageBox> dialog = CustomMessageBox::selectable(
        m_parent, title, text, QMessageBox::Warning,
        QMessageBox::Yes | QMessageBox::No, QMessageBox::No);
    dialog->setDetailedText(entries.join(u"\n\n"_s));
    dialog->button(QMessageBox::Yes)->setText(tr("Continue"));
    dialog->button(QMessageBox::No)->setText(tr("Cancel"));
    dialog->setEscapeButton(dialog->button(QMessageBox::No));
    // QMessageBox lays out its check box above the button row.
    dialog->setCheckBox(new QCheckBox(tr("Don't warn me again"), dialog));

    dialog->exec();
    const bool accepted =
        dialog && dialog->clickedButton() == dialog->button(QMessageBox::Yes);
    const bool dont_warn_again =
        dialog && dialog->checkBox() && dialog->checkBox()->isChecked();
    if (dialog)
    {
        dialog->deleteLater();
    }

    // Only remember the choice when the user went ahead with the install.
    if (accepted && dont_warn_again)
    {
        settings->set(u"IgnoreNonModrinthDownloadsWarning"_s, true);
    }

    return accepted;
}

bool ModrinthCreationTask::promptForUntrustedMods(const QString& root)
{
    if (m_trusted_source)
    {
        return true;
    }

    QStringList untrusted_mods;
    QList<ModPlatform::UntrustedModInfo> untrusted_details;
    const auto source_hosts = sourceHosts();
    for (const auto& file : m_files)
    {
        QStringList external_urls;
        for (const auto& url : file.downloads)
        {
            if (!Modrinth::isModrinthCdnUrl(url) &&
                !isSourceDownloadUrl(url, source_hosts))
            {
                external_urls.append(url.toString());
            }
        }
        if (!external_urls.isEmpty())
        {
            untrusted_mods.append(file.path);
            untrusted_details.append({file.path, std::move(external_urls)});
        }
    }

    const QString primary_game_dir = QFileInfo(root).fileName();
    const QStringList bundled_mods = ModPlatform::collectBundledModsInStaging(
        m_stagingPath,
        primary_game_dir.isEmpty()
            ? InstanceTask::gameDirName(m_instance.get(), u".minecraft")
            : primary_game_dir);
    for (const QString& path : bundled_mods)
    {
        if (!untrusted_mods.contains(path))
        {
            untrusted_mods.append(path);
            untrusted_details.append({path, {}});
        }
    }

    if (untrusted_mods.isEmpty())
    {
        return true;
    }

    m_untrusted_mods = untrusted_details;

    if (m_install_policy.isHeadless())
    {
        if (m_install_policy.allow_untrusted_mods)
        {
            return true;
        }
        ModPlatform::ModpackActionRequired action;
        action.kind = ModPlatform::ActionRequiredKind::UntrustedMods;
        action.message =
            tr("Modpack contains untrusted external or bundled mods.");
        action.untrusted_mods = std::move(untrusted_details);
        setActionRequired(std::move(action));
        return false;
    }

    UntrustedModsDialog dialog(untrusted_mods, m_parent);
    return dialog.exec() == QDialog::Accepted;
}

namespace
{
QStringList modrinthSourceHosts(const Modrinth::Source& source)
{
    QStringList hosts;
    for (const auto& url : {source.api_url, source.websiteRoot()})
    {
        const auto host = QUrl(url).host().toLower();
        if (!host.isEmpty() && !hosts.contains(host))
        {
            hosts.append(host);
        }
    }
    return hosts;
}
}  // namespace

QList<Modrinth::Source> ModrinthCreationTask::fileSources() const
{
    if (!m_pack_source.isOfficial())
    {
        return {m_pack_source};
    }
    // A pack file opened from disk, like one exported for offline use, may
    // download from any source the user added
    if (m_project_id.isEmpty() && QUrl(m_source_url).isLocalFile())
    {
        return Modrinth::customSources();
    }
    return {};
}

QStringList ModrinthCreationTask::sourceHosts() const
{
    QStringList hosts;
    for (const auto& source : fileSources())
    {
        for (const auto& host : modrinthSourceHosts(source))
        {
            if (!hosts.contains(host))
            {
                hosts.append(host);
            }
        }
    }

    if (!m_pack_source.isOfficial())
    {
        const auto host = QUrl(m_source_url).host().toLower();
        if (!host.isEmpty() && !hosts.contains(host))
        {
            hosts.append(host);
        }
    }
    return hosts;
}

bool ModrinthCreationTask::isSourceDownloadUrl(const QUrl& url) const
{
    return isSourceDownloadUrl(url, sourceHosts());
}

bool ModrinthCreationTask::isSourceDownloadUrl(const QUrl& url,
                                               const QStringList& hosts) const
{
    return isSourceHostUrl(url, hosts);
}

std::optional<Modrinth::Source> ModrinthCreationTask::metadataSource(
    const QUrl& url) const
{
    if (Modrinth::isModrinthCdnUrl(url))
    {
        return Modrinth::Source{};
    }
    if (!isSourceDownloadUrl(url))
    {
        return {};
    }
    if (!m_pack_source.isOfficial())
    {
        return m_pack_source;
    }
    // A pack file of unknown origin: the source the file is on
    const auto host = url.host().toLower();
    for (const auto& source : fileSources())
    {
        if (modrinthSourceHosts(source).contains(host))
        {
            return source;
        }
    }
    return {};
}

QString ModrinthCreationTask::getManagedPackID() const
{
    // Known when installing from a Modrinth page
    if (!m_project_id.isEmpty())
    {
        return m_project_id;
    }

    if (!m_source_url.isEmpty())
    {
        const qsizetype start = m_source_url.indexOf("data/"_L1);
        if (start >= 0)
        {
            const qsizetype id_start = start + 5;
            const qsizetype end = m_source_url.lastIndexOf("/versions"_L1);
            if (end >= id_start)
            {
                return m_source_url.mid(id_start, end - id_start);
            }
        }
    }

    return {};
}

QString ModrinthCreationTask::effectiveManagedPackID() const
{
    const QString id = getManagedPackID();
    if (!id.isEmpty())
    {
        return id;
    }
    if (m_instance && m_instance->getManagedPackType() == "modrinth"_L1)
    {
        return m_instance->getManagedPackID();
    }
    return {};
}

QString ModrinthCreationTask::effectiveManagedPackSource() const
{
    if (!m_pack_source.api_url.isEmpty())
    {
        return m_pack_source.api_url;
    }
    if (m_project_id.isEmpty() && QUrl(m_source_url).isLocalFile() &&
        m_instance && m_instance->getManagedPackType() == "modrinth"_L1)
    {
        return m_instance->getManagedPackSource();
    }
    return {};
}

QString ModrinthCreationTask::effectiveManagedVersionID() const
{
    if (!m_version_id.isEmpty())
    {
        return m_version_id;
    }
    return m_managed_version_id;
}

QString ModrinthCreationTask::effectiveManagedVersionName() const
{
    if (!version().isEmpty())
    {
        return version();
    }
    return m_managed_version_id;
}

void ModrinthCreationTask::onFileDownloadFailed()
{
    auto it = m_fallback_downloads.find(sender());
    if (it == m_fallback_downloads.end())
    {
        return;
    }
    auto fallback = std::move(it.value());
    m_fallback_downloads.erase(it);

    if (fallback.file->downloads.isEmpty() || !m_files_job ||
        !m_files_job->isRunning())
    {
        return;
    }

    auto next_download = Net::Request::makeFile(
        fallback.file->downloads.dequeue(), fallback.path);
    if (fallback.file->fileSize > 0)
    {
        next_download->setExpectedSize(fallback.file->fileSize);
    }
    next_download->addValidator(new Net::ChecksumValidator(
        fallback.file->hashAlgorithm, fallback.file->hash));
    auto* next_download_ptr = next_download.get();
    static_cast<FallbackNetJob*>(m_files_job.get())
        ->addFallbackAction(std::move(next_download));
    if (!fallback.file->downloads.isEmpty())
    {
        m_fallback_downloads.insert(
            next_download_ptr, {fallback.file, fallback.path,
                                QPointer<Net::Request>(next_download_ptr)});
        connect(next_download_ptr, &NetAction::failed, this,
                &ModrinthCreationTask::onFileDownloadFailed);
    }
    if (fallback.m_action)
    {
        fallback.m_action->succeeded();
    }
}

#include "moc_ModrinthInstanceCreationTask.cpp"
