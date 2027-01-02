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

#include "ExternalResourcesPage.h"
#include "ui_ExternalResourcesPage.h"

#include "Application.h"
#include "DesktopServices.h"
#include "Logging.h"
#include "minecraft/Component.h"
#include "minecraft/PackProfile.h"
#include "minecraft/ParseUtils.h"
#include "minecraft/mod/MetadataHandler.h"
#include "minecraft/mod/Mod.h"
#include "minecraft/mod/Resource.h"
#include "minecraft/mod/ResourceFolderModel.h"
#include "modplatform/ModAPI.h"
#include "modplatform/modrinth/ModrinthSource.h"
#include "tasks/ConcurrentTask.h"
#include "ui/GuiUtil.h"
#include "ui/dialogs/CustomMessageBox.h"
#include "ui/dialogs/ModDownloadDialog.h"
#include "ui/dialogs/ModUpdateDialog.h"
#include "ui/dialogs/ProgressDialog.h"
#include "ui/pages/modplatform/modrinth/ModrinthSourceIcons.h"
#include "ui/widgets/ModListView.h"

#include <QAction>
#include <QCoreApplication>
#include <QDir>
#include <QEvent>
#include <QFileInfo>
#include <QIcon>
#include <QItemSelectionModel>
#include <QKeyEvent>
#include <QLineEdit>
#include <QMenu>
#include <QMessageBox>
#include <QPointer>
#include <QStyledItemDelegate>
#include <QWidget>

#include <utility>

using namespace Qt::StringLiterals;

namespace
{
class ResourceIconDelegate final : public QStyledItemDelegate
{
public:
    using QStyledItemDelegate::QStyledItemDelegate;

protected:
    void initStyleOption(QStyleOptionViewItem* option,
                         const QModelIndex& index) const override
    {
        QStyledItemDelegate::initStyleOption(option, index);
        const QVariant decoration = index.data(Qt::DecorationRole);
        if (decoration.userType() != QMetaType::QString)
        {
            return;
        }
        const QString key = decoration.toString();
        QIcon icon;
        if (key.startsWith("modrinth-source:"_L1))
        {
            const QString api_url = key.sliced(16);
            auto source = Modrinth::findSource(api_url);
            if (!source)
            {
                source = Modrinth::Source();
                source->api_url = api_url;
            }
            icon = Modrinth::sourceIcon(*source);
        }
        else if (key == "modrinth"_L1)
        {
            icon = Modrinth::sourceIcon(Modrinth::officialSource());
        }
        else if (!key.isEmpty())
        {
            icon = APPLICATION->getThemedIcon(key);
        }
        if (!icon.isNull())
        {
            option->features |= QStyleOptionViewItem::HasDecoration;
            option->icon = icon;
        }
    }
};

QString pluralLabel(ModPlatform::ResourceType type)
{
    switch (type)
    {
        case ModPlatform::Mod:
            return ExternalResourcesPage::tr("mods");
        case ModPlatform::ResourcePack:
            return ExternalResourcesPage::tr("resource packs");
        case ModPlatform::ShaderPack:
            return ExternalResourcesPage::tr("shader packs");
        case ModPlatform::DataPack:
            return ExternalResourcesPage::tr("data packs");
    }
    return ExternalResourcesPage::tr("packs");
}
}  // namespace

ResourcePageSpec ResourcePageSpec::mods()
{
    ResourcePageSpec spec;
    spec.m_display_name = QT_TRANSLATE_NOOP("ExternalResourcesPage", "Mods");
    spec.m_id = u"mods"_s;
    spec.m_icon_name = u"loadermods"_s;
    spec.m_help_page = u"Loader-mods"_s;
    spec.m_file_filter = u"%1 (*.zip *.jar *.litemod)"_s;
    spec.m_download_text =
        QT_TRANSLATE_NOOP("ExternalResourcesPage", "Download mods");
    spec.m_download_tooltip = QT_TRANSLATE_NOOP(
        "ExternalResourcesPage", "Download mods from online mod platforms");
    spec.m_update_tooltip = QT_TRANSLATE_NOOP(
        "ExternalResourcesPage",
        "Try to check or update all selected mods (all mods if none are "
        "selected)");
    spec.m_resource_type = ModPlatform::Mod;
    spec.m_visibility = Visibility::Always;
    spec.m_show_view_configs = true;
    spec.m_allow_add_while_running = false;
    spec.m_supports_updates = true;
    spec.m_warn_missing_mod_loader = true;
    return spec;
}

