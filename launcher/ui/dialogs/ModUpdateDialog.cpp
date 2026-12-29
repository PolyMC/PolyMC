#include "ModUpdateDialog.h"
#include "Logging.h"
#include "ChooseProviderDialog.h"
#include "CustomMessageBox.h"
#include "ProgressDialog.h"
#include "ScrollMessageBox.h"
#include "ui_ReviewMessageBox.h"

#include "tasks/ConcurrentTask.h"
#include "tasks/SequentialTask.h"
#include "tasks/Task.h"

#include "minecraft/Component.h"
#include "minecraft/MinecraftInstance.h"
#include "minecraft/PackProfile.h"
#include "minecraft/mod/Mod.h"
#include "minecraft/mod/ModDetails.h"
#include "minecraft/mod/ResourceFolderModel.h"
#include "minecraft/mod/Resource.h"

#include "modplatform/EnsureMetadataTask.h"
#include "modplatform/ResolveDependenciesTask.h"
#include "modplatform/flame/FlameCheckUpdate.h"
#include "modplatform/modrinth/ModrinthCheckUpdate.h"

#include "Markdown.h"
#include "Version.h"
#include "ui/widgets/RemoteTextBrowser.h"

#include <QDebug>
#include <QFontMetrics>
#include <QMap>
#include <QMessageBox>
#include <QSet>
#include <QStringList>
#include <QTextBrowser>
#include <QTreeWidgetItem>
#include <list>
#include <utility>

using namespace Qt::StringLiterals;

namespace
{
std::list<Version> mcVersions(MinecraftInstance* instance)
{
    if (!instance)
    {
        return {};
    }
    auto profile = instance->getPackProfile();
    if (!profile)
    {
        return {};
    }
    auto component = profile->getComponent(u"net.minecraft"_s);
    if (!component)
    {
        return {};
    }
    return {component->getVersion()};
}

ModPlatform::ModLoaderTypes mcLoaders(MinecraftInstance* instance)
{
    if (!instance)
    {
        return {};
    }
    auto profile = instance->getPackProfile();
    if (!profile)
    {
        return {};
    }
    return profile->getModLoaders();
}

// Resources to generate metadata for from one Modrinth source
struct ModrinthMetadataBatch
{
    Modrinth::Source source;
    QList<Resource*> mods;
};

void addToTmp(QMap<QString, ModrinthMetadataBatch>& modrinth,
              QList<Resource*>& flame, Resource* resource,
              ModPlatform::Provider provider, const Modrinth::Source& source)
{
    switch (provider)
    {
        case ModPlatform::Provider::MODRINTH:
        {
            auto& batch = modrinth[source.api_url];
            batch.source = source;
            batch.mods.push_back(resource);
            break;
        }
        case ModPlatform::Provider::FLAME:
            flame.push_back(resource);
            break;
    }
}

QString resourceTypeLabel(ModPlatform::ResourceType type)
{
    switch (type)
    {
        case ModPlatform::Mod:
            return ModUpdateDialog::tr("mod");
        case ModPlatform::ResourcePack:
            return ModUpdateDialog::tr("resource pack");
        case ModPlatform::ShaderPack:
            return ModUpdateDialog::tr("shader pack");
        case ModPlatform::DataPack:
            return ModUpdateDialog::tr("data pack");
    }
    return ModUpdateDialog::tr("pack");
}

QString resourceTypePluralLabel(ModPlatform::ResourceType type)
{
    switch (type)
    {
        case ModPlatform::Mod:
            return ModUpdateDialog::tr("mods");
        case ModPlatform::ResourcePack:
            return ModUpdateDialog::tr("resource packs");
        case ModPlatform::ShaderPack:
            return ModUpdateDialog::tr("shader packs");
        case ModPlatform::DataPack:
            return ModUpdateDialog::tr("data packs");
    }
    return ModUpdateDialog::tr("packs");
}

ModPlatform::Provider next(ModPlatform::Provider provider)
{
    switch (provider)
    {
        case ModPlatform::Provider::MODRINTH:
            return ModPlatform::Provider::FLAME;
        case ModPlatform::Provider::FLAME:
            return ModPlatform::Provider::MODRINTH;
    }

    return ModPlatform::Provider::FLAME;
}
}  // namespace

