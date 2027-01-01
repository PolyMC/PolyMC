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
#include "minecraft/mod/Resource.h"

#include "modplatform/helpers/ModpackResolver.h"
#include "modplatform/helpers/OverrideUtils.h"

#include "net/ChecksumValidator.h"
#include "net/Request.h"
#include "net/NetJob.h"

#include "settings/SettingsObject.h"

#include "ui/dialogs/ScrollMessageBox.h"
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

#include <array>
#include <memory>
#include <utility>

using namespace Qt::StringLiterals;

namespace
{

constexpr std::array<std::pair<QLatin1StringView, QLatin1StringView>, 4>
    k_legacy_forge_map = {{
        {"1.2.5"_L1, "3.4.9.171"_L1},
        {"1.4.2"_L1, "6.0.1.355"_L1},
        {"1.4.7"_L1, "6.6.2.534"_L1},
        {"1.5.2"_L1, "7.8.1.737"_L1},
    }};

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
    if (m_instance && m_instance->getManagedPackType() == "flame"_L1)
    {
        return m_instance->getManagedPackID();
    }
    return {};
}

bool FlameCreationTask::promptForUntrustedMods()
{
    if (m_trusted_source)
    {
        return true;
    }

    const QStringList untrusted_mods = ModPlatform::collectBundledModsInStaging(
        m_stagingPath, InstanceTask::gameDirName(m_instance.get()));
    if (untrusted_mods.isEmpty())
    {
        return true;
    }

    m_untrusted_mods.clear();
    m_untrusted_mods.reserve(untrusted_mods.size());
    for (const QString& path : untrusted_mods)
    {
        m_untrusted_mods.append({path, {}});
    }

    if (m_install_policy.isHeadless())
    {
        if (m_install_policy.allow_untrusted_mods)
        {
            return true;
        }
        ModPlatform::ModpackActionRequired action;
        action.kind = ModPlatform::ActionRequiredKind::UntrustedMods;
        action.message =
            tr("Modpack contains bundled mods from an untrusted source.");
        action.untrusted_mods = m_untrusted_mods;
        setActionRequired(std::move(action));
        return false;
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
    if (m_flame_key_task)
    {
        auto task = std::move(m_flame_key_task);
        disconnect(task.get(), nullptr, this, nullptr);
        if (task->isRunning())
        {
            task->abort();
        }
    }
    m_flame_key_for_update = false;
    m_pending_old_pack = {};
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
    requestAbort();
    m_abort = true;
    if (!canAbort())
    {
        return false;
    }

    stopSubtasks();
    return Task::abort();
}

void FlameCreationTask::startUpdate()
{
    auto* instance_list = APPLICATION->instances();
    m_explicit_target = !m_target_instance_id.isEmpty();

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

    const QString index_path(
        FS::pathCombine(m_stagingPath, u"manifest.json"_s));
    if (const auto res = Flame::loadManifest(m_pack, index_path); !res)
    {
        finishUpdate(Unexpected(
            tr("Could not understand pack manifest:\n%1").arg(res.error())));
        return;
    }

    if (!m_explicit_target)
    {
        instance = instance_list->findManagedPackInstance(
            u"flame"_s, m_managed_id, {m_pack.name, originalName()});
        if (!instance)
        {
            finishUpdate(UpdateOutcome::NeedsCreation);
            return;
        }
    }

    if (!m_explicit_target)
    {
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
        const auto old_overrides =
            Override::readOverrides(u"overrides"_s, old_index_folder);
        for (const auto& entry : old_overrides)
        {
            InstanceTask::schedulePackFileRemoval(
                old_minecraft_dir.absolutePath(), entry, m_files_to_remove);
        }

        // Resolve removed old files + project folders via FileResolvingTask
        if (!old_files.isEmpty())
        {
            m_old_minecraft_dir = old_minecraft_dir;
            m_instance = instance;
            setTargetInstanceId(instance->id());
            if (m_install_policy.isHeadless())
            {
                m_pending_old_pack = std::move(old_pack);
                startFlameKeyCheck(true);
                return;
            }
            startOldFilesResolution(old_pack);
            return;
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

void FlameCreationTask::startOldFilesResolution(const Flame::Manifest& old_pack)
{
    m_mod_id_resolver.reset(
        new Flame::FileResolvingTask(APPLICATION->network(), old_pack, false));
    setStatus(tr("Checking old pack files"));
    setProgressFormat(QString());
    setProgress(0, 0);
    connect(m_mod_id_resolver.get(), &Task::finished, this,
            &FlameCreationTask::onOldFilesResolved);
    connect(m_mod_id_resolver.get(), &Task::progress, this,
            &FlameCreationTask::setProgress);
    connect(m_mod_id_resolver.get(), &Task::details, this, &Task::details);
    m_mod_id_resolver->start();
}

void FlameCreationTask::onOldFilesResolved()
{
    auto resolver = std::move(m_mod_id_resolver);
    if (!isRunning())
    {
        return;
    }
    if (m_abort || isAbortRequested() ||
        (resolver && resolver->getState() == Task::State::AbortedByUser))
    {
        m_abort = true;
        emitAborted();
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
                FS::pathCombine(file.targetFolder, file.fileName),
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
    finishUpdate(UpdateOutcome::NeedsCreation);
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
            finishCreation(Unexpected(
                tr("Could not understand pack manifest:\n%1")
                    .arg(res.error())));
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
            if (m_install_policy.isHeadless())
            {
                ModPlatform::ModpackActionRequired action;
                action.kind =
                    ModPlatform::ActionRequiredKind::DangerousOverride;
                action.message =
                    tr("Refusing dangerous override path outside the pack "
                       "directory: %1")
                        .arg(override_absolute);
                setActionRequired(std::move(action));
                finishCreation(Unexpected(m_action_required.message));
                return;
            }

            const QPointer<QMessageBox> warning_dialog =
                CustomMessageBox::selectable(
                    m_parent, tr("Dangerous Path Override!"),
                    tr("This pack has an override path located outside of its "
                       "dedicated directory "
                       "(%1). This is DANGEROUS! You should only proceed if "
                       "you are 100% POSITIVE this "
                       "is safe.")
                        .arg(override_absolute),
                    QMessageBox::Critical, QMessageBox::Yes | QMessageBox::No,
                    QMessageBox::No);
            warning_dialog->button(QMessageBox::Yes)
                ->setText(tr("I know what I'm doing"));
            warning_dialog->button(QMessageBox::No)->setText(tr("Cancel"));

            warning_dialog->exec();

            if (!warning_dialog || warning_dialog->clickedButton() !=
                                       warning_dialog->button(QMessageBox::Yes))
            {
                m_abort = true;
                emitAborted();
                return;
            }

            const QPointer<QMessageBox> confirm_dialog =
                CustomMessageBox::selectable(
                    m_parent, tr("Are you really sure?!"),
                    tr("The override path (%1) is outside of its dedicated "
                       "directory (%2). "
                       "This is a security risk! Are you sure you want to "
                       "continue?")
                        .arg(override_absolute, staging_absolute),
                    QMessageBox::Critical, QMessageBox::Yes | QMessageBox::No,
                    QMessageBox::No);
            confirm_dialog->button(QMessageBox::Yes)
                ->setText(tr("Yes, I'm sure"));
            confirm_dialog->button(QMessageBox::No)->setText(tr("Cancel"));

            confirm_dialog->exec();

            if (!confirm_dialog || confirm_dialog->clickedButton() !=
                                       confirm_dialog->button(QMessageBox::Yes))
            {
                m_abort = true;
                emitAborted();
                return;
            }
        }

        if (QFile::exists(override_path))
        {
            // Create a list of overrides in "overrides.txt" inside flame/
            Override::createOverrides(u"overrides"_s, parent_folder,
                                      override_path);

            const QString minecraft_path = FS::pathCombine(
                m_stagingPath, InstanceTask::gameDirName(m_instance.get()));
            if (!FS::move(override_path, minecraft_path))
            {
                finishCreation(Unexpected(
                    tr("Could not rename the overrides folder:\n%1")
                        .arg(m_pack.overrides)));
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
        if (m_install_policy.isHeadless())
        {
            finishCreation(Unexpected(m_action_required.message));
            return;
        }
        m_abort = true;
        emitAborted();
        return;
    }

    QString forge_version;
    QString fabric_version;
    QString quilt_version;
    QString neoforge_version;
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
        if (id.startsWith("quilt-"_L1))
        {
            quilt_version = id.sliced(6).toString();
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
    InstanceTask::copyInstanceConfig(m_instance.get(), m_stagingPath);
    auto instance_settings = std::make_shared<SettingsObject>(config_path);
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
                bool mapped = false;
                for (const auto& [mc_ver, legacy_forge] : k_legacy_forge_map)
                {
                    if (minecraft_version == mc_ver)
                    {
                        forge_version = QString(legacy_forge);
                        mapped = true;
                        break;
                    }
                }
                if (!mapped)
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
        if (!quilt_version.isEmpty())
        {
            components->setComponentVersion(u"org.quiltmc.quilt-loader"_s,
                                            quilt_version);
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
            m_stagingPath, InstanceTask::gameDirName(m_instance.get()),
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

    if (m_install_policy.isHeadless() && !m_pack.files.isEmpty())
    {
        startFlameKeyCheck(false);
        return;
    }

    startModIdResolution();
}

void FlameCreationTask::startFlameKeyCheck(bool for_update)
{
    m_flame_key_for_update = for_update;
    m_flame_key_task.reset(new ModPlatform::EnsureFlameKeyTask(
        APPLICATION, m_install_policy.fetch_curseforge_key));
    connect(m_flame_key_task.get(), &Task::status, this,
            &FlameCreationTask::setStatus);
    connect(m_flame_key_task.get(), &Task::finished, this,
            &FlameCreationTask::onFlameKeyFinished);
    m_flame_key_task->start();
}

void FlameCreationTask::onFlameKeyFinished()
{
    const bool for_update = m_flame_key_for_update;
    m_flame_key_for_update = false;
    auto* task = m_flame_key_task.release();
    if (task)
    {
        task->disconnect(this);
        task->deleteLater();
    }
    if (!isRunning())
    {
        m_pending_old_pack = {};
        return;
    }
    if (m_abort || isAbortRequested() ||
        (task && task->getState() == Task::State::AbortedByUser))
    {
        m_pending_old_pack = {};
        m_abort = true;
        emitAborted();
        return;
    }
    if (!task || !task->wasSuccessful())
    {
        m_pending_old_pack = {};
        if (task && task->actionRequired().active())
        {
            setActionRequired(task->actionRequired());
        }
        if (task)
        {
            setAuthError(task->wasAuthError());
            setNetworkError(task->wasNetworkError());
        }
        const QString reason = task ? task->failReason()
                                    : tr("No CurseForge API key is available.");
        if (for_update)
        {
            finishUpdate(Unexpected(reason));
        }
        else
        {
            finishCreation(Unexpected(reason));
        }
        return;
    }

    if (for_update)
    {
        Flame::Manifest old_pack = std::move(m_pending_old_pack);
        m_pending_old_pack = {};
        startOldFilesResolution(old_pack);
        return;
    }

    startModIdResolution();
}

void FlameCreationTask::startModIdResolution()
{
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
    if (m_abort || isAbortRequested() || !resolver ||
        resolver->getState() == Task::State::AbortedByUser)
    {
        m_abort = true;
        emitAborted();
        return;
    }

    if (resolver->wasSuccessful())
    {
        QString text;
        QList<QUrl> urls;
        QList<ModPlatform::BlockedModInfo> blocked;
        for (const auto& result : resolver->getResults().files)
        {
            if (!result.resolved || result.url.isEmpty())
            {
                const QString file_label =
                    !result.fileName.isEmpty()
                        ? result.fileName
                        : u"project:%1/file:%2"_s.arg(result.projectId)
                              .arg(result.fileId);
                const QString display_name =
                    !result.targetFolder.isEmpty() &&
                            result.targetFolder != "mods"_L1
                        ? u"%1 (%2)"_s.arg(file_label, result.targetFolder)
                        : file_label;
                blocked.append({file_label, result.websiteUrl,
                                result.targetFolder});
                text += u"%1: <a href=\"%2\">%2</a><br/>"_s.arg(
                    display_name.toHtmlEscaped(),
                    result.websiteUrl.toHtmlEscaped());
                urls.append(QUrl(result.websiteUrl));
            }
        }

        m_blocked_mods = blocked;

        bool should_download = true;
        if (!blocked.isEmpty())
        {
            if (m_install_policy.isHeadless())
            {
                if (!m_install_policy.allow_blocked_mods)
                {
                    ModPlatform::ModpackActionRequired action;
                    action.kind = ModPlatform::ActionRequiredKind::BlockedMods;
                    action.message = tr(
                        "Modpack contains mods blocked from third-party "
                        "downloads.");
                    action.blocked_mods = blocked;
                    setActionRequired(std::move(action));
                    finishCreation(Unexpected(m_action_required.message));
                    return;
                }
            }
            else
            {
                qCWarning(lcModPlatform)
                    << "Blocked mods found, displaying mod list";

                QPointer<FlameCreationTask> self(this);
                QPointer<ScrollMessageBox> message_dialog =
                    new ScrollMessageBox(
                        m_parent, tr("Blocked mods found"),
                        tr("The following mods were blocked on third party "
                           "launchers.<br/>"
                           "You will need to manually download them and add "
                           "them to the modpack"),
                        text, urls);
                message_dialog->setModal(true);

                should_download = message_dialog->exec();
                delete message_dialog;
                if (!self || !isRunning())
                {
                    return;
                }
            }
        }

        if (should_download)
        {
            m_mod_id_resolver = std::move(resolver);
            setupDownloadJob();
            return;
        }

        m_abort = true;
        emitAborted();
        return;
    }

    if (resolver->getState() == Task::State::Failed)
    {
        setNetworkError(true);
    }
    const QString reason =
        resolver->getState() == Task::State::Failed
            ? tr("Unable to resolve mod IDs:\n%1").arg(resolver->failReason())
            : tr("Unable to resolve mod IDs.");
    finishCreation(Unexpected(reason));
}

void FlameCreationTask::setupDownloadJob()
{
    m_unclassified_downloads.clear();
    auto files_job = makeUniqueQObjectPtr<NetJob>(u"Flame::ModDownload"_s,
                                                  APPLICATION->network());
    files_job->setStatusSubject(tr("Downloading"), tr("mod"), tr("mods"));
    const QString game_dir = InstanceTask::gameDirName(m_instance.get());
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
            filename = Resource::withDisabledSuffix(std::move(filename));
        }

        if (!FS::isSafeRelativePath(filename) ||
            !FS::isSafeRelativePath(result.targetFolder))
        {
            qCWarning(lcModPlatform)
                << "Refusing to download unsafe path:" << result.targetFolder
                << filename;
            logWarning(tr("Skipped file with unsafe path: %1").arg(filename));
            continue;
        }

        const QString relative_path =
            FS::pathCombine(game_dir, result.targetFolder, filename);
        const auto resolved = FS::resolvePathInside(
            minecraft_dir, FS::pathCombine(result.targetFolder, filename));
        if (!resolved)
        {
            qCWarning(lcModPlatform)
                << "Refusing to download file outside instance:"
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
                    if (const auto url_res =
                            ModPlatform::validateRemoteModpackUrl(result.url,
                                                                  true);
                        !url_res)
                    {
                        m_unclassified_downloads.clear();
                        m_metadata_entries.clear();
                        m_mod_id_resolver.reset();
                        finishCreation(Unexpected(url_res.error()));
                        return;
                    }
                    if (!result.classResolved &&
                        result.fileName.endsWith(".zip"_L1,
                                                 Qt::CaseInsensitive))
                    {
                        m_unclassified_downloads.append(
                            {result.targetFolder, filename});
                    }
                    qCDebug(lcModPlatform)
                        << "Will download" << result.url << "to" << path;
                    auto download = Net::Request::makeFile(result.url, path);
                    if (result.fileLength > 0)
                    {
                        download->setExpectedSize(result.fileLength);
                    }
                    if (!result.hash.isEmpty())
                    {
                        auto validator = Net::ChecksumValidator::create(
                            result.hashAlgorithm, result.hash);
                        if (!validator)
                        {
                            const QString error =
                                tr("Invalid checksum for %1: %2")
                                    .arg(result.fileName, validator.error());
                            m_unclassified_downloads.clear();
                            m_metadata_entries.clear();
                            m_mod_id_resolver.reset();
                            finishCreation(Unexpected(error));
                            return;
                        }
                        download->addValidator(std::move(validator).value());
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
                qCWarning(lcModPlatform)
                    << "Unrecognized/unhandled PackageType for:"
                    << relative_path;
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

    const QString minecraft_dir =
        FS::pathCombine(m_stagingPath, InstanceTask::gameDirName(m_instance.get()));
    const auto downloads = std::move(m_unclassified_downloads);
    m_unclassified_downloads.clear();

    for (const auto& [folder, filename] : downloads)
    {
        const auto current_path = FS::resolvePathInside(
            minecraft_dir, FS::pathCombine(folder, filename));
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
        qCDebug(lcModPlatform) << "Reclassifying" << filename << "from"
                               << folder << "to" << real_folder;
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

    if (m_abort || isAbortRequested() ||
        (job && job->getState() == Task::State::AbortedByUser))
    {
        m_unclassified_downloads.clear();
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
        m_unclassified_downloads.clear();
        m_metadata_entries.clear();
        finishCreation(Unexpected(job ? job->failReason() : QString()));
        return;
    }

    setAbortable(false);
    reclassifyUnclassifiedDownloads();

    if (!APPLICATION->settings()->get(u"ModMetadataDisabled"_s).toBool())
    {
        m_current_task = ModpackMetadata::createTask(
            QDir(FS::pathCombine(m_stagingPath,
                                 InstanceTask::gameDirName(m_instance.get()),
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
        const QString old_version = m_instance->getManagedPackVersionName();
        m_pending_rename = false;
        if (!m_install_policy.isHeadless() && !m_explicit_target &&
            !old_version.isEmpty() && m_instance->name().contains(old_version))
        {
            QPointer<FlameCreationTask> self(this);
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

void FlameCreationTask::applyPostCommitChanges(MinecraftInstance* target)
{
    if (!target || !m_pending_metadata_update)
    {
        return;
    }
    if (m_pending_rename)
    {
        target->setName(name());
    }
    target->setManagedPack(u"flame"_s, effectiveManagedPackID(), m_pack.name,
                           m_managed_version_id, m_pack.version);
    target->setManagedPackSource({});
}

#include "moc_FlameInstanceCreationTask.cpp"
