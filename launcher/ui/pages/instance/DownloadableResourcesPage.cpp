// SPDX-License-Identifier: GPL-3.0-only
/*
 *  PolyMC - Minecraft Launcher
 *  Copyright (c) 2026 crueter <crueter@crueter.xyz>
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
 *
 */
#include "DownloadableResourcesPage.h"
#include "ui_ExternalResourcesPage.h"

#include "ModDownloadTask.h"
#include "minecraft/mod/MetadataHandler.h"
#include "minecraft/mod/ModFolderModel.h"
#include "minecraft/mod/Resource.h"
#include "minecraft/mod/ResourceFolderModel.h"
#include "tasks/ConcurrentTask.h"
#include "tasks/Task.h"
#include "ui/dialogs/CustomMessageBox.h"
#include "ui/dialogs/ModUpdateDialog.h"
#include "ui/dialogs/ProgressDialog.h"

#include <QAction>
#include <QDir>
#include <QItemSelectionModel>
#include <QMessageBox>
#include <QPointer>

using namespace Qt::StringLiterals;

namespace
{
QString pluralLabel(ModPlatform::ResourceType type)
{
    switch (type)
    {
        case ModPlatform::Mod:
            return DownloadableResourcesPage::tr("mods");
        case ModPlatform::ResourcePack:
            return DownloadableResourcesPage::tr("resource packs");
        case ModPlatform::ShaderPack:
            return DownloadableResourcesPage::tr("shader packs");
        case ModPlatform::DataPack:
            return DownloadableResourcesPage::tr("data packs");
    }
    return DownloadableResourcesPage::tr("packs");
}
}  // namespace

DownloadableResourcesPage::DownloadableResourcesPage(
    MinecraftInstance* instance, ResourceFolderModel* model, QWidget* parent)
    : ExternalResourcesPage(instance, model, parent)
{
}

void DownloadableResourcesPage::setupUpdateActions(
    ModPlatform::ResourceType type, const QString& tooltip)
{
    m_resource_type = type;
    m_has_update_actions = true;

    ui->actionUpdateItem->setToolTip(tooltip);
    ui->actionsToolbar->insertActionAfter(ui->actionAddItem,
                                          ui->actionUpdateItem);
    connect(ui->actionUpdateItem, &QAction::triggered, this,
            &DownloadableResourcesPage::updateResources);

    connect(ui->actionDisableUpdates, &QAction::triggered, this,
            &DownloadableResourcesPage::disableUpdates);
    connect(ui->treeView->selectionModel(),
            &QItemSelectionModel::selectionChanged, this,
            &DownloadableResourcesPage::updateDisableUpdatesAction);
    connect(ui->treeView->selectionModel(),
            &QItemSelectionModel::selectionChanged, this,
            &DownloadableResourcesPage::updateUpdateAction);

    connect(m_model, &ResourceFolderModel::rowsInserted, this,
            &DownloadableResourcesPage::updateUpdateAction);
    connect(m_model, &ResourceFolderModel::rowsRemoved, this,
            &DownloadableResourcesPage::updateUpdateAction);
    connect(m_model, &ResourceFolderModel::updateFinished, this,
            &DownloadableResourcesPage::onResourcesUpdateFinished);

    updateUpdateAction();
    updateDisableUpdatesAction();
}

void DownloadableResourcesPage::runningStateChanged(bool running)
{
    ExternalResourcesPage::runningStateChanged(running);
    if (m_has_update_actions)
    {
        updateUpdateAction();
        updateDisableUpdatesAction();
    }
}

void DownloadableResourcesPage::updateDisableUpdatesAction()
{
    ui->actionDisableUpdates->setEnabled(
        m_controlsEnabled && ui->treeView->selectionModel()->hasSelection());
    onDisableUpdatesChange();
}

bool DownloadableResourcesPage::checkAllowUpdate() const
{
    return m_controlsEnabled &&
           (ui->treeView->selectionModel()->hasSelection() ||
            !m_model->empty());
}

void DownloadableResourcesPage::updateUpdateAction()
{
    ui->actionUpdateItem->setEnabled(checkAllowUpdate());
}

void DownloadableResourcesPage::onResourcesUpdateFinished()
{
    ui->actionUpdateItem->setEnabled(checkAllowUpdate());
}

void DownloadableResourcesPage::updateResources()
{
    if (!m_controlsEnabled)
    {
        return;
    }

    const bool was_watching = m_model->stopWatching();

    const auto selection =
        m_filterModel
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
                          .arg(pluralLabel(m_resource_type));
        }
        else
        {
            message = tr("Update checks are disabled for all selected %1.")
                          .arg(pluralLabel(m_resource_type));
        }
        CustomMessageBox::selectable(this, tr("Update checker"), message)
            ->exec();
        if (was_watching)
        {
            m_model->startWatching();
        }
        return;
    }

    ModUpdateDialog update_dialog(this, m_resource_type, m_instance, m_model,
                                  resource_list);
    update_dialog.checkCandidates();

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
                              .arg(pluralLabel(m_resource_type));
            }
            else if (use_all)
            {
                message = tr("All %1 are up-to-date! :)")
                              .arg(pluralLabel(m_resource_type));
            }
            else
            {
                message = tr("All selected %1 are up-to-date! :)")
                              .arg(pluralLabel(m_resource_type));
            }
            CustomMessageBox::selectable(this, tr("Update checker"), message)
                ->exec();
            break;
        }

        case ModUpdateDialog::CheckStatus::UpdatesAvailable:
            if (update_dialog.exec())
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
        m_model->startWatching();
    }
}

void DownloadableResourcesPage::disableUpdates()
{
    if (!m_controlsEnabled)
    {
        return;
    }

    const bool was_watching = m_model->stopWatching();

    const auto selection =
        m_filterModel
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
        QPointer<DownloadableResourcesPage> self(this);
        auto* model = m_model;
        ModUpdateDialog metadata_dialog(this, m_resource_type, m_instance,
                                        m_model, missing_metadata, false);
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
            if (resource->metadata())
            {
                resource->metadata()->do_updates =
                    (resource->metadata()->hasDoUpdates() &&
                     resource->metadata()->do_updates == "true"_L1)
                        ? u"false"_s
                        : u"true"_s;
                Metadata::update(dir, *(resource->metadata()));
            }
        }
    }

    onDisableUpdatesChange();

    if (was_watching)
    {
        m_model->startWatching();
    }
}

void DownloadableResourcesPage::onDisableUpdatesChange()
{
    const auto selection =
        m_filterModel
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

void DownloadableResourcesPage::runTasks(
    std::vector<unique_qobject_ptr<ModDownloadTask>> tasks)
{
    ConcurrentTask download_task(nullptr, tr("Downloading"));
    const bool is_mod = qobject_cast<ModFolderModel*>(m_model) != nullptr;
    download_task.setStatusSubject(tr("Downloading"),
                                   is_mod ? tr("mod") : tr("pack"),
                                   is_mod ? tr("mods") : tr("packs"));
    for (auto& task : tasks)
    {
        download_task.addTask(std::move(task));
    }

    QPointer<DownloadableResourcesPage> self(this);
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

#include "moc_DownloadableResourcesPage.cpp"
