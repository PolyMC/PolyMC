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

#include "modplatform/helpers/ModpackMetadata.h"
#include "modplatform/helpers/OverrideUtils.h"

#include "net/ChecksumValidator.h"
#include "net/NetAction.h"

#include "settings/INISettingsObject.h"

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
    auto doc_res = Json::requireDocument(path);
    if (!doc_res)
    {
        return Unexpected(std::move(doc_res).error());
    }
    auto obj_res =
        Json::requireObject(doc_res.value(), u"modrinth.index.json"_s);
    if (!obj_res)
    {
        return Unexpected(std::move(obj_res).error());
    }
    auto format_version_res = Json::requireInteger(
        obj_res.value(), "formatVersion", u"modrinth.index.json"_s);
    if (!format_version_res)
    {
        return Unexpected(std::move(format_version_res).error());
    }
    if (format_version_res.value() != 1)
    {
        return Unexpected(
            u"Unknown format version: %1"_s.arg(format_version_res.value()));
    }

    auto game_res =
        Json::requireString(obj_res.value(), "game", u"modrinth.index.json"_s);
    if (!game_res)
    {
        return Unexpected(std::move(game_res).error());
    }
    if (game_res.value() != "minecraft"_L1)
    {
        return Unexpected(u"Unknown game: "_s + game_res.value());
    }

    return std::move(obj_res).value();
}

Result<std::optional<Modrinth::File>> parseManifestFileEntry(
    const QJsonValue& value, const QStringList& hosts, QWidget* parent,
    bool prompt, bool& hadoptional)
{
    auto mod_info_res = Json::requireObject(value, u"modrinth.index.json"_s);
    if (!mod_info_res)
    {
        return Unexpected(std::move(mod_info_res).error());
    }
    const auto mod_info = std::move(mod_info_res).value();

    Modrinth::File file;
    auto path_res = Json::requireString(mod_info, "path");
    if (!path_res)
    {
        return Unexpected(std::move(path_res).error());
    }
    file.path = std::move(path_res).value();
    file.fileSize = Json::ensureInteger64(mod_info, "fileSize", 0);

    if (!FS::isSafeRelativePath(file.path))
    {
        qCDebug(lcModPlatform)
            << "Skipped file that tries to place itself in an "
               "absolute location or in a parent directory.";
        return std::optional<Modrinth::File>{};
    }

    const auto env = Json::ensureObject(mod_info, "env");
    // 'env' field is optional
    if (!env.isEmpty())
    {
        const QString support =
            Json::ensureString(env, "client", u"unsupported"_s);
        if (support == "unsupported"_L1)
        {
            return std::optional<Modrinth::File>{};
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

            if (file.path.endsWith(".jar"_L1) ||
                file.path.endsWith(".zip"_L1))
            {
                file.path += u".disabled"_s;
            }
        }
    }

    auto hashes_res = Json::requireObject(mod_info, "hashes");
    if (!hashes_res)
    {
        return Unexpected(std::move(hashes_res).error());
    }
    const QJsonObject hashes = std::move(hashes_res).value();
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

    // Do not use requireUrl, which uses StrictMode, instead use
    // QUrl's default TolerantMode (as Modrinth seems to incorrectly
    // handle spaces)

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

    return file;
}

