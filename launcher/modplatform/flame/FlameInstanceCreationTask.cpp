#include "FlameInstanceCreationTask.h"
#include "Logging.h"

#include "modplatform/flame/FlameAPI.h"
#include "modplatform/flame/PackManifest.h"

#include "Application.h"
#include "Exception.h"
#include "FileSystem.h"
#include "InstanceList.h"
#include "Json.h"

#include "minecraft/MinecraftInstance.h"
#include "minecraft/PackProfile.h"

#include "modplatform/helpers/OverrideUtils.h"

#include "net/Download.h"
#include "net/NetJob.h"

#include "settings/INISettingsObject.h"

#include "ui/dialogs/BlockedModsDialog.h"
#include "ui/dialogs/CustomMessageBox.h"

#include <QAbstractButton>
#include <QDebug>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonParseError>
#include <QList>
#include <QMessageBox>
#include <QPointer>
#include <QRegularExpression>
#include <QUrl>

#include <memory>
#include <utility>

using namespace Qt::StringLiterals;

const static QMap<QString, QString> forgemap = {{u"1.2.5"_s, u"3.4.9.171"_s},
                                                {u"1.4.2"_s, u"6.0.1.355"_s},
                                                {u"1.4.7"_s, u"6.6.2.534"_s},
                                                {u"1.5.2"_s, u"7.8.1.737"_s}};

static const FlameAPI flameInstanceApi;