ResourcePageSpec ResourcePageSpec::coreMods()
{
    ResourcePageSpec spec = mods();
    spec.m_display_name =
        QT_TRANSLATE_NOOP("ExternalResourcesPage", "Core mods");
    spec.m_id = u"coremods"_s;
    spec.m_icon_name = u"coremods"_s;
    spec.m_help_page = u"Core-mods"_s;
    spec.m_visibility = Visibility::CoreMods;
    return spec;
}

ResourcePageSpec ResourcePageSpec::resourcePacks()
{
    ResourcePageSpec spec;
    spec.m_display_name =
        QT_TRANSLATE_NOOP("ExternalResourcesPage", "Resource packs");
    spec.m_id = u"resourcepacks"_s;
    spec.m_icon_name = u"resourcepacks"_s;
    spec.m_help_page = u"Resource-packs"_s;
    spec.m_file_filter = u"%1 (*.zip)"_s;
    spec.m_download_text =
        QT_TRANSLATE_NOOP("ExternalResourcesPage", "Download Resource Packs");
    spec.m_download_tooltip = QT_TRANSLATE_NOOP(
        "ExternalResourcesPage",
        "Download resource packs from online mod platforms");
    spec.m_update_tooltip = QT_TRANSLATE_NOOP(
        "ExternalResourcesPage",
        "Try to check or update all selected resource packs (all resource "
        "packs if none are selected)");
    spec.m_resource_type = ModPlatform::ResourcePack;
    spec.m_visibility = Visibility::ResourcePacks;
    spec.m_allow_add_while_running = true;
    spec.m_supports_updates = true;
    return spec;
}

ResourcePageSpec ResourcePageSpec::texturePacks()
{
    ResourcePageSpec spec;
    spec.m_display_name =
        QT_TRANSLATE_NOOP("ExternalResourcesPage", "Texture packs");
    spec.m_id = u"texturepacks"_s;
    spec.m_icon_name = u"resourcepacks"_s;
    spec.m_help_page = u"Texture-packs"_s;
    spec.m_file_filter = u"%1 (*.zip)"_s;
    spec.m_download_text =
        QT_TRANSLATE_NOOP("ExternalResourcesPage", "Download Texture Packs");
    spec.m_download_tooltip = QT_TRANSLATE_NOOP(
        "ExternalResourcesPage",
        "Download texture packs from online mod platforms");
    spec.m_resource_type = ModPlatform::ResourcePack;
    spec.m_visibility = Visibility::TexturePacks;
    spec.m_allow_add_while_running = true;
    spec.m_supports_updates = false;
    return spec;
}

ResourcePageSpec ResourcePageSpec::shaderPacks()
{
    ResourcePageSpec spec;
    spec.m_display_name =
        QT_TRANSLATE_NOOP("ExternalResourcesPage", "Shader packs");
    spec.m_id = u"shaderpacks"_s;
    spec.m_icon_name = u"shaderpacks"_s;
    spec.m_help_page = u"Shader-packs"_s;
    spec.m_file_filter = u"%1 (*.zip)"_s;
    spec.m_download_text =
        QT_TRANSLATE_NOOP("ExternalResourcesPage", "Download Shader Packs");
    spec.m_download_tooltip = QT_TRANSLATE_NOOP(
        "ExternalResourcesPage",
        "Download shader packs from online mod platforms");
    spec.m_update_tooltip = QT_TRANSLATE_NOOP(
        "ExternalResourcesPage",
        "Try to check or update all selected shader packs (all shader packs "
        "if none are selected)");
    spec.m_resource_type = ModPlatform::ShaderPack;
    spec.m_visibility = Visibility::Always;
    spec.m_allow_add_while_running = true;
    spec.m_supports_updates = true;
    return spec;
}