ModUpdateDialog::ModUpdateDialog(QWidget* parent,
                                 ModPlatform::ResourceType type,
                                 MinecraftInstance* instance,
                                 ResourceFolderModel* model,
                                 QList<Resource*>& candidates, bool update)
    : ReviewMessageBox(parent, u""_s, u""_s),
      m_parent(parent),
      m_mod_model(model),
      m_candidates(candidates),
      m_type(type),
      m_typeString(resourceTypeLabel(type)),
      m_type_plural(resourceTypePluralLabel(type)),
      m_instance(instance),
      m_update_mods(update)
{
    resize(800, 600);

    setWindowTitle(tr("Confirm %1 to update").arg(m_type_plural));

    ui->explainLabel->setText(
        tr("You're about to update the following %1:").arg(m_type_plural));
    ui->onlyCheckedLabel->setText(
        tr("Only %1 with a check will be updated!").arg(m_type_plural));
}

void ModUpdateDialog::checkCandidates()
{
    m_status = CheckStatus::NothingChecked;
    m_checked_count = 0;

    // Ensure mods have valid metadata
    if (!ensureMetadata())
    {
        QMetaObject::invokeMethod(this, &QDialog::reject, Qt::QueuedConnection);
        return;
    }

    do
    {
        const bool has_candidates =
            !m_modrinth_to_update.isEmpty() || !m_flame_to_update.isEmpty();

        // Report failed metadata generation
        if (!m_failed_metadata.empty())
        {
            QString text;
            for (const auto& failed : std::as_const(m_failed_metadata))
            {
                text += tr("Name: %1<br>File name: %2<br>Reason: %3<br><br>")
                            .arg(failed.m_resource->name().toHtmlEscaped(),
                                 failed.m_resource->fileinfo()
                                     .fileName()
                                     .toHtmlEscaped(),
                                 failed.m_reason.toHtmlEscaped());
            }

            const QString prompt =
                has_candidates
                    ? tr("Could not generate metadata for the following %1:"
                         "<br>Do you wish to proceed without them?")
                          .arg(m_type_plural)
                    : tr("Could not generate metadata for the following %1:")
                          .arg(m_type_plural);
            ScrollMessageBox message_dialog(
                m_parent, tr("Metadata generation failed"), prompt, text);
            message_dialog.setModal(true);
            if (message_dialog.exec() == QDialog::Rejected && has_candidates)
            {
                m_status = CheckStatus::Cancelled;
                break;
            }
        }

        if (!has_candidates)
        {
            m_status = CheckStatus::NothingChecked;
            break;
        }

        const auto versions = mcVersions(m_instance);
        const auto loaders = m_type == ModPlatform::Mod
                                 ? mcLoaders(m_instance)
                                 : ModPlatform::ModLoaderTypes();

        SequentialTask check_task(m_parent, tr("Checking for updates"));
        ModrinthCheckUpdate* modrinth_check_task = nullptr;
        FlameCheckUpdate* flame_check_task = nullptr;

        if (!m_modrinth_to_update.empty())
        {
            auto task = makeUniqueQObjectPtr<ModrinthCheckUpdate>(
                m_modrinth_to_update, versions, loaders, m_mod_model, m_type);
            modrinth_check_task = task.get();
            connect(modrinth_check_task, &CheckUpdateTask::checkFailed, this,
                    &ModUpdateDialog::onCheckFailed);
            check_task.addTask(std::move(task));
        }

        if (!m_flame_to_update.empty())
        {
            auto task = makeUniqueQObjectPtr<FlameCheckUpdate>(
                m_flame_to_update, versions, loaders, m_mod_model, m_type);
            flame_check_task = task.get();
            connect(flame_check_task, &CheckUpdateTask::checkFailed, this,
                    &ModUpdateDialog::onCheckFailed);
            check_task.addTask(std::move(task));
        }

        connect(&check_task, &Task::failed, this,
                &ModUpdateDialog::onCheckTaskFailed);

        // Check for updates
        ProgressDialog progress_dialog(m_parent);
        progress_dialog.setSkipButton(true, tr("Abort"));
        progress_dialog.setWindowTitle(tr("Checking for updates"));
        const auto result = progress_dialog.execWithTask(&check_task);

        if (check_task.wasSuccessful())
        {
            const QStringList warnings = check_task.warnings();
            if (warnings.count())
            {
                CustomMessageBox::selectable(m_parent, tr("Warnings"),
                                             warnings.join(u'\n'),
                                             QMessageBox::Warning)
                    ->exec();
            }
        }

        // If the dialog was skipped / some download error happened
        if (result == QDialog::DialogCode::Rejected)
        {
            m_status = CheckStatus::Aborted;
            break;
        }

        m_checked_count =
            m_modrinth_to_update.size() + m_flame_to_update.size();

        // Add found updates for Modrinth
        if (modrinth_check_task)
        {
            auto modrinth_updates = modrinth_check_task->getUpdatable();
            for (auto& updatable : modrinth_updates)
            {
                qCDebug(lcLauncher) << u"Mod %1 has an update available!"_s
                                .arg(updatable.name);

                auto* item = appendMod(updatable);
                m_tasks.emplace(item, std::move(updatable.download));
            }
        }

        // Add found updated for Flame
        if (flame_check_task)
        {
            auto flame_updates = flame_check_task->getUpdatable();
            for (auto& updatable : flame_updates)
            {
                qCDebug(lcLauncher) << u"Mod %1 has an update available!"_s
                                .arg(updatable.name);

                auto* item = appendMod(updatable);
                m_tasks.emplace(item, std::move(updatable.download));
            }
        }

        // Updated mods may need mods that aren't installed yet
        if (!resolveUpdateDependencies())
        {
            m_status = CheckStatus::Cancelled;
            break;
        }

        // Report failed update checking
        QSet<Resource*> failed_resources;
        if (!m_failed_check_update.empty())
        {
            QString text;
            for (const auto& failed : std::as_const(m_failed_check_update))
            {
                failed_resources.insert(failed.m_resource);

                qCDebug(lcLauncher) << failed.m_resource->name()
                                    << " failed to check for updates!";

                text += tr("Name: %1")
                            .arg(failed.m_resource->name().toHtmlEscaped()) +
                        u"<br>"_s;
                if (!failed.m_reason.isEmpty())
                {
                    text +=
                        tr("Reason: %1").arg(failed.m_reason.toHtmlEscaped()) +
                        u"<br>"_s;
                }
                if (!failed.m_recovery_url.isEmpty())
                {
                    const QString escaped_url =
                        failed.m_recovery_url.toString().toHtmlEscaped();
                    //: %1 is the link to download it manually
                    text += tr("Possible solution: Getting the latest version "
                               "manually:<br>%1<br>")
                                .arg(u"<a href=\"%1\">%1</a>"_s
                                         .arg(escaped_url));
                }
                text += u"<br>"_s;
            }

            const bool has_updates = ui->modTreeWidget->topLevelItemCount() > 0;
            const QString prompt =
                has_updates
                    ? tr("Could not check or get the following %1 for updates:"
                         "<br>Do you wish to proceed without them?")
                          .arg(m_type_plural)
                    : tr("Could not check or get the following %1 for updates:")
                          .arg(m_type_plural);
            ScrollMessageBox message_dialog(
                m_parent, tr("Failed to check for updates"), prompt, text);
            message_dialog.setModal(true);
            if (message_dialog.exec() == QDialog::Rejected && has_updates)
            {
                m_status = CheckStatus::Cancelled;
                break;
            }
        }

        // If there's no mod to be updated
        if (ui->modTreeWidget->topLevelItemCount() == 0)
        {
            m_status = m_checked_count > failed_resources.size()
                           ? CheckStatus::UpToDate
                           : CheckStatus::NothingChecked;
        }
        else
        {
            // FIXME: Find a more efficient way of doing this!

            // Sort major items in alphabetical order (also sorts the children
            // unfortunately)
            ui->modTreeWidget->sortItems(0, Qt::SortOrder::AscendingOrder);

            // Re-sort the children
            auto* item = ui->modTreeWidget->topLevelItem(0);
            for (int i = 1; item != nullptr; ++i)
            {
                item->sortChildren(0, Qt::SortOrder::DescendingOrder);
                item = ui->modTreeWidget->topLevelItem(i);
            }
            m_status = CheckStatus::UpdatesAvailable;
        }
    } while (0);

    if (m_status != CheckStatus::UpdatesAvailable)
    {
        QMetaObject::invokeMethod(this, &QDialog::reject, Qt::QueuedConnection);
    }
}

