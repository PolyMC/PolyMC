#include "FlameInstanceCreationTask.h"
#include "Logging.h"

#include "modplatform/flame/PackManifest.h"

#include "Application.h"
#include "FileSystem.h"
#include "InstanceList.h"
#include "Result.h"

#include "minecraft/InstanceContentClassifier.h"
#include "minecraft/MinecraftInstance.h"
#include "minecraft/PackProfile.h"

#include "modplatform/helpers/OverrideUtils.h"

#include "net/Download.h"
#include "net/NetJob.h"

#include "settings/INISettingsObject.h"

#include "ui/dialogs/BlockedModsDialog.h"
#include "ui/dialogs/CustomMessageBox.h"
#include "ui/dialogs/UntrustedModsDialog.h"

#include <QAbstractButton>
#include <QDebug>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QList>
#include <QMessageBox>
#include <QPointer>
#include <QUrl>

#include <memory>
#include <utility>

using namespace Qt::StringLiterals;

namespace
{

const QMap<QString, QString> g_forge_map = {{u"1.2.5"_s, u"3.4.9.171"_s},
                                            {u"1.4.2"_s, u"6.0.1.355"_s},
                                            {u"1.4.7"_s, u"6.6.2.534"_s},
                                            {u"1.5.2"_s, u"7.8.1.737"_s}};

QString targetFolderForContentType(InstanceContentType type)
{
    switch (type)
    {
        case InstanceContentType::Mod:
            return u"mods"_s;
        case InstanceContentType::ResourcePack:
            return u"resourcepacks"_s;
        case InstanceContentType::TexturePack:
            return u"texturepacks"_s;
        case InstanceContentType::ShaderPack:
            return u"shaderpacks"_s;
        case InstanceContentType::DataPack:
            return u"datapacks"_s;
        case InstanceContentType::World:
        case InstanceContentType::Modpack:
        case InstanceContentType::Unknown:
            break;
    }
    return {};
}

}  // namespace

FlameCreationTask::~FlameCreationTask()
{
    stopSubtasks();
}

QString FlameCreationTask::effectiveManagedPackID() const
{
    if (!m_managed_id.isEmpty())
    {
        return m_managed_id;
    }
    if (m_instance && m_instance.value()->getManagedPackType() == "flame"_L1)
    {
        return m_instance.value()->getManagedPackID();
    }
    return {};
}

bool FlameCreationTask::promptForUntrustedMods()
{
    if (m_trusted_source)
    {
        return true;
    }

    const QString minecraft_path = FS::pathCombine(
        m_stagingPath,
        InstanceTask::gameDirName(m_instance ? m_instance->get() : nullptr));
    const QStringList untrusted_mods =
        UntrustedModsDialog::collectBundledMods(minecraft_path);
    if (untrusted_mods.isEmpty())
    {
        return true;
    }

    UntrustedModsDialog dialog(untrusted_mods, m_parent);
    return dialog.exec() == QDialog::Accepted;
}

void FlameCreationTask::stopSubtasks()
{
    if (m_current_task)
    {
        auto task = std::move(m_current_task);
        disconnect(task.get(), nullptr, this, nullptr);
        if (task->isRunning())
        {
            task->abort();
        }
    }
    if (m_mod_id_resolver)
    {
        auto resolver = std::move(m_mod_id_resolver);
        disconnect(resolver.get(), nullptr, this, nullptr);
        if (resolver->isRunning())
        {
            resolver->abort();
        }
    }
    m_unclassified_downloads.clear();
    m_metadata_entries.clear();
}

bool FlameCreationTask::abort()
{
    if (!canAbort())
    {
        return false;
    }

    m_abort = true;
    stopSubtasks();
    return Task::abort();
}