ResourcePageSpec ResourcePageSpec::dataPacks()
{
    ResourcePageSpec spec;
    spec.m_display_name =
        QT_TRANSLATE_NOOP("ExternalResourcesPage", "Data packs");
    spec.m_id = u"datapacks"_s;
    spec.m_icon_name = u"datapacks"_s;
    spec.m_help_page = u"Data-packs"_s;
    spec.m_file_filter = u"%1 (*.zip)"_s;
    spec.m_download_text =
        QT_TRANSLATE_NOOP("ExternalResourcesPage", "Download Data Packs");
    spec.m_download_tooltip = QT_TRANSLATE_NOOP(
        "ExternalResourcesPage",
        "Download data packs from online mod platforms");
    spec.m_update_tooltip = QT_TRANSLATE_NOOP(
        "ExternalResourcesPage",
        "Try to check or update all selected data packs (all data packs if "
        "none are selected)");
    spec.m_resource_type = ModPlatform::DataPack;
    spec.m_visibility = Visibility::Always;
    spec.m_allow_add_while_running = true;
    spec.m_supports_updates = true;
    return spec;
}

ExternalResourcesPage::ExternalResourcesPage(MinecraftInstance* instance,
                                             ResourceFolderModel* model,
                                             ResourcePageSpec spec,
                                             QWidget* parent)
    : QMainWindow(parent),
      m_instance(instance),
      ui(std::make_unique<Ui::ExternalResourcesPage>()),
      m_model(model),
      m_spec(std::move(spec))
{
    ui->setupUi(this);

    ui->actionsToolbar->insertSpacer(ui->actionViewConfigs);
    ui->actionViewConfigs->setVisible(m_spec.m_show_view_configs);

    m_filter_model = model->createFilterProxyModel(this);
    m_filter_model->setDynamicSortFilter(true);
    m_filter_model->setFilterCaseSensitivity(Qt::CaseInsensitive);
    m_filter_model->setSortCaseSensitivity(Qt::CaseInsensitive);
    m_filter_model->setSourceModel(m_model);
    m_filter_model->setFilterKeyColumn(-1);
    ui->treeView->setModel(m_filter_model);
    ui->treeView->setItemDelegate(new ResourceIconDelegate(ui->treeView));

    ui->treeView->installEventFilter(this);
    ui->treeView->sortByColumn(1, Qt::AscendingOrder);
    ui->treeView->setContextMenuPolicy(Qt::CustomContextMenu);

    connect(ui->actionAddItem, &QAction::triggered, this,
            &ExternalResourcesPage::addItem);
    connect(ui->actionRemoveItem, &QAction::triggered, this,
            &ExternalResourcesPage::removeItem);
    connect(ui->actionEnableItem, &QAction::triggered, this,
            &ExternalResourcesPage::enableItem);
    connect(ui->actionDisableItem, &QAction::triggered, this,
            &ExternalResourcesPage::disableItem);
    connect(ui->actionViewConfigs, &QAction::triggered, this,
            &ExternalResourcesPage::viewConfigs);
    connect(ui->actionViewFolder, &QAction::triggered, this,
            &ExternalResourcesPage::viewFolder);
    connect(ui->treeView, &ModListView::customContextMenuRequested, this,
            &ExternalResourcesPage::ShowContextMenu);
    connect(ui->treeView, &ModListView::activated, this,
            &ExternalResourcesPage::itemActivated);

    auto* selection_model = ui->treeView->selectionModel();
    connect(selection_model, &QItemSelectionModel::currentChanged, this,
            &ExternalResourcesPage::current);
    connect(ui->filterEdit, &QLineEdit::textChanged, this,
            &ExternalResourcesPage::filterTextChanged);
    connect(m_instance, &MinecraftInstance::runningStatusChanged, this,
            &ExternalResourcesPage::runningStateChanged);

    ui->actionsToolbar->insertActionBefore(ui->actionAddItem,
                                           ui->actionDownloadItem);
    connect(ui->actionDownloadItem, &QAction::triggered, this,
            &ExternalResourcesPage::downloadResources);

    if (m_spec.m_supports_updates)
    {
        ui->actionsToolbar->insertActionAfter(ui->actionAddItem,
                                              ui->actionUpdateItem);
        connect(ui->actionUpdateItem, &QAction::triggered, this,
                &ExternalResourcesPage::updateResources);
        connect(ui->actionDisableUpdates, &QAction::triggered, this,
                &ExternalResourcesPage::disableUpdates);
        connect(selection_model, &QItemSelectionModel::selectionChanged, this,
                &ExternalResourcesPage::updateDisableUpdatesAction);
        connect(selection_model, &QItemSelectionModel::selectionChanged, this,
                &ExternalResourcesPage::updateUpdateAction);
        connect(m_model, &ResourceFolderModel::rowsInserted, this,
                &ExternalResourcesPage::updateUpdateAction);
        connect(m_model, &ResourceFolderModel::rowsRemoved, this,
                &ExternalResourcesPage::updateUpdateAction);
        connect(m_model, &ResourceFolderModel::updateFinished, this,
                &ExternalResourcesPage::onResourcesUpdateFinished);
    }
    else
    {
        ui->actionDisableUpdates->setVisible(false);
    }

    applyActionLabels();
    runningStateChanged(m_instance->isRunning());
    if (m_spec.m_supports_updates)
    {
        updateUpdateAction();
        updateDisableUpdatesAction();
    }
}

