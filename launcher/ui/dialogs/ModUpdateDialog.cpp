#include "ModUpdateDialog.h"
#include "ChooseProviderDialog.h"
#include "CustomMessageBox.h"
#include "ProgressDialog.h"
#include "ScrollMessageBox.h"
#include "ui_ReviewMessageBox.h"

#include "tasks/ConcurrentTask.h"
#include "tasks/SequentialTask.h"
#include "tasks/Task.h"

#include "minecraft/MinecraftInstance.h"
#include "minecraft/PackProfile.h"
#include "minecraft/mod/Mod.h"
#include "minecraft/mod/ModDetails.h"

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
#include <QRegularExpression>
#include <QStringList>
#include <QTextBrowser>
#include <QTreeWidgetItem>
#include <list>
#include <utility>

static ModPlatform::ProviderCapabilities UpdateDialogProviderCaps;

static std::list<Version> mcVersions(BaseInstance* inst)
{
    auto* mc = dynamic_cast<MinecraftInstance*>(inst);
    if (!mc)
    {
        return {};
    }
    auto profile = mc->getPackProfile();
    if (!profile)
    {
        return {};
    }
    auto component = profile->getComponent("net.minecraft");
    if (!component)
    {
        return {};
    }
    return {component->getVersion()};
}

static ModAPI::ModLoaderTypes mcLoaders(BaseInstance* inst)
{
    auto* mc = dynamic_cast<MinecraftInstance*>(inst);
    if (!mc)
    {
        return {};
    }
    auto profile = mc->getPackProfile();
    if (!profile)
    {
        return {};
    }
    return profile->getModLoaders();
}

namespace
{
// Mods to generate metadata for from one Modrinth source
struct ModrinthMetadataBatch
{
    Modrinth::Source source;
    QList<Mod*> mods;
};

void addToTmp(QMap<QString, ModrinthMetadataBatch>& modrinth,
              QList<Mod*>& flame, Mod* mod, ModPlatform::Provider provider,
              const Modrinth::Source& source)
{
    switch (provider)
    {
        case ModPlatform::Provider::MODRINTH:
        {
            auto& batch = modrinth[source.api_url];
            batch.source = source;
            batch.mods.push_back(mod);
            break;
        }
        case ModPlatform::Provider::FLAME:
            flame.push_back(mod);
            break;
    }
}

ModPlatform::Provider next(ModPlatform::Provider p)
{
    switch (p)
    {
        case ModPlatform::Provider::MODRINTH:
            return ModPlatform::Provider::FLAME;
        case ModPlatform::Provider::FLAME:
            return ModPlatform::Provider::MODRINTH;
    }

    return ModPlatform::Provider::FLAME;
}
}  // namespace

ModUpdateDialog::ModUpdateDialog(QWidget* parent, ModAPI::ResourceType type,
                                 BaseInstance* instance,
                                 const std::shared_ptr<ModFolderModel> mods,
                                 QList<Mod*>& search_for, bool update_mods)
    : ReviewMessageBox(parent, "", ""),
      m_parent(parent),
      m_mod_model(mods),
      m_candidates(search_for),
      m_type(type),
      m_typeString(m_type == ModAPI::Mod ? tr("mod") : tr("pack")),
      m_instance(instance),
      m_update_mods(update_mods)
{
    ReviewMessageBox::setGeometry(0, 0, 800, 600);

    setWindowTitle(tr("Confirm %1s to update").arg(m_typeString));

    ui->explainLabel->setText(
        tr("You're about to update the following %1s:").arg(m_typeString));
    ui->onlyCheckedLabel->setText(
        tr("Only %1s with a check will be updated!").arg(m_typeString));
}

ModUpdateDialog::~ModUpdateDialog()
{
    qDeleteAll(m_tasks);
}