void ModUpdateDialog::onCheckFailed(Resource* resource, QString reason,
                                    QUrl recovery)
{
    m_failed_check_update.append(
        {resource, std::move(reason), std::move(recovery)});
}

void ModUpdateDialog::onCheckTaskFailed(QString reason)
{
    CustomMessageBox::selectable(m_parent, tr("Error"), reason,
                                 QMessageBox::Critical)
        ->exec();
}

// Part 1: Ensure we have a valid metadata
bool ModUpdateDialog::ensureMetadata()
{
    const auto index_dir = indexDir();

    SequentialTask sequence_task(m_parent, tr("Looking for metadata"));

    m_fallback_provider.clear();
    QMap<QString, ModrinthMetadataBatch> modrinth_batches;
    QList<Resource*> flame_mods;

    bool confirm_rest = false;
    bool try_others_rest = false;
    bool skip_rest = false;
    ModPlatform::Provider provider_rest = ModPlatform::Provider::MODRINTH;
    Modrinth::Source source_rest;

    qsizetype unindexed_count = 0;
    for (auto* candidate : std::as_const(m_candidates))
    {
        if (candidate->status() == ModStatus::NoMetadata)
        {
            ++unindexed_count;
        }
    }

    for (auto* candidate : std::as_const(m_candidates))
    {
        if (candidate->status() != ModStatus::NoMetadata)
        {
            onMetadataEnsured(candidate);
            continue;
        }

        if (skip_rest)
        {
            continue;
        }

        if (confirm_rest)
        {
            addToTmp(modrinth_batches, flame_mods, candidate, provider_rest,
                     source_rest);
            if (try_others_rest)
            {
                m_fallback_provider.insert(candidate->internal_id(),
                                           next(provider_rest));
            }
            continue;
        }

        ChooseProviderDialog chooser(m_parent, unindexed_count == 1);
        chooser.setDescription(
            tr("'%1' does not have any metadata yet. We need to generate it in "
               "order to track relevant information on how to update this %2. "
               "To do this, please select a %2 provider which we can use to "
               "check for updates for this %2.")
                .arg(candidate->name(), m_typeString));
        const bool confirmed = chooser.exec() == QDialog::DialogCode::Accepted;

        const auto response = chooser.getResponse();
        if (response.m_cancelled)
        {
            m_status = CheckStatus::Cancelled;
            return false;
        }

        if (response.skip_all)
        {
            skip_rest = true;
        }
        if (response.confirm_all)
        {
            confirm_rest = true;
            provider_rest = response.chosen;
            source_rest = response.source;
            try_others_rest = response.try_others;
        }

        if (confirmed)
        {
            addToTmp(modrinth_batches, flame_mods, candidate, response.chosen,
                     response.source);
            if (response.try_others)
            {
                m_fallback_provider.insert(candidate->internal_id(),
                                           next(response.chosen));
            }
        }
    }

    if (modrinth_batches.isEmpty() && flame_mods.isEmpty())
    {
        return true;
    }

    for (auto& batch : modrinth_batches)
    {
        auto modrinth_task = makeUniqueQObjectPtr<EnsureMetadataTask>(
            batch.mods, index_dir, ModPlatform::Provider::MODRINTH,
            batch.source, m_type);
        connect(modrinth_task.get(), &EnsureMetadataTask::metadataReady, this,
                &ModUpdateDialog::onMetadataEnsured);
        connect(modrinth_task.get(), &EnsureMetadataTask::metadataFailed, this,
                &ModUpdateDialog::onFirstMetadataFailed);

        sequence_task.addTask(modrinth_task->takeHashingTask());
        sequence_task.addTask(std::move(modrinth_task));
    }

    if (!flame_mods.empty())
    {
        auto flame_task = makeUniqueQObjectPtr<EnsureMetadataTask>(
            flame_mods, index_dir, ModPlatform::Provider::FLAME,
            Modrinth::Source{}, m_type);
        connect(flame_task.get(), &EnsureMetadataTask::metadataReady, this,
                &ModUpdateDialog::onMetadataEnsured);
        connect(flame_task.get(), &EnsureMetadataTask::metadataFailed, this,
                &ModUpdateDialog::onFirstMetadataFailed);

        sequence_task.addTask(flame_task->takeHashingTask());
        sequence_task.addTask(std::move(flame_task));
    }

    auto second_try = makeUniqueQObjectPtr<ConcurrentTask>();
    m_second_try_metadata = second_try.get();
    sequence_task.addTask(std::move(second_try));

    ProgressDialog checking_dialog(m_parent);
    checking_dialog.setSkipButton(true, tr("Abort"));
    checking_dialog.setWindowTitle(tr("Generating metadata"));
    const auto metadata_result = checking_dialog.execWithTask(&sequence_task);

    m_second_try_metadata.clear();

    if (metadata_result == QDialog::DialogCode::Rejected)
    {
        m_status = CheckStatus::Aborted;
        return false;
    }

    return true;
}