ExternalResourcesPage::~ExternalResourcesPage() = default;

QString ExternalResourcesPage::displayName() const
{
    return QCoreApplication::translate("ExternalResourcesPage",
                                       m_spec.m_display_name);
}

QIcon ExternalResourcesPage::icon() const
{
    return APPLICATION->getThemedIcon(m_spec.m_icon_name);
}

bool ExternalResourcesPage::shouldDisplay() const
{
    switch (m_spec.m_visibility)
    {
        case ResourcePageSpec::Visibility::Always:
            return true;
        case ResourcePageSpec::Visibility::CoreMods:
        {
            if (!m_instance)
            {
                return true;
            }
            const auto profile = m_instance->getPackProfile();
            if (!profile->getComponent(u"net.minecraftforge"_s))
            {
                return false;
            }
            const auto mc = profile->getComponent(u"net.minecraft"_s);
            if (!mc)
            {
                return false;
            }
            // Core mods apply only to legacy Minecraft versions before 1.6.
            static const QDateTime k_legacy_cutoff =
                timeFromS3Time(u"2013-06-25T15:08:56+02:00"_s);
            const QDateTime release = mc->getReleaseDateTime();
            return release.isValid() && release < k_legacy_cutoff;
        }
        case ResourcePageSpec::Visibility::ResourcePacks:
            return !m_instance->traits().contains(u"no-texturepacks"_s) &&
                   !m_instance->traits().contains(u"texturepacks"_s);
        case ResourcePageSpec::Visibility::TexturePacks:
            return m_instance->traits().contains(u"texturepacks"_s);
    }
    return true;
}

QMenu* ExternalResourcesPage::createPopupMenu()
{
    QMenu* filtered_menu = QMainWindow::createPopupMenu();
    filtered_menu->removeAction(ui->actionsToolbar->toggleViewAction());
    return filtered_menu;
}