void ModUpdateDialog::checkCandidates()
{
    // Ensure mods have valid metadata
    auto went_well = ensureMetadata();
    if (!went_well)
    {
        m_aborted = true;
        return;
    }

    do
    {
        // Report failed metadata generation
        if (!m_failed_metadata.empty())
        {
            QString text;
            for (const auto& failed : std::as_const(m_failed_metadata))
            {
                const auto& mod = std::get<0>(failed);
                const auto& reason = std::get<1>(failed);
                text +=
                    tr("Name: %1<br>File name: %2<br>Reason: %3<br><br>")
                        .arg(mod->name().toHtmlEscaped(),
                             mod->fileinfo().fileName().toHtmlEscaped(),
                             reason.toHtmlEscaped());
            }

            ScrollMessageBox message_dialog(
                m_parent, tr("Metadata generation failed"),
                tr("Could not generate metadata for the following %1s:<br>"
                   "Do you wish to proceed without them?")
                    .arg(m_typeString),
                text);
            message_dialog.setModal(true);
            if (message_dialog.exec() == QDialog::Rejected)
            {
                m_aborted = true;
                break;
            }
        }

        auto versions = mcVersions(m_instance);
        auto loaders = mcLoaders(m_instance);

        SequentialTask check_task(m_parent, tr("Checking for updates"));
        shared_qobject_ptr<ModrinthCheckUpdate> modrinth_check_task;
        shared_qobject_ptr<FlameCheckUpdate> flame_check_task;

        if (!m_modrinth_to_update.empty())
        {
            modrinth_check_task.reset(new ModrinthCheckUpdate(
                m_modrinth_to_update, versions, loaders, m_mod_model));
            connect(modrinth_check_task.get(), &CheckUpdateTask::checkFailed,
                    this, &ModUpdateDialog::onCheckFailed);
            check_task.addTask(modrinth_check_task);
        }

        if (!m_flame_to_update.empty())
        {
            flame_check_task.reset(new FlameCheckUpdate(
                m_flame_to_update, versions, loaders, m_mod_model));
            connect(flame_check_task.get(), &CheckUpdateTask::checkFailed, this,
                    &ModUpdateDialog::onCheckFailed);
            check_task.addTask(flame_check_task);
        }

        connect(&check_task, &Task::failed, this,
                &ModUpdateDialog::onCheckTaskFailed);

        // Check for updates
        ProgressDialog progress_dialog(m_parent);
        progress_dialog.setSkipButton(true, tr("Abort"));
        progress_dialog.setWindowTitle(tr("Checking for updates..."));
        auto ret = progress_dialog.execWithTask(&check_task);

        if (check_task.wasSuccessful())
        {
            QStringList warnings = check_task.warnings();
            if (warnings.count())
            {
                CustomMessageBox::selectable(m_parent, tr("Warnings"),
                                             warnings.join('\n'),
                                             QMessageBox::Warning)
                    ->exec();
            }
        }

        // If the dialog was skipped / some download error happened
        if (ret == QDialog::DialogCode::Rejected)
        {
            if (modrinth_check_task)
            {
                auto modrinth_updates = modrinth_check_task->getUpdatable();
                for (auto& updatable : modrinth_updates)
                {
                    delete updatable.download;
                }
            }
            if (flame_check_task)
            {
                auto flame_updates = flame_check_task->getUpdatable();
                for (auto& updatable : flame_updates)
                {
                    delete updatable.download;
                }
            }
            m_aborted = true;
            break;
        }

        // Add found updates for Modrinth
        if (modrinth_check_task)
        {
            auto modrinth_updates = modrinth_check_task->getUpdatable();
            for (auto& updatable : modrinth_updates)
            {
                qDebug() << QString("Mod %1 has an update available!")
                                .arg(updatable.name);

                auto* item = appendMod(updatable);
                m_tasks.insert(item, updatable.download);
            }
        }

        // Add found updated for Flame
        if (flame_check_task)
        {
            auto flame_updates = flame_check_task->getUpdatable();
            for (auto& updatable : flame_updates)
            {
                qDebug() << QString("Mod %1 has an update available!")
                                .arg(updatable.name);

                auto* item = appendMod(updatable);
                m_tasks.insert(item, updatable.download);
            }
        }

        // Updated mods may need mods that aren't installed yet
        if (!resolveUpdateDependencies())
        {
            m_aborted = true;
            break;
        }

        // Report failed update checking
        if (!m_failed_check_update.empty())
        {
            QString text;
            for (const auto& failed : std::as_const(m_failed_check_update))
            {
                const auto& mod = std::get<0>(failed);
                const auto& reason = std::get<1>(failed);
                const auto& recover_url = std::get<2>(failed);

                qDebug() << mod->name() << " failed to check for updates!";

                text +=
                    tr("Mod name: %1").arg(mod->name().toHtmlEscaped()) +
                    "<br>";
                if (!reason.isEmpty())
                {
                    text +=
                        tr("Reason: %1").arg(reason.toHtmlEscaped()) + "<br>";
                }
                if (!recover_url.isEmpty())
                {
                    auto escapedUrl = recover_url.toString().toHtmlEscaped();
                    //: %1 is the link to download it manually
                    text += tr("Possible solution: Getting the latest version "
                               "manually:<br>%1<br>")
                                .arg(QString("<a href=\"%1\">%1</a>")
                                         .arg(escapedUrl));
                }
                text += "<br>";
            }

            ScrollMessageBox message_dialog(
                m_parent, tr("Failed to check for updates"),
                tr("Could not check or get the following %1s for updates:<br>"
                   "Do you wish to proceed without them?")
                    .arg(m_typeString),
                text);
            message_dialog.setModal(true);
            if (message_dialog.exec() == QDialog::Rejected)
            {
                m_aborted = true;
                break;
            }
        }

        // If there's no mod to be updated
        if (ui->modTreeWidget->topLevelItemCount() == 0)
        {
            m_no_updates = true;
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
        }
    } while (0);

    if (m_aborted || m_no_updates)
    {
        QMetaObject::invokeMethod(this, "reject", Qt::QueuedConnection);
    }
}