void ModUpdateDialog::onMetadataEnsured(Resource* resource)
{
    // When the resource is a folder, for instance
    if (!resource->metadata() || !m_update_mods)
    {
        return;
    }

    switch (resource->metadata()->provider)
    {
        case ModPlatform::Provider::MODRINTH:
            m_modrinth_to_update.push_back(resource);
            break;
        case ModPlatform::Provider::FLAME:
            m_flame_to_update.push_back(resource);
            break;
    }
}

void ModUpdateDialog::onFirstMetadataFailed(Resource* resource)
{
    const auto it = m_fallback_provider.constFind(resource->internal_id());
    if (it == m_fallback_provider.cend() || !m_second_try_metadata)
    {
        onMetadataFailed(resource);
        return;
    }

    auto task = makeUniqueQObjectPtr<EnsureMetadataTask>(
        resource, indexDir(), *it, Modrinth::Source{}, m_type);
    connect(task.get(), &EnsureMetadataTask::metadataReady, this,
            &ModUpdateDialog::onMetadataEnsured);
    connect(task.get(), &EnsureMetadataTask::metadataFailed, this,
            &ModUpdateDialog::onMetadataFailed);

    m_second_try_metadata->addTask(std::move(task));
}

void ModUpdateDialog::onMetadataFailed(Resource* resource)
{
    const QString reason{
        tr("Couldn't find a valid version on the selected %1 provider(s)")
            .arg(m_typeString)};

    m_failed_metadata.append({resource, reason});
}