void ExternalResourcesPage::applyActionLabels()
{
    ui->actionDownloadItem->setText(QCoreApplication::translate(
        "ExternalResourcesPage", m_spec.m_download_text));
    ui->actionDownloadItem->setToolTip(QCoreApplication::translate(
        "ExternalResourcesPage", m_spec.m_download_tooltip));
    ui->actionAddItem->setText(tr("Add file"));
    ui->actionAddItem->setToolTip(tr("Add a locally downloaded file"));
    if (m_spec.m_supports_updates && m_spec.m_update_tooltip)
    {
        ui->actionUpdateItem->setToolTip(QCoreApplication::translate(
            "ExternalResourcesPage", m_spec.m_update_tooltip));
    }
}

void ExternalResourcesPage::ShowContextMenu(const QPoint& pos)
{
    QPointer<QMenu> menu =
        ui->actionsToolbar->createContextMenu(this, tr("Context menu"));
    if (menu->actions().contains(ui->actionUpdateItem))
    {
        menu->insertAction(ui->actionUpdateItem, ui->actionDisableUpdates);
    }
    menu->exec(ui->treeView->mapToGlobal(pos));
    delete menu.data();
}

void ExternalResourcesPage::openedImpl()
{
    m_model->startWatching();
}

void ExternalResourcesPage::closedImpl()
{
    m_model->stopWatching();
}

void ExternalResourcesPage::retranslate()
{
    ui->retranslateUi(this);
    applyActionLabels();
    if (m_spec.m_supports_updates)
    {
        onDisableUpdatesChange();
    }
}

void ExternalResourcesPage::focusSearch()
{
    ui->filterEdit->setFocus();
    ui->filterEdit->selectAll();
}

void ExternalResourcesPage::itemActivated(const QModelIndex&)
{
    if (!m_controls_enabled)
    {
        return;
    }

    const auto selection = m_filter_model->mapSelectionToSource(
        ui->treeView->selectionModel()->selection());
    m_model->setResourceEnabled(selection.indexes(), EnableAction::TOGGLE);
}

void ExternalResourcesPage::filterTextChanged(const QString& contents)
{
    m_view_filter = contents;
    m_filter_model->setFilterFixedString(m_view_filter);
}

void ExternalResourcesPage::runningStateChanged(bool running)
{
    m_controls_enabled = !running;
    ui->actionAddItem->setEnabled(canAdd());
    ui->actionDownloadItem->setEnabled(canAdd());
    ui->actionDisableItem->setEnabled(m_controls_enabled);
    ui->actionEnableItem->setEnabled(m_controls_enabled);
    ui->actionRemoveItem->setEnabled(m_controls_enabled);
    if (m_spec.m_supports_updates)
    {
        updateUpdateAction();
        updateDisableUpdatesAction();
    }
}

bool ExternalResourcesPage::eventFilter(QObject* object, QEvent* event)
{
    if (object == ui->treeView && event->type() == QEvent::KeyPress)
    {
        const auto* key_event = static_cast<const QKeyEvent*>(event);
        switch (key_event->key())
        {
            case Qt::Key_Delete:
                removeItem();
                return true;
            case Qt::Key_Plus:
                addItem();
                return true;
            default:
                break;
        }
    }
    return QWidget::eventFilter(object, event);
}

void ExternalResourcesPage::addItem()
{
    if (!canAdd())
    {
        return;
    }

    const QString filter = m_spec.m_file_filter.isEmpty()
                               ? QString()
                               : m_spec.m_file_filter.arg(displayName());
    const auto files = GuiUtil::BrowseForFiles(
        helpPage(),
        tr("Select %1",
           "Select whatever type of files the page contains. Example: 'Loader "
           "Mods'")
            .arg(displayName()),
        filter, APPLICATION->settings()->get(u"CentralModsDir"_s).toString(),
        parentWidget());

    QStringList errors;
    for (const auto& filename : std::as_const(files))
    {
        if (auto res = m_model->installResource(filename); !res)
        {
            errors.append(
                u"%1: %2"_s.arg(QFileInfo(filename).fileName(), res.error()));
        }
    }
    if (!errors.isEmpty())
    {
        CustomMessageBox::selectable(this,
                                     tr("Failed to add %1").arg(displayName()),
                                     errors.join(u'\n'), QMessageBox::Warning)
            ->exec();
    }
}