void ModUpdateDialog::onCheckFailed(Mod* mod, QString reason, QUrl recovery)
{
    m_failed_check_update.append({mod, reason, recovery});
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
    auto index_dir = indexDir();

    SequentialTask seq(m_parent, tr("Looking for metadata"));

    m_fallback_provider.clear();
    QMap<QString, ModrinthMetadataBatch> modrinth_tmp;
    QList<Mod*> flame_tmp;

    bool confirm_rest = false;
    bool try_others_rest = false;
    bool skip_rest = false;
    ModPlatform::Provider provider_rest = ModPlatform::Provider::MODRINTH;
    Modrinth::Source source_rest;

    for (auto candidate : std::as_const(m_candidates))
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
            addToTmp(modrinth_tmp, flame_tmp, candidate, provider_rest,
                     source_rest);
            if (try_others_rest)
            {
                m_fallback_provider.insert(candidate->internal_id(),
                                           next(provider_rest));
            }
            continue;
        }

        ChooseProviderDialog chooser(m_parent);
        chooser.setDescription(
            tr("'%1' does not have any metadata yet. We need to generate it in "
               "order to track relevant information on how to update this %2. "
               "To do this, please select a %2 provider which we can use to "
               "check for updates for this %2.")
                .arg(candidate->name(), m_typeString));
        auto confirmed = chooser.exec() == QDialog::DialogCode::Accepted;

        auto response = chooser.getResponse();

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
            addToTmp(modrinth_tmp, flame_tmp, candidate, response.chosen,
                     response.source);
            if (response.try_others)
            {
                m_fallback_provider.insert(candidate->internal_id(),
                                           next(response.chosen));
            }
        }
    }

    for (auto& batch : modrinth_tmp)
    {
        auto* modrinth_task = new EnsureMetadataTask(
            batch.mods, index_dir, ModPlatform::Provider::MODRINTH,
            batch.source);
        connect(modrinth_task, &EnsureMetadataTask::metadataReady, this,
                &ModUpdateDialog::onMetadataEnsured);
        connect(modrinth_task, &EnsureMetadataTask::metadataFailed, this,
                &ModUpdateDialog::onFirstMetadataFailed);

        if (modrinth_task->getHashingTask())
        {
            seq.addTask(modrinth_task->getHashingTask());
        }

        seq.addTask(modrinth_task);
    }

    if (!flame_tmp.empty())
    {
        auto* flame_task = new EnsureMetadataTask(flame_tmp, index_dir,
                                                  ModPlatform::Provider::FLAME);
        connect(flame_task, &EnsureMetadataTask::metadataReady, this,
                &ModUpdateDialog::onMetadataEnsured);
        connect(flame_task, &EnsureMetadataTask::metadataFailed, this,
                &ModUpdateDialog::onFirstMetadataFailed);

        if (flame_task->getHashingTask())
        {
            seq.addTask(flame_task->getHashingTask());
        }

        seq.addTask(flame_task);
    }

    m_second_try_metadata.reset(new ConcurrentTask());
    seq.addTask(m_second_try_metadata);

    ProgressDialog checking_dialog(m_parent);
    checking_dialog.setSkipButton(true, tr("Abort"));
    checking_dialog.setWindowTitle(tr("Generating metadata..."));
    auto ret_metadata = checking_dialog.execWithTask(&seq);

    m_second_try_metadata.reset();

    return (ret_metadata != QDialog::DialogCode::Rejected);
}

void ModUpdateDialog::onMetadataEnsured(Mod* mod)
{
    // When the mod is a folder, for instance
    if (!mod->metadata() || !m_update_mods)
    {
        return;
    }

    switch (mod->metadata()->provider)
    {
        case ModPlatform::Provider::MODRINTH:
            m_modrinth_to_update.push_back(mod);
            break;
        case ModPlatform::Provider::FLAME:
            m_flame_to_update.push_back(mod);
            break;
    }
}