void FlameCreationTask::startUpdate()
{
    auto instance_list = APPLICATION->instances();
    m_explicit_target = !m_target_instance_id.isEmpty();

    InstancePtr instance;
    if (m_explicit_target)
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
    }

    const QString index_path(FS::pathCombine(m_stagingPath, u"manifest.json"_s));

    if (const auto res = Flame::loadManifest(m_pack, index_path); !res)
    {
        setError(tr("Could not understand pack manifest:\n") + res.error());
        finishUpdate(false);
        return;
    }

    if (!m_explicit_target)
    {
        const auto version_id = instance->getManagedPackVersionName();
        const QString version_text =
            !version_id.isEmpty() ? tr(" (version %1)").arg(version_id)
                                  : QString();

        auto info_dialog = CustomMessageBox::selectable(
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
        info_dialog->button(QMessageBox::Ok)
            ->setText(tr("Update existing instance"));
        info_dialog->button(QMessageBox::Abort)
            ->setText(tr("Create new instance"));
        info_dialog->button(QMessageBox::Reset)->setText(tr("Cancel"));
        info_dialog->setEscapeButton(info_dialog->button(QMessageBox::Reset));

        info_dialog->exec();

        if (info_dialog->clickedButton() ==
            info_dialog->button(QMessageBox::Abort))
        {
            finishUpdate(false);
            return;
        }

        if (info_dialog->clickedButton() ==
            info_dialog->button(QMessageBox::Reset))
        {
            m_abort = true;
            finishUpdate(false);
            return;
        }
    }

    const QDir old_instance_dir(instance->instanceRoot());

    const QString old_index_folder(
        FS::pathCombine(old_instance_dir.absolutePath(), u"flame"_s));
    const QString old_index_path(
        FS::pathCombine(old_index_folder, u"manifest.json"_s));

    const QFileInfo old_index_file(old_index_path);
    Flame::Manifest old_pack;
    bool has_old_pack = false;
    if (old_index_file.exists())
    {
        // Treat an unreadable old manifest like a missing one
        if (const auto res = Flame::loadManifest(old_pack, old_index_path); res)
        {
            has_old_pack = true;
        }
        else
        {
            qCWarning(lcModPlatform)
                << "Couldn't read the manifest of the existing instance:"
                << res.error();
        }
    }

    if (has_old_pack)
    {
        auto& old_files = old_pack.files;

        auto& files = m_pack.files;

        // Remove repeated files, we don't need to download them!
        auto file_it = files.begin();
        while (file_it != files.end())
        {
            const auto old_file_it = old_files.constFind(file_it.key());
            // We found a match, but is it a different version?
            if (old_file_it != old_files.constEnd() &&
                old_file_it->fileId == file_it->fileId)
            {
                qCDebug(lcModPlatform)
                    << "Removed file at" << file_it->targetFolder << "with id"
                    << file_it->fileId << "from list of downloads";

                old_files.remove(file_it.key());
                // erase() already moves on to the next file
                file_it = files.erase(file_it);
                continue;
            }

            ++file_it;
        }

        const QDir old_minecraft_dir(instance->gameRoot());

        // We will remove all the previous overrides, to prevent duplicate
        // files!
        // TODO: Currently 'overrides' will always override the stuff on update.
        // How do we preserve unchanged overrides?
        // FIXME: We may want to do something about disabled mods.
        const auto old_overrides =
            Override::readOverrides(u"overrides"_s, old_index_folder);
        for (const auto& entry : old_overrides)
        {
            InstanceTask::schedulePackFileRemoval(
                old_minecraft_dir.absolutePath(), entry, false,
                m_files_to_remove);
        }

        // Resolve removed old files + project folders via FileResolvingTask
        if (!old_files.isEmpty())
        {
            m_old_minecraft_dir = old_minecraft_dir;
            m_instance = instance;
            setTargetInstanceId(instance->id());
            m_mod_id_resolver.reset(new Flame::FileResolvingTask(
                APPLICATION->network(), old_pack, false));
            setStatus(tr("Checking old pack files"));
            setProgressFormat(QString());
            setProgress(0, 0);
            connect(m_mod_id_resolver.get(), &Task::finished, this,
                    &FlameCreationTask::onOldFilesResolved);
            connect(m_mod_id_resolver.get(), &Task::progress, this,
                    &FlameCreationTask::setProgress);
            connect(m_mod_id_resolver.get(), &Task::details, this,
                    &Task::details);
            m_mod_id_resolver->start();
            return;
        }
    }
    else
    {
        // We don't have an old index file, so we may duplicate stuff!
        auto dialog = CustomMessageBox::selectable(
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
    setTargetInstanceId(instance->id());
    qCDebug(lcModPlatform) << "Will override instance!";

    m_instance = instance;

    // We let it go through the creation stage, just with a couple
    // modifications for updating
    finishUpdate(false);
}

void FlameCreationTask::onOldFilesResolved()
{
    auto resolver = std::move(m_mod_id_resolver);
    if (!isRunning())
    {
        return;
    }
    if (m_abort || (resolver && resolver->getState() == Task::State::AbortedByUser))
    {
        m_abort = true;
        finishUpdate(false);
        return;
    }

    if (resolver && resolver->wasSuccessful())
    {
        for (const auto& file : resolver->getResults().files)
        {
            if (file.fileName.isEmpty() || file.targetFolder.isEmpty())
            {
                continue;
            }
            InstanceTask::schedulePackFileRemoval(
                m_old_minecraft_dir.absolutePath(),
                FS::pathCombine(file.targetFolder, file.fileName), true,
                m_files_to_remove);
        }
    }
    else
    {
        qCWarning(lcModPlatform)
            << "Couldn't resolve old CurseForge pack files; continuing update.";
    }

    setOverride(true);
    qCDebug(lcModPlatform) << "Will override instance!";
    finishUpdate(false);
}

void FlameCreationTask::startCreation()
{
    m_metadata_entries.clear();

    const QString parent_folder(FS::pathCombine(m_stagingPath, u"flame"_s));

    const QString index_path(
        FS::pathCombine(m_stagingPath, u"manifest.json"_s));
    if (!m_pack.is_loaded)
    {
        if (const auto res = Flame::loadManifest(m_pack, index_path); !res)
        {
            setError(tr("Could not understand pack manifest:\n") + res.error());
            finishCreation(false);
            return;
        }
    }

    // Keep index file in case we need it some other time (like when
    // changing versions)
    const QString new_index_path(
        FS::pathCombine(parent_folder, u"manifest.json"_s));
    FS::ensureFilePathExists(new_index_path);
    FS::replaceFile(index_path, new_index_path);

    if (!m_pack.overrides.isEmpty())
    {
        const QString override_path =
            FS::pathCombine(m_stagingPath, m_pack.overrides);

        // An override is trying to break the fourth wall, this is bad (usually)
        const QString override_absolute =
            QDir::cleanPath(QFileInfo(override_path).absoluteFilePath());
        const QString staging_absolute =
            QDir::cleanPath(QFileInfo(m_stagingPath).absoluteFilePath());
        if (!FS::isPathInside(m_stagingPath, override_path, true))
        {
            auto warning_dialog = CustomMessageBox::selectable(
                m_parent, tr("Dangerous Path Override!"),
                tr("This pack has an override path located outside of its "
                   "dedicated directory "
                   "(%1). This is DANGEROUS! You should only proceed if you "
                   "are 100% POSITIVE this "
                   "is safe.")
                    .arg(override_absolute),
                QMessageBox::Critical, QMessageBox::Yes | QMessageBox::No);
            warning_dialog->button(QMessageBox::Yes)
                ->setText(tr("I know what I'm doing"));
            warning_dialog->button(QMessageBox::No)->setText(tr("Cancel"));

            warning_dialog->exec();

            if (warning_dialog->clickedButton() ==
                warning_dialog->button(QMessageBox::No))
            {
                finishCreation(false);
                return;
            }

            auto confirm_dialog = CustomMessageBox::selectable(
                m_parent, tr("Are you really sure?!"),
                tr("The override path (%1) is outside of its dedicated "
                   "directory (%2). "
                   "This is a security risk! Are you sure you want to "
                   "continue?")
                    .arg(override_absolute, staging_absolute),
                QMessageBox::Critical, QMessageBox::Yes | QMessageBox::No);
            confirm_dialog->button(QMessageBox::Yes)
                ->setText(tr("Yes, I'm sure"));
            confirm_dialog->button(QMessageBox::No)->setText(tr("Cancel"));

            confirm_dialog->exec();

            if (confirm_dialog->clickedButton() ==
                confirm_dialog->button(QMessageBox::No))
            {
                finishCreation(false);
                return;
            }
        }

        if (QFile::exists(override_path))
        {
            // Create a list of overrides in "overrides.txt" inside flame/
            Override::createOverrides(u"overrides"_s, parent_folder,
                                      override_path);

            const QString minecraft_path = FS::pathCombine(
                m_stagingPath, InstanceTask::gameDirName(
                                   m_instance ? m_instance->get() : nullptr));
            if (!FS::move(override_path, minecraft_path))
            {
                setError(tr("Could not rename the overrides folder:\n") +
                         m_pack.overrides);
                finishCreation(false);
                return;
            }
        }
        else
        {
            logWarning(tr("The specified overrides folder (%1) is missing. "
                          "Maybe the modpack was already used before?")
                           .arg(m_pack.overrides));
        }
    }

    if (!promptForUntrustedMods())
    {
        m_abort = true;
        emitAborted();
        return;
    }

    QString forge_version;
    QString fabric_version;
    QString neoforge_version;
    // TODO: is Quilt relevant here?
    for (const auto& loader : std::as_const(m_pack.minecraft.modLoaders))
    {
        const QStringView id(loader.id);
        if (id.startsWith("forge-"_L1))
        {
            forge_version = id.sliced(6).toString();
            continue;
        }
        if (id.startsWith("fabric-"_L1))
        {
            fabric_version = id.sliced(7).toString();
            continue;
        }
        if (id.startsWith("neoforge-"_L1))
        {
            neoforge_version = id.sliced(9).toString();
            continue;
        }
        logWarning(tr("Unknown mod loader in manifest: %1").arg(id));
    }

    const QString config_path =
        FS::pathCombine(m_stagingPath, u"instance.cfg"_s);
    InstanceTask::copyInstanceConfig(m_instance ? m_instance->get() : nullptr,
                                     m_stagingPath);
    auto instance_settings = std::make_shared<INISettingsObject>(config_path);
    {
        MinecraftInstance instance(m_globalSettings, instance_settings,
                                   m_stagingPath);
        auto minecraft_version = m_pack.minecraft.version;

        // Hack to correct some 'special sauce'...
        if (minecraft_version.endsWith(u'.'))
        {
            while (minecraft_version.endsWith(u'.'))
            {
                minecraft_version.chop(1);
            }
            logWarning(
                tr("Mysterious trailing dots removed from Minecraft version "
                   "while importing pack."));
        }

        auto components = instance.getPackProfile();
        components->buildingFromScratch();
        components->setComponentVersion(u"net.minecraft"_s, minecraft_version,
                                        true);
        if (!forge_version.isEmpty())
        {
            // FIXME: dirty, nasty, hack. Proper solution requires dependency
            // resolution and knowledge of the metadata.
            if (forge_version == "recommended"_L1)
            {
                if (g_forge_map.contains(minecraft_version))
                {
                    forge_version = g_forge_map[minecraft_version];
                }
                else
                {
                    logWarning(tr("Could not map recommended Forge version for "
                                  "Minecraft %1")
                                   .arg(minecraft_version));
                }
            }
            components->setComponentVersion(u"net.minecraftforge"_s,
                                            forge_version);
        }
        if (!fabric_version.isEmpty())
        {
            components->setComponentVersion(u"net.fabricmc.fabric-loader"_s,
                                            fabric_version);
        }
        if (!neoforge_version.isEmpty())
        {
            components->setComponentVersion(u"net.neoforged.neoforge"_s,
                                            neoforge_version);
        }

        if (!m_instance)
        {
            if (m_instIcon != "default"_L1)
            {
                instance.setIconKey(m_instIcon);
            }
            else
            {
                if (m_pack.name.contains("Direwolf20"_L1))
                {
                    instance.setIconKey(u"steve"_s);
                }
                else if (m_pack.name.contains("FTB"_L1) ||
                         m_pack.name.contains("Feed The Beast"_L1))
                {
                    instance.setIconKey(u"ftb_logo"_s);
                }
                else
                {
                    instance.setIconKey(u"flame"_s);
                }
            }
            instance.setName(name());
        }

        const QString jar_mods_path = FS::pathCombine(
            m_stagingPath,
            InstanceTask::gameDirName(m_instance ? m_instance->get() : nullptr),
            u"jarmods"_s);
        const QFileInfo jar_mods_info(jar_mods_path);
        if (jar_mods_info.isDir())
        {
            // install all the jar mods
            qCDebug(lcModPlatform) << "Found jarmods:";
            const QDir jar_mods_dir(jar_mods_path);
            QStringList jar_mods;
            for (const auto& info :
                 jar_mods_dir.entryInfoList(QDir::NoDotAndDotDot | QDir::Files))
            {
                qCDebug(lcModPlatform) << info.fileName();
                jar_mods.push_back(info.absoluteFilePath());
            }
            auto profile = instance.getPackProfile();
            profile->installJarMods(jar_mods);
            // nuke the original files
            FS::deletePath(jar_mods_path);
        }

        instance.setManagedPack(u"flame"_s, effectiveManagedPackID(),
                                m_pack.name, m_managed_version_id,
                                m_pack.version);
        instance.saveNow();
    }

    m_mod_id_resolver.reset(
        new Flame::FileResolvingTask(APPLICATION->network(), m_pack));
    connect(m_mod_id_resolver.get(), &Flame::FileResolvingTask::finished, this,
            &FlameCreationTask::onModIdsResolved);
    connect(m_mod_id_resolver.get(), &Flame::FileResolvingTask::progress, this,
            &FlameCreationTask::setProgress);
    connect(m_mod_id_resolver.get(), &Flame::FileResolvingTask::progressFormat,
            this, &FlameCreationTask::setProgressFormat);
    connect(m_mod_id_resolver.get(), &Flame::FileResolvingTask::status, this,
            &FlameCreationTask::setStatus);
    connect(m_mod_id_resolver.get(), &Flame::FileResolvingTask::details, this,
            &Task::details);

    m_mod_id_resolver->start();
}

void FlameCreationTask::onModIdsResolved()
{
    auto resolver = std::move(m_mod_id_resolver);
    if (!isRunning())
    {
        return;
    }
    if (m_abort || !resolver ||
        resolver->getState() == Task::State::AbortedByUser)
    {
        finishCreation(false);
        return;
    }

    if (resolver->wasSuccessful())
    {
        QString text;
        QList<QUrl> urls;
        for (const auto& result : resolver->getResults().files)
        {
            if (!result.resolved || result.url.isEmpty())
            {
                const QString display_name =
                    !result.targetFolder.isEmpty() &&
                            result.targetFolder != "mods"_L1
                        ? u"%1 (%2)"_s.arg(result.fileName, result.targetFolder)
                        : result.fileName;
                text += u"%1: <a href=\"%2\">%2</a><br/>"_s
                            .arg(display_name.toHtmlEscaped(),
                                 result.websiteUrl.toHtmlEscaped());
                urls.append(QUrl(result.websiteUrl));
            }
        }

        bool should_download = true;
        if (!urls.isEmpty())
        {
            qCWarning(lcModPlatform) << "Blocked mods found, displaying mod list";

            QPointer<FlameCreationTask> self(this);
            QPointer<BlockedModsDialog> message_dialog = new BlockedModsDialog(
                m_parent, tr("Blocked mods found"),
                tr("The following mods were blocked on third party "
                   "launchers.<br/>"
                   "You will need to manually download them and add them to "
                   "the modpack"),
                text, urls);
            message_dialog->setModal(true);

            should_download = message_dialog->exec();
            delete message_dialog;
            if (!self || !isRunning())
            {
                return;
            }
        }

        if (should_download)
        {
            m_mod_id_resolver = std::move(resolver);
            setupDownloadJob();
            return;
        }

        setError(u"Canceled"_s);
        finishCreation(false);
        return;
    }

    if (resolver->getState() == Task::State::Failed)
    {
        setError(tr("Unable to resolve mod IDs:\n") + resolver->failReason());
    }
    finishCreation(false);
}

void FlameCreationTask::setupDownloadJob()
{
    m_unclassified_downloads.clear();
    auto files_job =
        makeUniqueQObjectPtr<NetJob>(tr("Mod download"), APPLICATION->network());
    files_job->setStatusSubject(tr("Downloading"), tr("mod"), tr("mods"));
    const QString game_dir =
        InstanceTask::gameDirName(m_instance ? m_instance->get() : nullptr);
    const QString minecraft_dir = FS::pathCombine(m_stagingPath, game_dir);
    for (const auto& result : m_mod_id_resolver->getResults().files)
    {
        QString filename = result.fileName;
        if (filename.isEmpty())
        {
            continue;
        }
        if (!result.required)
        {
            filename += u".disabled"_s;
        }

        if (!FS::isSafeRelativePath(filename) ||
            !FS::isSafeRelativePath(result.targetFolder))
        {
            qCWarning(lcModPlatform) << "Refusing to download unsafe path:"
                       << result.targetFolder << filename;
            logWarning(tr("Skipped file with unsafe path: %1").arg(filename));
            continue;
        }

        const QString relative_path =
            FS::pathCombine(game_dir, result.targetFolder, filename);
        const auto resolved = FS::resolvePathInside(
            minecraft_dir, FS::pathCombine(result.targetFolder, filename));
        if (!resolved)
        {
            qCWarning(lcModPlatform) << "Refusing to download file outside instance:"
                       << relative_path;
            logWarning(tr("Skipped file outside instance directory: %1")
                           .arg(filename));
            continue;
        }
        const QString path = *resolved;

        // Blocked mods too, the user may have added them by hand
        if (result.type == Flame::File::Type::Mod &&
            result.targetFolder == "mods"_L1)
        {
            m_metadata_entries.append(
                {filename, ModPlatform::Provider::FLAME, {}});
        }

        switch (result.type)
        {
            case Flame::File::Type::Folder:
            {
                logWarning(tr("This 'Folder' may need extracting: %1")
                               .arg(relative_path));
                [[fallthrough]];
            }
            case Flame::File::Type::SingleFile:
            case Flame::File::Type::Mod:
            {
                if (!result.url.isEmpty())
                {
                    if (!result.classResolved &&
                        result.fileName.endsWith(".zip"_L1,
                                                 Qt::CaseInsensitive))
                    {
                        m_unclassified_downloads.append(
                            {result.targetFolder, filename});
                    }
                    qCDebug(lcModPlatform) << "Will download" << result.url << "to" << path;
                    auto download = Net::Download::makeFile(result.url, path);
                    if (result.fileLength > 0)
                    {
                        download->setExpectedSize(result.fileLength);
                    }
                    files_job->addNetAction(std::move(download));
                }
                break;
            }
            case Flame::File::Type::Modpack:
                logWarning(tr("Nesting modpacks in modpacks is not "
                              "implemented, nothing was downloaded: %1")
                               .arg(relative_path));
                break;
            case Flame::File::Type::Cmod2:
            case Flame::File::Type::Ctoc:
            case Flame::File::Type::Unknown:
                logWarning(tr("Unrecognized/unhandled PackageType for: %1")
                               .arg(relative_path));
                break;
        }
    }

    m_mod_id_resolver.reset();
    auto* files_job_ptr = files_job.get();
    m_current_task = std::move(files_job);
    connect(files_job_ptr, &NetJob::finished, this,
            &FlameCreationTask::onFilesJobFinished);
    connect(files_job_ptr, &NetJob::status, this,
            &FlameCreationTask::setStatus);
    connect(files_job_ptr, &NetJob::progress, this,
            &FlameCreationTask::setProgress);
    connect(files_job_ptr, &NetJob::progressFormat, this,
            &FlameCreationTask::setProgressFormat);
    connect(files_job_ptr, &NetJob::details, this, &Task::details);

    m_current_task->start();
}

void FlameCreationTask::reclassifyUnclassifiedDownloads()
{
    if (m_unclassified_downloads.isEmpty())
    {
        return;
    }

    const QString minecraft_dir = FS::pathCombine(
        m_stagingPath,
        InstanceTask::gameDirName(m_instance ? m_instance->get() : nullptr));
    const auto downloads = std::move(m_unclassified_downloads);
    m_unclassified_downloads.clear();

    for (const auto& [folder, filename] : downloads)
    {
        const auto current_path =
            FS::resolvePathInside(minecraft_dir, FS::pathCombine(folder, filename));
        if (!current_path || !QFileInfo::exists(*current_path))
        {
            continue;
        }
        const QString real_folder = targetFolderForContentType(
            classifyInstanceContent(QFileInfo(*current_path)));
        if (real_folder.isEmpty() || real_folder == folder)
        {
            continue;
        }
        const auto destination_path = FS::resolvePathInside(
            minecraft_dir, FS::pathCombine(real_folder, filename));
        if (!destination_path)
        {
            continue;
        }
        qCDebug(lcModPlatform) << "Reclassifying" << filename << "from" << folder
                               << "to" << real_folder;
        if (FS::move(*current_path, *destination_path) &&
            real_folder == "mods"_L1)
        {
            m_metadata_entries.append(
                {filename, ModPlatform::Provider::FLAME, {}});
        }
    }
}

void FlameCreationTask::onFilesJobFinished()
{
    auto job = std::move(m_current_task);
    if (!isRunning())
    {
        return;
    }

    if (job && job->getState() == Task::State::Failed)
    {
        setError(job->failReason());
    }

    if (!job || !job->wasSuccessful() || !getError().isEmpty() || m_abort)
    {
        m_unclassified_downloads.clear();
        m_metadata_entries.clear();
        finishCreation(false);
        return;
    }

    setAbortable(false);
    reclassifyUnclassifiedDownloads();

    if (!APPLICATION->settings()->get(u"ModMetadataDisabled"_s).toBool())
    {
        m_current_task = ModpackMetadata::createTask(
            QDir(FS::pathCombine(m_stagingPath,
                                 InstanceTask::gameDirName(
                                     m_instance ? m_instance->get() : nullptr),
                                 u"mods"_s)),
            m_metadata_entries);
        m_metadata_entries.clear();
        if (m_current_task)
        {
            setStatus(tr("Generating mod metadata"));
            setProgressFormat(QString());
            setProgress(0, 0);
            Q_EMIT details(QString());
            connect(m_current_task.get(), &Task::finished, this,
                    &FlameCreationTask::onMetadataFinished);
            connect(m_current_task.get(), &Task::progress, this,
                    &FlameCreationTask::setProgress);
            connect(m_current_task.get(), &Task::progressFormat, this,
                    &FlameCreationTask::setProgressFormat);
            connect(m_current_task.get(), &Task::status, this,
                    &FlameCreationTask::setStatus);
            connect(m_current_task.get(), &Task::details, this, &Task::details);
            m_current_task->start();
            return;
        }
    }

    m_metadata_entries.clear();
    finalizeCreation();
}

void FlameCreationTask::onMetadataFinished()
{
    auto task = std::move(m_current_task);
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

void FlameCreationTask::finalizeCreation()
{
    // Update information of the already installed instance, if any.
    if (m_instance)
    {
        auto instance = m_instance.value();

        // Only change the name if it didn't use a custom name, so that the
        // previous custom name is preserved, but if we're using the original
        // one, we update the version string. NOTE: This needs to come before
        // the setManagedPack call!
        const QString old_version = instance->getManagedPackVersionName();
        if (!m_explicit_target && !old_version.isEmpty() &&
            instance->name().contains(old_version))
        {
            if (askForChangingInstanceName(m_parent, instance->name(),
                                           name()) ==
                InstanceNameChange::ShouldChange)
            {
                instance->setName(name());
            }
        }

        instance->setManagedPack(u"flame"_s, effectiveManagedPackID(),
                                 m_pack.name, m_managed_version_id,
                                 m_pack.version);
        instance->setManagedPackSource({});
        instance->saveNow();
        QFile::remove(FS::pathCombine(m_stagingPath, u"instance.cfg"_s));
    }

    finishCreation(true);
}

#include "moc_FlameInstanceCreationTask.cpp"