void ExternalResourcesPage::removeItem()
{
    if (!m_controls_enabled)
    {
        return;
    }
    const auto selection = m_filter_model->mapSelectionToSource(
        ui->treeView->selectionModel()->selection());
    m_model->deleteResources(selection.indexes());
}

void ExternalResourcesPage::enableItem()
{
    if (!m_controls_enabled)
    {
        return;
    }
    const auto selection = m_filter_model->mapSelectionToSource(
        ui->treeView->selectionModel()->selection());
    m_model->setResourceEnabled(selection.indexes(), EnableAction::ENABLE);
}

void ExternalResourcesPage::disableItem()
{
    if (!m_controls_enabled)
    {
        return;
    }
    const auto selection = m_filter_model->mapSelectionToSource(
        ui->treeView->selectionModel()->selection());
    m_model->setResourceEnabled(selection.indexes(), EnableAction::DISABLE);
}

void ExternalResourcesPage::downloadResources()
{
    if (!canAdd())
    {
        return;
    }

    if (m_spec.m_warn_missing_mod_loader)
    {
        if (m_instance->typeName() != "Minecraft"_L1)
        {
            return;
        }
        const auto profile = m_instance->getPackProfile();
        if (profile->getModLoaders() == ModAPI::Unspecified)
        {
            const auto reply = QMessageBox::question(
                this, tr("Missing Mod Loader"),
                tr("No recognized mod loader was detected on this instance. "
                   "You can still browse and select a loader manually in "
                   "Filter options.\n\nDo you want to continue?"),
                QMessageBox::Yes | QMessageBox::No, QMessageBox::No);
            if (reply != QMessageBox::Yes)
            {
                return;
            }
        }
    }

    ModDownloadDialog download_dialog(m_model, this, m_spec.m_resource_type,
                                      m_instance);
    if (download_dialog.exec())
    {
        runTasks(download_dialog.getTasks());
    }
}

void ExternalResourcesPage::updateDisableUpdatesAction()
{
    ui->actionDisableUpdates->setEnabled(
        m_controls_enabled && ui->treeView->selectionModel()->hasSelection());
    onDisableUpdatesChange();
}

bool ExternalResourcesPage::checkAllowUpdate() const
{
    return m_controls_enabled &&
           (ui->treeView->selectionModel()->hasSelection() ||
            !m_model->empty());
}

void ExternalResourcesPage::updateUpdateAction()
{
    ui->actionUpdateItem->setEnabled(checkAllowUpdate());
}

void ExternalResourcesPage::onResourcesUpdateFinished()
{
    ui->actionUpdateItem->setEnabled(checkAllowUpdate());
}