QTreeWidgetItem* ModUpdateDialog::appendMod(
    const CheckUpdateTask::UpdatableMod& info)
{
    auto* item_top = new QTreeWidgetItem(ui->modTreeWidget);
    item_top->setCheckState(0, Qt::CheckState::Checked);
    item_top->setText(0, info.name);
    item_top->setExpanded(true);

    auto* provider_item = new QTreeWidgetItem(item_top);
    provider_item->setText(
        0, tr("Provider: %1")
               .arg(info.source_name.isEmpty()
                        ? ModPlatform::ProviderCapabilities::readableName(
                              info.provider)
                        : info.source_name));

    if (!info.required_by.isEmpty())
    {
        auto* required_by_item = new QTreeWidgetItem(item_top);
        required_by_item->setText(0,
                                  tr("Required by: %1").arg(info.required_by));
    }

    auto* old_version_item = new QTreeWidgetItem(item_top);
    old_version_item->setText(
        0, tr("Old version: %1")
               .arg(info.old_version.isEmpty() ? tr("Not installed")
                                               : info.old_version));

    auto* new_version_item = new QTreeWidgetItem(item_top);
    new_version_item->setText(0, tr("New version: %1").arg(info.new_version));

    // New dependencies may not come with one
    if (!info.changelog.isEmpty())
    {
        auto* changelog_item = new QTreeWidgetItem(item_top);
        changelog_item->setText(0, tr("Changelog of the latest version"));

        auto* changelog = new QTreeWidgetItem(changelog_item);
        auto* changelog_area = new RemoteTextBrowser();

        switch (info.provider)
        {
            case ModPlatform::Provider::MODRINTH:
                changelog_area->setHtml(
                    Markdown::toHtml(info.changelog.toUtf8()));
                break;
            case ModPlatform::Provider::FLAME:
                changelog_area->setHtml(Markdown::lowerHtml(info.changelog));
                break;
        }

        changelog_area->setLineWrapMode(QTextBrowser::LineWrapMode::NoWrap);
        changelog_area->setVerticalScrollBarPolicy(
            Qt::ScrollBarPolicy::ScrollBarAsNeeded);

        // HACK: Is there a better way of achieving this?
        const auto font_height = QFontMetrics(changelog_area->font()).height();
        changelog_area->setMaximumHeight(
            (changelog_area->toPlainText().count(u'\n') + 2) * font_height);

        ui->modTreeWidget->setItemWidget(changelog, 0, changelog_area);
    }

    return item_top;
}