void ModUpdateDialog::onFirstMetadataFailed(Mod* mod)
{
    auto it = m_fallback_provider.constFind(mod->internal_id());
    if (it == m_fallback_provider.cend() || !m_second_try_metadata)
    {
        onMetadataFailed(mod);
        return;
    }

    auto* task = new EnsureMetadataTask(mod, indexDir(), *it);
    connect(task, &EnsureMetadataTask::metadataReady, this,
            &ModUpdateDialog::onMetadataEnsured);
    connect(task, &EnsureMetadataTask::metadataFailed, this,
            &ModUpdateDialog::onMetadataFailed);

    m_second_try_metadata->addTask(task);
}

void ModUpdateDialog::onMetadataFailed(Mod* mod)
{
    QString reason{
        tr("Couldn't find a valid version on the selected %1 provider(s)")
            .arg(m_typeString)};

    m_failed_metadata.append({mod, reason});
}

QTreeWidgetItem* ModUpdateDialog::appendMod(
    CheckUpdateTask::UpdatableMod const& info)
{
    auto item_top = new QTreeWidgetItem(ui->modTreeWidget);
    item_top->setCheckState(0, Qt::CheckState::Checked);
    item_top->setText(0, info.name);
    item_top->setExpanded(true);

    auto provider_item = new QTreeWidgetItem(item_top);
    provider_item->setText(
        0, tr("Provider: %1")
               .arg(info.source_name.isEmpty()
                        ? UpdateDialogProviderCaps.readableName(info.provider)
                        : info.source_name));

    if (!info.required_by.isEmpty())
    {
        auto required_by_item = new QTreeWidgetItem(item_top);
        required_by_item->setText(0,
                                  tr("Required by: %1").arg(info.required_by));
    }

    auto old_version_item = new QTreeWidgetItem(item_top);
    old_version_item->setText(
        0, tr("Old version: %1")
               .arg(info.old_version.isEmpty() ? tr("Not installed")
                                               : info.old_version));

    auto new_version_item = new QTreeWidgetItem(item_top);
    new_version_item->setText(0, tr("New version: %1").arg(info.new_version));

    // New dependencies may not come with one
    if (!info.changelog.isEmpty())
    {
        auto changelog_item = new QTreeWidgetItem(item_top);
        changelog_item->setText(0, tr("Changelog of the latest version"));

        auto changelog = new QTreeWidgetItem(changelog_item);
        auto changelog_area = new RemoteTextBrowser();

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
        auto font_height = QFontMetrics(changelog_area->font()).height();
        changelog_area->setMaximumHeight((changelog_area->toPlainText().count(
                                              QRegularExpression("\n|<br>")) +
                                          2) *
                                         font_height);

        ui->modTreeWidget->setItemWidget(changelog, 0, changelog_area);
    }

    return item_top;
}

bool ModUpdateDialog::resolveUpdateDependencies()
{
    QList<ResolveDependenciesTask::Selected> selected;
    for (auto* task : std::as_const(m_tasks))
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
        for (auto it = m_tasks.cbegin(); it != m_tasks.cend(); ++it)
        {
            if (it.key()->text(0) == dependency.pack.name)
            {
                already_added = true;
                break;
            }
        }
        if (already_added)
        {
            continue;
        }

        auto* download = new ModDownloadTask(dependency.pack,
                                             dependency.version, m_mod_model);
        auto version = dependency.version.version_number.isEmpty()
                           ? dependency.version.version
                           : dependency.version.version_number;
        CheckUpdateTask::UpdatableMod info(
            dependency.pack.name, {}, {}, version, dependency.version.changelog,
            dependency.pack.provider, download);
        info.required_by = dependency.required_by;
        if (!dependency.pack.apiUrl.isEmpty())
        {
            auto source = Modrinth::findSource(dependency.pack.apiUrl);
            info.source_name =
                source ? source->displayName() : dependency.pack.apiUrl;
        }

        auto* item = appendMod(info);
        m_tasks.insert(item, download);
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

const QList<ModDownloadTask*> ModUpdateDialog::getTasks()
{
    QList<ModDownloadTask*> list;

    auto* item = ui->modTreeWidget->topLevelItem(0);

    for (int i = 1; item != nullptr; ++i)
    {
        if (item->checkState(0) == Qt::CheckState::Checked)
        {
            if (auto* task = m_tasks.take(item))
            {
                list.push_back(task);
            }
        }

        item = ui->modTreeWidget->topLevelItem(i);
    }

    return list;
}

#include "moc_ModUpdateDialog.cpp"