void ExternalResourcesPage::updateResources()
{
    if (!m_controls_enabled)
    {
        return;
    }

    const bool was_watching = m_model->stopWatching();

    const auto selection =
        m_filter_model
            ->mapSelectionToSource(ui->treeView->selectionModel()->selection())
            .indexes();
    auto resource_list = m_model->selectedResources(selection);

    const bool use_all = resource_list.empty();
    if (use_all)
    {
        resource_list = m_model->allResources();
    }

    const auto candidate_resources = resource_list;
    if (candidate_resources.isEmpty())
    {
        if (was_watching)
        {
            m_model->startWatching();
        }
        return;
    }

    for (auto* resource : candidate_resources)
    {
        if (resource->metadata() && resource->metadata()->hasDoUpdates() &&
            resource->metadata()->do_updates == "false"_L1)
        {
            resource_list.removeAll(resource);
        }
    }

    if (resource_list.isEmpty())
    {
        QString message;
        if (candidate_resources.size() == 1)
        {
            message = tr("Update checks are disabled for '%1'.")
                          .arg(candidate_resources.front()->name());
        }
        else if (use_all)
        {
            message = tr("Update checks are disabled for all %1.")
                          .arg(pluralLabel(m_spec.m_resource_type));
        }
        else
        {
            message = tr("Update checks are disabled for all selected %1.")
                          .arg(pluralLabel(m_spec.m_resource_type));
        }
        CustomMessageBox::selectable(this, tr("Update checker"), message)
            ->exec();
        if (was_watching)
        {
            m_model->startWatching();
        }
        return;
    }

    const QPointer<ExternalResourcesPage> self(this);
    auto* model = m_model;
    ModUpdateDialog update_dialog(this, m_spec.m_resource_type, m_instance,
                                  m_model, resource_list);
    update_dialog.checkCandidates();
    if (!self)
    {
        if (was_watching)
        {
            model->startWatching();
        }
        return;
    }

    switch (update_dialog.status())
    {
        case ModUpdateDialog::CheckStatus::Aborted:
            CustomMessageBox::selectable(this, tr("Aborted"),
                                         tr("The updater was aborted!"),
                                         QMessageBox::Warning)
                ->show();
            break;

        case ModUpdateDialog::CheckStatus::UpToDate:
        {
            QString message;
            if (resource_list.size() == 1)
            {
                message = tr("'%1' is up-to-date! :)")
                              .arg(resource_list.front()->name());
            }
            else if (update_dialog.checkedCount() < resource_list.size())
            {
                message = tr("All checked %1 are up-to-date! :)")
                              .arg(pluralLabel(m_spec.m_resource_type));
            }
            else if (use_all)
            {
                message = tr("All %1 are up-to-date! :)")
                              .arg(pluralLabel(m_spec.m_resource_type));
            }
            else
            {
                message = tr("All selected %1 are up-to-date! :)")
                              .arg(pluralLabel(m_spec.m_resource_type));
            }
            CustomMessageBox::selectable(this, tr("Update checker"), message)
                ->exec();
            break;
        }

        case ModUpdateDialog::CheckStatus::UpdatesAvailable:
            if (update_dialog.exec() && self)
            {
                runTasks(update_dialog.getTasks());
            }
            break;

        case ModUpdateDialog::CheckStatus::Cancelled:
        case ModUpdateDialog::CheckStatus::NothingChecked:
            break;
    }

    if (was_watching)
    {
        model->startWatching();
    }
}

void ExternalResourcesPage::disableUpdates()
{
    if (!m_controls_enabled)
    {
        return;
    }
    const bool was_watching = m_model->stopWatching();

    const auto selection =
        m_filter_model
            ->mapSelectionToSource(ui->treeView->selectionModel()->selection())
            .indexes();
    const auto resource_list = m_model->selectedResources(selection);

    QList<Resource*> missing_metadata;
    for (auto* resource : std::as_const(resource_list))
    {
        if (!resource->metadata())
        {
            missing_metadata.append(resource);
        }
    }

    const bool generated_single =
        resource_list.length() == 1 && missing_metadata.length() == 1;

    if (!missing_metadata.isEmpty())
    {
        QPointer<ExternalResourcesPage> self(this);
        auto* model = m_model;
        ModUpdateDialog metadata_dialog(this, m_spec.m_resource_type,
                                        m_instance, m_model, missing_metadata,
                                        false);
        const bool ensured = metadata_dialog.ensureMetadata();
        if (!self)
        {
            if (was_watching)
            {
                model->startWatching();
            }
            return;
        }
        if (!ensured)
        {
            if (was_watching)
            {
                m_model->startWatching();
            }
            return;
        }
    }

    if (!generated_single)
    {
        QDir dir = m_model->indexDir();
        for (const auto& resource : std::as_const(resource_list))
        {
            if (const auto meta = resource->metadata())
            {
                meta->do_updates =
                    (meta->hasDoUpdates() && meta->do_updates == "true"_L1)
                        ? u"false"_s
                        : u"true"_s;
                if (auto res = Metadata::update(dir, *meta); !res)
                {
                    qCWarning(lcMinecraft)
                        << "Failed to update metadata for" << resource->name()
                        << ":" << res.error();
                }
            }
        }
    }

    onDisableUpdatesChange();

    if (was_watching)
    {
        m_model->startWatching();
    }
}