Result<> parseManifestDependencies(const QJsonObject& obj, QString& minecraft,
                                   QString& fabric, QString& quilt,
                                   QString& forge, QString& neoforge)
{
    auto deps_res =
        Json::requireObject(obj, "dependencies", u"modrinth.index.json"_s);
    if (!deps_res)
    {
        return Unexpected(std::move(deps_res).error());
    }
    const auto dependencies = std::move(deps_res).value();
    for (auto it = dependencies.begin(), end = dependencies.end(); it != end;
         ++it)
    {
        const QString name = it.key();
        if (name == "minecraft"_L1)
        {
            auto ver_res = Json::requireString(*it, u"Minecraft version"_s);
            if (!ver_res)
            {
                return Unexpected(std::move(ver_res).error());
            }
            minecraft = std::move(ver_res).value();
        }
        else if (name == "fabric-loader"_L1)
        {
            auto ver_res = Json::requireString(*it, u"Fabric Loader version"_s);
            if (!ver_res)
            {
                return Unexpected(std::move(ver_res).error());
            }
            fabric = std::move(ver_res).value();
        }
        else if (name == "quilt-loader"_L1)
        {
            auto ver_res = Json::requireString(*it, u"Quilt Loader version"_s);
            if (!ver_res)
            {
                return Unexpected(std::move(ver_res).error());
            }
            quilt = std::move(ver_res).value();
        }
        else if (name == "forge"_L1)
        {
            auto ver_res = Json::requireString(*it, u"Forge version"_s);
            if (!ver_res)
            {
                return Unexpected(std::move(ver_res).error());
            }
            forge = std::move(ver_res).value();
        }
        else if (name == "neoforge"_L1)
        {
            auto ver_res = Json::requireString(*it, u"NeoForge version"_s);
            if (!ver_res)
            {
                return Unexpected(std::move(ver_res).error());
            }
            neoforge = std::move(ver_res).value();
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
    if (!canAbort())
    {
        return false;
    }

    m_abort = true;
    stopSubtasks();
    return Task::abort();
}

void ModrinthCreationTask::startUpdate()
{
    auto* instance_list = APPLICATION->instances();
    const bool explicit_target = !m_target_instance_id.isEmpty();

    InstancePtr instance;
    if (explicit_target)
    {
        instance = instance_list->getInstanceById(m_target_instance_id);
        if (!instance)
        {
            setError(tr("Target instance no longer exists."));
            m_abort = true;
            finishUpdate(false);
            return;
        }
    }
    else
    {
        // FIXME: How to handle situations when there's more than one install
        // already for a given modpack?
        instance = instance_list->getInstanceByManagedName(originalName());

        if (!instance)
        {
            instance = instance_list->getInstanceById(originalName());

            if (!instance)
            {
                finishUpdate(false);
                return;
            }
        }

        // A pack with the same name from another source is a different pack
        if (instance->getManagedPackSource() != m_pack_source.api_url)
        {
            finishUpdate(false);
            return;
        }
    }

    const QString index_path =
        FS::pathCombine(m_stagingPath, u"modrinth.index.json"_s);
    if (!parseManifest(index_path, m_files, true, false))
    {
        finishUpdate(false);
        return;
    }

    if (!explicit_target)
    {
        const auto version_name = instance->getManagedPackVersionName();
        const QString version_text =
            !version_name.isEmpty() ? tr(" (version %1)").arg(version_name)
                                    : QString();

        auto* info = CustomMessageBox::selectable(
            m_parent, tr("Similar modpack was found!"),
            tr("One or more of your instances are from this same modpack%1. Do "
               "you want to create a "
               "separate instance, or update the existing one?\n\nNOTE: Make "
               "sure you made a backup of your important instance data before "
               "updating, as worlds can be corrupted and some configuration "
               "may be lost (due to pack overrides).")
                .arg(version_text),
            QMessageBox::Information,
            QMessageBox::Ok | QMessageBox::Reset | QMessageBox::Abort);
        info->button(QMessageBox::Ok)->setText(tr("Create new instance"));
        info->button(QMessageBox::Abort)->setText(tr("Update existing instance"));
        info->button(QMessageBox::Reset)->setText(tr("Cancel"));
        info->setEscapeButton(info->button(QMessageBox::Reset));

        info->exec();

        if (info->clickedButton() == info->button(QMessageBox::Ok))
        {
            finishUpdate(false);
            return;
        }

        if (info->clickedButton() == info->button(QMessageBox::Reset))
        {
            m_abort = true;
            finishUpdate(false);
            return;
        }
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
        std::vector<Modrinth::File> old_files;
        parseManifest(old_index_path, old_files, false, false);

        // Let's remove all duplicated, identical resources!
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
                        old_file.hash == file.hash)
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

        const QDir old_minecraft_dir(instance->gameRoot());

        // Some files were removed from the old version, and some will be
        // downloaded in an updated version, so we're fine removing them!
        for (size_t i = 0; i < old_files.size(); ++i)
        {
            if (old_kept[i] || old_files[i].path.isEmpty())
            {
                continue;
            }
            const auto resolved = FS::resolvePathInside(
                old_minecraft_dir.absolutePath(), old_files[i].path);
            if (!resolved)
            {
                qCWarning(lcModPlatform) << "Refusing to schedule unsafe path for removal:"
                           << old_files[i].path;
                continue;
            }
            qCDebug(lcModPlatform) << "Scheduling" << old_files[i].path << "for removal";
            m_files_to_remove.append(*resolved);
        }

        // We will remove all the previous overrides, to prevent duplicate
        // files!
        // TODO: Currently 'overrides' will always override the stuff on update.
        // How do we preserve unchanged overrides?
        // FIXME: We may want to do something about disabled mods.
        const auto old_overrides =
            Override::readOverrides(u"overrides"_s, old_index_folder);
        for (const auto& entry : old_overrides)
        {
            if (entry.isEmpty())
            {
                continue;
            }
            const auto resolved =
                FS::resolvePathInside(old_minecraft_dir.absolutePath(), entry);
            if (!resolved)
            {
                qCWarning(lcModPlatform) << "Refusing to schedule unsafe override path for "
                              "removal:"
                           << entry;
                continue;
            }
            qCDebug(lcModPlatform) << "Scheduling" << entry << "for removal";
            m_files_to_remove.append(*resolved);
        }

        const auto old_client_overrides =
            Override::readOverrides(u"client-overrides"_s, old_index_folder);
        for (const auto& entry : old_client_overrides)
        {
            if (entry.isEmpty())
            {
                continue;
            }
            const auto resolved =
                FS::resolvePathInside(old_minecraft_dir.absolutePath(), entry);
            if (!resolved)
            {
                qCWarning(lcModPlatform) << "Refusing to schedule unsafe client override "
                              "path for removal:"
                           << entry;
                continue;
            }
            qCDebug(lcModPlatform) << "Scheduling" << entry << "for removal";
            m_files_to_remove.append(*resolved);
        }
    }
    else
    {
        // We don't have an old index file, so we may duplicate stuff!
        auto* dialog = CustomMessageBox::selectable(
            m_parent, tr("No index file."),
            tr("We couldn't find a suitable index file for the older version. "
               "This may cause some of the files to be duplicated. Do you want "
               "to continue?"),
            QMessageBox::Warning, QMessageBox::Ok | QMessageBox::Cancel);

        if (dialog->exec() != QMessageBox::Ok)
        {
            m_abort = true;
            finishUpdate(false);
            return;
        }
    }

    setOverride(true);
    qCDebug(lcModPlatform) << "Will override instance!";

    m_instance = instance;

    // We let it go through the creation stage, just with a couple
    // modifications for updating
    finishUpdate(false);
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
    if (!m_manifest_parsed && !parseManifest(index_path, m_files, true, true))
    {
        finishCreation(false);
        return;
    }

    if (m_trusted_source && !confirmNonModrinthDownloads())
    {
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

    const QString game_dir_name =
        m_instance ? QFileInfo(m_instance.value()->gameRoot()).fileName()
                   : u".minecraft"_s;
    const QString minecraft_path = FS::pathCombine(
        m_stagingPath,
        game_dir_name.isEmpty() ? u".minecraft"_s : game_dir_name);

    const QString override_path =
        FS::pathCombine(m_stagingPath, u"overrides"_s);
    if (QFile::exists(override_path))
    {
        // Create a list of overrides in "overrides.txt" inside mrpack/
        Override::createOverrides(u"overrides"_s, parent_folder, override_path);

        // Apply the overrides
        if (!FS::move(override_path, minecraft_path))
        {
            setError(tr("Could not rename the overrides folder:\n") +
                     u"overrides"_s);
            finishCreation(false);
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
            setError(tr("Could not overwrite / create new files:\n") +
                     u"client overrides"_s);
            finishCreation(false);
            return;
        }
        FS::deletePath(client_override_path);
    }

    if (!promptForUntrustedMods(minecraft_path))
    {
        m_abort = true;
        emitAborted();
        return;
    }

    const QString config_path =
        FS::pathCombine(m_stagingPath, u"instance.cfg"_s);
    if (m_instance)
    {
        const QString existing_config = FS::pathCombine(
            m_instance.value()->instanceRoot(), u"instance.cfg"_s);
        if (QFile::exists(existing_config))
        {
            QFile::remove(config_path);
            QFile::copy(existing_config, config_path);
        }
    }
    auto instance_settings = std::make_shared<INISettingsObject>(config_path);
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
            components->setComponentVersion(u"net.minecraftforge"_s, forgeVersion);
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

        instance.setManagedPack(u"modrinth"_s, getManagedPackID(), m_managed_name,
                                m_managed_version_id, version());
        instance.setManagedPackSource(m_pack_source.api_url);
        instance.saveNow();
    }

    m_files_job.reset(
        new FallbackNetJob(tr("Mod download"), APPLICATION->network()));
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
            qCWarning(lcModPlatform) << "Refusing to download file outside instance:"
                       << file.path;
            continue;
        }
        const QString path = *resolved;
        qCDebug(lcModPlatform) << "Will try to download" << file.downloads.front() << "to"
                 << path;
        recordDownload(path,
                       file.downloads.front().toString(QUrl::FullyEncoded));
        auto download = Net::Download::makeFile(file.downloads.dequeue(), path);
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
            // FIXME: This really needs to be put into a ConcurrentTask of
            // MultipleOptionsTask's , once those exist :)
            m_fallback_downloads.insert(
                download_ptr,
                {&file, path, QPointer<Net::Download>(download_ptr)});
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

    const bool ended_well = job && job->wasSuccessful() && !m_abort;
    if (job && job->getState() == Task::State::Failed)
    {
        setError(job->failReason());
    }

    if (!ended_well)
    {
        m_metadata_entries.clear();
        finishCreation(false);
        return;
    }

    setAbortable(false);

    if (!APPLICATION->settings()->get(u"ModMetadataDisabled"_s).toBool())
    {
        const QString game_dir_name =
            m_instance ? QFileInfo(m_instance.value()->gameRoot()).fileName()
                       : u".minecraft"_s;
        m_metadata_task = ModpackMetadata::createTask(
            QDir(FS::pathCombine(
                m_stagingPath,
                game_dir_name.isEmpty() ? u".minecraft"_s : game_dir_name,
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
    // Update information of the already installed instance, if any.
    if (m_instance)
    {
        auto instance = m_instance.value();

        // Only change the name if it didn't use a custom name, so that the
        // previous custom name is preserved, but if we're using the original
        // one, we update the version string. NOTE: This needs to come before
        // the setManagedPack call!
        const auto old_version = instance->getManagedPackVersionName();
        if (m_target_instance_id.isEmpty() && !old_version.isEmpty() &&
            instance->name().contains(old_version))
        {
            if (askForChangingInstanceName(m_parent, instance->name(),
                                           name()) ==
                InstanceNameChange::ShouldChange)
            {
                instance->setName(name());
            }
        }

        instance->setManagedPack(u"modrinth"_s, getManagedPackID(),
                                 m_managed_name, m_managed_version_id,
                                 version());
        instance->setManagedPackSource(m_pack_source.api_url);
    }

    finishCreation(true);
}

bool ModrinthCreationTask::parseManifest(const QString& path,
                                         std::vector<Modrinth::File>& files,
                                         bool managed, bool prompt)
{
    auto obj_res = loadModrinthIndexRoot(path);
    if (!obj_res)
    {
        setError(tr("Could not understand pack index:\n") + obj_res.error());
        return false;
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
        setError(tr("Could not understand pack index:\n") +
                 json_files_res.error());
        return false;
    }

    const auto json_files = std::move(json_files_res).value();
    const auto source_hosts = sourceHosts();
    bool had_optional = false;
    for (const QJsonValue& file_value : json_files)
    {
        auto file_res = parseManifestFileEntry(file_value, source_hosts,
                                               m_parent, prompt, had_optional);
        if (!file_res)
        {
            setError(tr("Could not understand pack index:\n") +
                     file_res.error());
            return false;
        }
        auto file_opt = std::move(file_res).value();
        if (file_opt)
        {
            files.push_back(*std::move(file_opt));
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
            setError(tr("Could not understand pack index:\n") +
                     deps_res.error());
            return false;
        }
        m_manifest_parsed = true;
    }

    return true;
}

bool ModrinthCreationTask::confirmNonModrinthDownloads()
{
    auto settings = APPLICATION->settings();
    if (settings->get(u"IgnoreNonModrinthDownloadsWarning"_s).toBool())
    {
        return true;
    }

    const auto source_hosts = sourceHosts();
    QStringList entries;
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
            entries.append(u"%1\n    %2"_s
                               .arg(file.path, external_urls.join(u"\n    "_s)));
        }
    }

    if (entries.isEmpty())
    {
        return true;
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

    auto* dialog = CustomMessageBox::selectable(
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
        dialog->clickedButton() == dialog->button(QMessageBox::Yes);
    const bool dont_warn_again = dialog->checkBox()->isChecked();
    dialog->deleteLater();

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
    const auto source_hosts = sourceHosts();
    for (const auto& file : m_files)
    {
        for (const auto& url : file.downloads)
        {
            if (!Modrinth::isModrinthCdnUrl(url) &&
                !isSourceDownloadUrl(url, source_hosts))
            {
                untrusted_mods.append(file.path);
                break;
            }
        }
    }

    const QStringList bundled_mods = UntrustedModsDialog::collectBundledMods(root);
    for (const QString& path : bundled_mods)
    {
        if (!untrusted_mods.contains(path))
        {
            untrusted_mods.append(path);
        }
    }

    if (untrusted_mods.isEmpty())
    {
        return true;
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

bool ModrinthCreationTask::isAllowedDownloadUrl(const QUrl& url) const
{
    return isAllowedDownloadUrl(url, sourceHosts());
}

bool ModrinthCreationTask::isAllowedDownloadUrl(const QUrl& url,
                                                const QStringList& hosts) const
{
    return Modrinth::validateDownloadUrl(url) ||
           isSourceDownloadUrl(url, hosts);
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

    recordDownload(
        fallback.path,
        fallback.file->downloads.front().toString(QUrl::FullyEncoded));
    auto next_download = Net::Download::makeFile(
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
            next_download_ptr,
            {fallback.file, fallback.path,
             QPointer<Net::Download>(next_download_ptr)});
        connect(next_download_ptr, &NetAction::failed, this,
                &ModrinthCreationTask::onFileDownloadFailed);
    }
    if (fallback.action)
    {
        fallback.action->succeeded();
    }
}

#include "moc_ModrinthInstanceCreationTask.cpp"