FlameCreationTask::~FlameCreationTask()
{
    stopSubtasks();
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
    m_old_files_response.reset();
    m_old_files.clear();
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

    // FIXME: How to handle situations when there's more than one install
    // already for a given modpack?
    auto inst = instance_list->getInstanceByManagedName(originalName());

    if (!inst)
    {
        inst = instance_list->getInstanceById(originalName());

        if (!inst)
        {
            finishUpdate(false);
            return;
        }
    }

    QString index_path(FS::pathCombine(m_stagingPath, u"manifest.json"_s));

    try
    {
        Flame::loadManifest(m_pack, index_path);
    }
    catch (const JSONValidationError& e)
    {
        setError(tr("Could not understand pack manifest:\n") + e.cause());
        finishUpdate(false);
        return;
    }

    auto version_id = inst->getManagedPackVersionName();
    auto version_str = !version_id.isEmpty()
                           ? tr(" (version %1)").arg(version_id)
                           : QString();

    auto info = CustomMessageBox::selectable(
        m_parent, tr("Similar modpack was found!"),
        tr("One or more of your instances are from this same modpack%1. Do you "
           "want to create a "
           "separate instance, or update the existing one?\n\nNOTE: Make sure "
           "you made a backup of your important instance data before "
           "updating, as worlds can be corrupted and some configuration may be "
           "lost (due to pack overrides).")
            .arg(version_str),
        QMessageBox::Information,
        QMessageBox::Ok | QMessageBox::Reset | QMessageBox::Abort);
    info->button(QMessageBox::Ok)->setText(tr("Update existing instance"));
    info->button(QMessageBox::Abort)->setText(tr("Create new instance"));
    info->button(QMessageBox::Reset)->setText(tr("Cancel"));
    info->setEscapeButton(info->button(QMessageBox::Reset));

    info->exec();

    if (info->clickedButton() == info->button(QMessageBox::Abort))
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

    QDir old_inst_dir(inst->instanceRoot());

    QString old_index_folder(
        FS::pathCombine(old_inst_dir.absolutePath(), u"flame"_s));
    QString old_index_path(FS::pathCombine(old_index_folder, u"manifest.json"_s));

    QFileInfo old_index_file(old_index_path);
    Flame::Manifest old_pack;
    bool has_old_pack = false;
    if (old_index_file.exists())
    {
        // Treat an unreadable old manifest like a missing one, instead of
        // letting the exception take down the launcher
        try
        {
            Flame::loadManifest(old_pack, old_index_path);
            has_old_pack = true;
        }
        catch (const Exception& e)
        {
            qCWarning(lcModPlatform) << "Couldn't read the manifest of the existing instance:"
                       << e.cause();
        }
    }

    if (has_old_pack)
    {
        auto& old_files = old_pack.files;

        auto& files = m_pack.files;

        // Remove repeated files, we don't need to download them!
        auto files_iterator = files.begin();
        while (files_iterator != files.end())
        {
            auto const& file = files_iterator;

            auto old_file = old_files.find(file.key());
            if (old_file != old_files.end())
            {
                // We found a match, but is it a different version?
                if (old_file->fileId == file->fileId)
                {
                    qCDebug(lcModPlatform)
                        << "Removed file at" << file->targetFolder << "with id"
                        << file->fileId << "from list of downloads";

                    old_files.remove(file.key());
                    // erase() already moves on to the next file
                    files_iterator = files.erase(files_iterator);
                    continue;
                }
            }

            files_iterator++;
        }

        QDir old_minecraft_dir(inst->gameRoot());

        // We will remove all the previous overrides, to prevent duplicate
        // files!
        // TODO: Currently 'overrides' will always override the stuff on update.
        // How do we preserve unchanged overrides?
        // FIXME: We may want to do something about disabled mods.
        auto old_overrides =
            Override::readOverrides(u"overrides"_s, old_index_folder);
        for (const auto& entry : std::as_const(old_overrides))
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

        // Remove remaining old files (we need to do an API request to know
        // which ids are which files...)
        QStringList fileIds;

        for (auto& file : old_files)
        {
            fileIds.append(QString::number(file.fileId));
        }

        if (!fileIds.isEmpty())
        {
            m_old_files = std::move(old_files);
            m_old_minecraft_dir = old_minecraft_dir;
            m_instance = inst;
            m_old_files_response = std::make_shared<QByteArray>();
            m_current_task =
                flameInstanceApi.getFiles(fileIds, m_old_files_response);
            setStatus(tr("Checking old pack files"));
            setProgressFormat(QString());
            setProgress(0, 0);
            connect(m_current_task.get(), &Task::finished, this,
                    &FlameCreationTask::onOldFilesJobFinished);
            connect(m_current_task.get(), &Task::progress, this,
                    &FlameCreationTask::setProgress);
            connect(m_current_task.get(), &Task::details, this, &Task::details);
            m_current_task->start();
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
    qCDebug(lcModPlatform) << "Will override instance!";

    m_instance = inst;

    // We let it go through the creation stage, just with a couple
    // modifications for updating
    finishUpdate(false);
}

void FlameCreationTask::onOldFilesJobFinished()
{
    auto job = std::move(m_current_task);
    auto response = std::move(m_old_files_response);
    auto old_files = std::move(m_old_files);
    m_old_files.clear();

    if (!isRunning())
    {
        return;
    }
    if (m_abort || (job && job->getState() == Task::State::AbortedByUser))
    {
        m_abort = true;
        finishUpdate(false);
        return;
    }

    if (job && job->wasSuccessful() && response)
    {
        onOldFilesResolved(*response, old_files, m_old_minecraft_dir);
    }

    setOverride(true);
    qCDebug(lcModPlatform) << "Will override instance!";
    finishUpdate(false);
}

void FlameCreationTask::onOldFilesResolved(const QByteArray& response,
                                           QMap<int, Flame::File>& files,
                                           const QDir& dir)
{
    // Parse the API response
    QJsonParseError parse_error{};
    auto doc = QJsonDocument::fromJson(response, &parse_error);
    if (parse_error.error != QJsonParseError::NoError)
    {
        qCWarning(lcModPlatform) << "Error while parsing JSON response from "
                      "Flame files task at "
                   << parse_error.offset
                   << " reason: " << parse_error.errorString();
        qCWarning(lcModPlatform) << response;
        return;
    }

    try
    {
        auto entries = Json::requireArray(Json::requireObject(doc), "data");

        for (auto entry : std::as_const(entries))
        {
            auto entry_obj = Json::requireObject(entry);

            Flame::File file;
            // We don't care about blocked mods, we just need local
            // data to delete the file
            file.parseFromObject(entry_obj, false);

            auto id = Json::requireInteger(entry_obj, "id");
            files.insert(id, file);
        }
    }
    catch (Json::JsonException& e)
    {
        qCCritical(lcModPlatform) << e.cause() << e.what();
    }

    // Delete the files
    for (auto& file : files)
    {
        if (file.fileName.isEmpty() || file.targetFolder.isEmpty())
        {
            continue;
        }
        if (!FS::isSafeRelativePath(file.fileName) ||
            !FS::isSafeRelativePath(file.targetFolder))
        {
            qCWarning(lcModPlatform) << "Refusing to schedule unsafe path for removal:"
                       << file.targetFolder << file.fileName;
            continue;
        }

        QString relative_path(
            FS::pathCombine(file.targetFolder, file.fileName));
        const auto resolved =
            FS::resolvePathInside(dir.absolutePath(), relative_path);
        if (!resolved)
        {
            qCWarning(lcModPlatform) << "Refusing to schedule path outside instance for "
                          "removal:"
                       << relative_path;
            continue;
        }
        qCDebug(lcModPlatform) << "Scheduling" << relative_path << "for removal";
        m_files_to_remove.append(*resolved);
    }
}

void FlameCreationTask::startCreation()
{
    m_metadata_entries.clear();

    QString parent_folder(FS::pathCombine(m_stagingPath, u"flame"_s));

    try
    {
        QString index_path(FS::pathCombine(m_stagingPath, u"manifest.json"_s));
        if (!m_pack.is_loaded)
        {
            Flame::loadManifest(m_pack, index_path);
        }

        // Keep index file in case we need it some other time (like when
        // changing versions)
        QString new_index_place(
            FS::pathCombine(parent_folder, u"manifest.json"_s));
        FS::ensureFilePathExists(new_index_place);
        FS::replaceFile(index_path, new_index_place);
    }
    catch (const JSONValidationError& e)
    {
        setError(tr("Could not understand pack manifest:\n") + e.cause());
        finishCreation(false);
        return;
    }

    if (!m_pack.overrides.isEmpty())
    {
        QString overridePath = FS::pathCombine(m_stagingPath, m_pack.overrides);

        // An override is trying to break the fourth wall, this is bad (usually)
        const auto overrideAbsolute =
            QDir::cleanPath(QFileInfo(overridePath).absoluteFilePath());
        const auto stagingAbsolute =
            QDir::cleanPath(QFileInfo(m_stagingPath).absoluteFilePath());
        if (!FS::isPathInside(m_stagingPath, overridePath, true))
        {
            auto warn = CustomMessageBox::selectable(
                m_parent, tr("Dangerous Path Override!"),
                tr("This pack has an override path located outside of its "
                   "dedicated directory "
                   "(%1). This is DANGEROUS! You should only proceed if you "
                   "are 100% POSITIVE this "
                   "is safe.")
                    .arg(overrideAbsolute),
                QMessageBox::Critical, QMessageBox::Yes | QMessageBox::No);
            warn->button(QMessageBox::Yes)
                ->setText(tr("I know what I'm doing"));
            warn->button(QMessageBox::No)->setText(tr("Cancel"));

            warn->exec();

            if (warn->clickedButton() == warn->button(QMessageBox::No))
            {
                finishCreation(false);
                return;
            }

            auto warn2 = CustomMessageBox::selectable(
                m_parent, tr("Are you really sure?!"),
                tr("The override path (%1) is outside of its dedicated "
                   "directory (%2). "
                   "This is a security risk! Are you sure you want to "
                   "continue?")
                    .arg(overrideAbsolute, stagingAbsolute),
                QMessageBox::Critical, QMessageBox::Yes | QMessageBox::No);
            warn2->button(QMessageBox::Yes)->setText(tr("Yes, I'm sure"));
            warn2->button(QMessageBox::No)->setText(tr("Cancel"));

            warn2->exec();

            if (warn2->clickedButton() == warn2->button(QMessageBox::No))
            {
                finishCreation(false);
                return;
            }
        }

        if (QFile::exists(overridePath))
        {
            // Create a list of overrides in "overrides.txt" inside flame/
            Override::createOverrides(u"overrides"_s, parent_folder, overridePath);

            QString mcPath = FS::pathCombine(m_stagingPath, u"minecraft"_s);
            if (!FS::move(overridePath, mcPath))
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

    QString forgeVersion;
    QString fabricVersion;
    QString neoforgeVersion;
    // TODO: is Quilt relevant here?
    for (auto& loader : m_pack.minecraft.modLoaders)
    {
        auto id = loader.id;
        if (id.startsWith(u"forge-"_s))
        {
            id.remove(u"forge-"_s);
            forgeVersion = id;
            continue;
        }
        if (id.startsWith(u"fabric-"_s))
        {
            id.remove(u"fabric-"_s);
            fabricVersion = id;
            continue;
        }
        if (id.startsWith(u"neoforge-"_s))
        {
            id.remove(u"neoforge-"_s);
            neoforgeVersion = id;
            continue;
        }
        logWarning(tr("Unknown mod loader in manifest: %1").arg(id));
    }

    QString configPath = FS::pathCombine(m_stagingPath, u"instance.cfg"_s);
    auto instanceSettings = std::make_shared<INISettingsObject>(configPath);
    {
        MinecraftInstance instance(m_globalSettings, instanceSettings,
                                   m_stagingPath);
        auto mcVersion = m_pack.minecraft.version;

        // Hack to correct some 'special sauce'...
        if (mcVersion.endsWith(u'.'))
        {
            mcVersion.remove(QRegularExpression(u"[.]+$"_s));
            logWarning(
                tr("Mysterious trailing dots removed from Minecraft version "
                   "while importing pack."));
        }

        auto components = instance.getPackProfile();
        components->buildingFromScratch();
        components->setComponentVersion(u"net.minecraft"_s, mcVersion, true);
        if (!forgeVersion.isEmpty())
        {
            // FIXME: dirty, nasty, hack. Proper solution requires dependency
            // resolution and knowledge of the metadata.
            if (forgeVersion == "recommended"_L1)
            {
                if (forgemap.contains(mcVersion))
                {
                    forgeVersion = forgemap[mcVersion];
                }
                else
                {
                    logWarning(tr("Could not map recommended Forge version for "
                                  "Minecraft %1")
                                   .arg(mcVersion));
                }
            }
            components->setComponentVersion(u"net.minecraftforge"_s, forgeVersion);
        }
        if (!fabricVersion.isEmpty())
        {
            components->setComponentVersion(u"net.fabricmc.fabric-loader"_s,
                                            fabricVersion);
        }
        if (!neoforgeVersion.isEmpty())
        {
            components->setComponentVersion(u"net.neoforged.neoforge"_s,
                                            neoforgeVersion);
        }

        if (m_instIcon != "default"_L1)
        {
            instance.setIconKey(m_instIcon);
        }
        else
        {
            if (m_pack.name.contains(u"Direwolf20"_s))
            {
                instance.setIconKey(u"steve"_s);
            }
            else if (m_pack.name.contains(u"FTB"_s) ||
                     m_pack.name.contains(u"Feed The Beast"_s))
            {
                instance.setIconKey(u"ftb_logo"_s);
            }
            else
            {
                instance.setIconKey(u"flame"_s);
            }
        }

        QString jarmodsPath =
            FS::pathCombine(m_stagingPath, u"minecraft"_s, u"jarmods"_s);
        QFileInfo jarmodsInfo(jarmodsPath);
        if (jarmodsInfo.isDir())
        {
            // install all the jar mods
            qCDebug(lcModPlatform) << "Found jarmods:";
            QDir jarmodsDir(jarmodsPath);
            QStringList jarMods;
            for (const auto& info :
                 jarmodsDir.entryInfoList(QDir::NoDotAndDotDot | QDir::Files))
            {
                qCDebug(lcModPlatform) << info.fileName();
                jarMods.push_back(info.absoluteFilePath());
            }
            auto profile = instance.getPackProfile();
            profile->installJarMods(jarMods);
            // nuke the original files
            FS::deletePath(jarmodsPath);
        }

        instance.setManagedPack(u"flame"_s, {}, m_pack.name, {}, m_pack.version);
        instance.setName(name());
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
                text += u"%1: <a href=\"%2\">%2</a><br/>"_s
                            .arg(result.fileName.toHtmlEscaped(),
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
    auto files_job =
        makeUniqueQObjectPtr<NetJob>(tr("Mod download"), APPLICATION->network());
    files_job->setStatusSubject(tr("Downloading"), tr("mod"), tr("mods"));
    const QString minecraftDir = FS::pathCombine(m_stagingPath, u"minecraft"_s);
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

        auto relpath =
            FS::pathCombine(u"minecraft"_s, result.targetFolder, filename);
        const auto resolved = FS::resolvePathInside(
            minecraftDir, FS::pathCombine(result.targetFolder, filename));
        if (!resolved)
        {
            qCWarning(lcModPlatform) << "Refusing to download file outside instance:"
                       << relpath;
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
                logWarning(
                    tr("This 'Folder' may need extracting: %1").arg(relpath));
                [[fallthrough]];
            }
            case Flame::File::Type::SingleFile:
            case Flame::File::Type::Mod:
            {
                if (!result.url.isEmpty())
                {
                    qCDebug(lcModPlatform) << "Will download" << result.url << "to" << path;
                    auto dl = Net::Download::makeFile(result.url, path);
                    if (result.fileLength > 0)
                    {
                        dl->setExpectedSize(result.fileLength);
                    }
                    files_job->addNetAction(std::move(dl));
                }
                break;
            }
            case Flame::File::Type::Modpack:
                logWarning(tr("Nesting modpacks in modpacks is not "
                              "implemented, nothing was downloaded: %1")
                               .arg(relpath));
                break;
            case Flame::File::Type::Cmod2:
            case Flame::File::Type::Ctoc:
            case Flame::File::Type::Unknown:
                logWarning(tr("Unrecognized/unhandled PackageType for: %1")
                               .arg(relpath));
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

    bool did_succeed =
        job && job->wasSuccessful() && getError().isEmpty() && !m_abort;
    if (!did_succeed)
    {
        m_metadata_entries.clear();
        finishCreation(false);
        return;
    }

    setAbortable(false);

    if (!APPLICATION->settings()->get(u"ModMetadataDisabled"_s).toBool())
    {
        m_current_task = ModpackMetadata::createTask(
            QDir(FS::pathCombine(m_stagingPath, u"minecraft"_s, u"mods"_s)),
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
        auto inst = m_instance.value();

        // Only change the name if it didn't use a custom name, so that the
        // previous custom name is preserved, but if we're using the original
        // one, we update the version string. NOTE: This needs to come before
        // the setManagedPack call!
        if (inst->name().contains(inst->getManagedPackVersionName()))
        {
            if (askForChangingInstanceName(m_parent, inst->name(), name()) ==
                InstanceNameChange::ShouldChange)
            {
                inst->setName(name());
            }
        }

        inst->setManagedPack(u"flame"_s, {}, m_pack.name, {}, m_pack.version);
        inst->setManagedPackSource({});
    }

    finishCreation(true);
}

#include "moc_FlameInstanceCreationTask.cpp"