void ExternalResourcesPage::onDisableUpdatesChange()
{
    const auto selection =
        m_filter_model
            ->mapSelectionToSource(ui->treeView->selectionModel()->selection())
            .indexes();
    const auto resource_list = m_model->selectedResources(selection);

    if (ui->treeView->selectionModel()->hasSelection() &&
        !resource_list.isEmpty())
    {
        if (resource_list.length() > 1)
        {
            ui->actionDisableUpdates->setText(tr("Invert Update Check"));
        }
        else if (resource_list.first()->metadata() &&
                 resource_list.first()->metadata()->hasDoUpdates() &&
                 resource_list.first()->metadata()->do_updates == "true"_L1)
        {
            ui->actionDisableUpdates->setText(tr("Disable Update Check"));
        }
        else if (!resource_list.first()->metadata())
        {
            ui->actionDisableUpdates->setText(tr("Generate Metadata"));
        }
        else
        {
            ui->actionDisableUpdates->setText(tr("Enable Update Check"));
        }
    }
    else
    {
        ui->actionDisableUpdates->setText(tr("Disable Update Check"));
    }
}

void ExternalResourcesPage::runTasks(
    std::vector<unique_qobject_ptr<ModDownloadTask>> tasks)
{
    ConcurrentTask download_task(nullptr, tr("Downloading"));
    const bool is_mod =
        m_model && m_model->kind() == ResourceFolderModel::Kind::Mod;
    download_task.setStatusSubject(tr("Downloading"),
                                   is_mod ? tr("mod") : tr("pack"),
                                   is_mod ? tr("mods") : tr("packs"));
    for (auto& task : tasks)
    {
        download_task.addTask(std::move(task));
    }

    QPointer<ExternalResourcesPage> self(this);
    ProgressDialog load_dialog(this);
    load_dialog.setSkipButton(true, tr("Abort"));
    load_dialog.execWithTask(&download_task);
    if (!self)
    {
        return;
    }

    if (download_task.wasSuccessful())
    {
        const auto warnings = download_task.warnings();
        if (warnings.count())
        {
            CustomMessageBox::selectable(
                this, tr("Warnings"), warnings.join(u'\n'), QMessageBox::Warning)
                ->show();
        }
    }
    else if (download_task.getState() == Task::State::AbortedByUser)
    {
        CustomMessageBox::selectable(this, tr("Aborted"),
                                     tr("Download stopped by user."),
                                     QMessageBox::Information)
            ->show();
    }
    else
    {
        CustomMessageBox::selectable(this, tr("Error"),
                                     download_task.failReason(),
                                     QMessageBox::Critical)
            ->show();
    }

    m_model->update();
}

void ExternalResourcesPage::viewConfigs()
{
    DesktopServices::openPath(m_instance->instanceConfigFolder(), true);
}

void ExternalResourcesPage::viewFolder()
{
    DesktopServices::openPath(m_model->dir().absolutePath(), true);
}

bool ExternalResourcesPage::current(const QModelIndex& current,
                                    const QModelIndex& /*previous*/)
{
    if (!current.isValid())
    {
        ui->frame->clear();
        return false;
    }

    const auto source_current = m_filter_model->mapToSource(current);
    if (!source_current.isValid())
    {
        return true;
    }
    ui->frame->updateWithResource(m_model->at(source_current.row()));
    return true;
}

#include "moc_ExternalResourcesPage.cpp"