bool ModUpdateDialog::resolveUpdateDependencies()
{
    if (m_type != ModPlatform::Mod)
    {
        return true;
    }
    if (!m_mod_model || m_mod_model->kind() != ResourceFolderModel::Kind::Mod)
    {
        return true;
    }

    QList<ResolveDependenciesTask::Selected> selected;
    for (const auto& [item, task] : m_tasks)
    {
        selected.append({task->getPack(), task->getVersion()});
    }
    if (selected.isEmpty())
    {
        return true;
    }

    ResolveDependenciesTask task(selected, m_instance, m_mod_model->allMods());
    ProgressDialog progress_dialog(m_parent);
    progress_dialog.setSkipButton(true, tr("Skip"));
    progress_dialog.execWithTask(&task);

    for (const auto& dependency : task.resolved())
    {
        bool already_added = false;
        for (const auto& [item, download_task] : m_tasks)
        {
            if (item->text(0) == dependency.pack.name)
            {
                already_added = true;
                break;
            }
        }
        if (already_added)
        {
            continue;
        }

        auto download = makeUniqueQObjectPtr<ModDownloadTask>(
            dependency.pack, dependency.version, m_mod_model);
        const QString version = dependency.version.version_number.isEmpty()
                                    ? dependency.version.version
                                    : dependency.version.version_number;
        CheckUpdateTask::UpdatableMod info(
            dependency.pack.name, {}, {}, version, dependency.version.changelog,
            dependency.pack.provider, std::move(download));
        info.required_by = dependency.required_by;
        if (!dependency.pack.apiUrl.isEmpty())
        {
            const auto source = Modrinth::findSource(dependency.pack.apiUrl);
            info.source_name =
                source ? source->displayName() : dependency.pack.apiUrl;
        }

        auto* item = appendMod(info);
        m_tasks.emplace(item, std::move(info.download));
    }

    if (task.unresolved().isEmpty())
    {
        return true;
    }

    ScrollMessageBox message_dialog(
        m_parent, tr("Missing dependencies"),
        tr("The updates require the following dependencies, which could not "
           "be downloaded automatically and may need to be installed "
           "manually.<br>Do you want to continue?"),
        task.unresolvedText());
    message_dialog.setModal(true);
    return message_dialog.exec() != QDialog::Rejected;
}

std::vector<unique_qobject_ptr<ModDownloadTask>> ModUpdateDialog::getTasks()
{
    std::vector<unique_qobject_ptr<ModDownloadTask>> tasks;

    auto* item = ui->modTreeWidget->topLevelItem(0);

    for (int i = 1; item != nullptr; ++i)
    {
        if (item->checkState(0) == Qt::CheckState::Checked)
        {
            auto it = m_tasks.find(item);
            if (it != m_tasks.end())
            {
                tasks.push_back(std::move(it->second));
                m_tasks.erase(it);
            }
        }

        item = ui->modTreeWidget->topLevelItem(i);
    }

    return tasks;
}

#include "moc_ModUpdateDialog.cpp"
