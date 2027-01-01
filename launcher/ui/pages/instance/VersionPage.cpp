// SPDX-License-Identifier: GPL-3.0-only
/*
 *  PolyMC - Minecraft Launcher
 *  Copyright (c) 2022 Jamie Mansfield <jmansfield@cadixdev.org>
 *  Copyright (C) 2022 Sefa Eyeoglu <contact@scrumplex.net>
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
 * This file incorporates work covered by the following copyright and
 * permission notice:
 *
 *      Copyright 2013-2021 MultiMC Contributors
 *
 *      Licensed under the Apache License, Version 2.0 (the "License");
 *      you may not use this file except in compliance with the License.
 *      You may obtain a copy of the License at
 *
 *          http://www.apache.org/licenses/LICENSE-2.0
 *
 *      Unless required by applicable law or agreed to in writing, software
 *      distributed under the License is distributed on an "AS IS" BASIS,
 *      WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
 *      See the License for the specific language governing permissions and
 *      limitations under the License.
 */

#include "Application.h"
#include "Logging.h"

#include <QAction>
#include <QMessageBox>
#include <QMenu>
#include <QString>
#include <QAbstractItemView>
#include <QAbstractProxyModel>
#include <QDebug>
#include <QFileInfo>
#include <QIcon>
#include <QIdentityProxyModel>
#include <QItemSelectionModel>
#include <QPointer>
#include <QStringList>
#include <QVariant>

#include "VersionPage.h"
#include "ui_VersionPage.h"

#include "ui/dialogs/CustomMessageBox.h"
#include "ui/dialogs/VersionSelectDialog.h"
#include "ui/dialogs/NewComponentDialog.h"
#include "ui/dialogs/ProgressDialog.h"

#include "ui/GuiUtil.h"

#include "minecraft/PackProfile.h"
#include "minecraft/auth/AccountList.h"
#include "icons/IconList.h"
#include "InstanceOperations.h"
#include "DesktopServices.h"
#include "BaseVersionList.h"
#include "ProblemProvider.h"
#include "net/Mode.h"
#include "tasks/Task.h"

#include "meta/Index.h"
#include "meta/VersionList.h"

using namespace Qt::StringLiterals;

namespace
{
struct LoaderDescriptor
{
    QLatin1StringView uid;
    const char* title;
    const char* empty_text;
    const char* error_text;
};

constexpr LoaderDescriptor k_loaders[] = {
    {"net.minecraftforge"_L1, QT_TRANSLATE_NOOP("VersionPage", "Select Forge version"),
     QT_TRANSLATE_NOOP(
         "VersionPage",
         "No Forge versions are currently available for Minecraft %1"),
     QT_TRANSLATE_NOOP(
         "VersionPage",
         "Couldn't load or download the Forge version lists!")},
    {"net.neoforged.neoforge"_L1,
     QT_TRANSLATE_NOOP("VersionPage", "Select NeoForge version"),
     QT_TRANSLATE_NOOP(
         "VersionPage",
         "No NeoForge versions are currently available for Minecraft %1"),
     QT_TRANSLATE_NOOP(
         "VersionPage",
         "Couldn't load or download the NeoForge version lists!")},
    {"net.fabricmc.fabric-loader"_L1,
     QT_TRANSLATE_NOOP("VersionPage", "Select Fabric Loader version"),
     QT_TRANSLATE_NOOP(
         "VersionPage",
         "No Fabric Loader versions are currently available."),
     QT_TRANSLATE_NOOP(
         "VersionPage",
         "Couldn't load or download the Fabric Loader version lists!")},
    {"org.quiltmc.quilt-loader"_L1,
     QT_TRANSLATE_NOOP("VersionPage", "Select Quilt Loader version"),
     QT_TRANSLATE_NOOP(
         "VersionPage",
         "No Quilt Loader versions are currently available."),
     QT_TRANSLATE_NOOP(
         "VersionPage",
         "Couldn't load or download the Quilt Loader version lists!")},
    {"com.mumfrey.liteloader"_L1,
     QT_TRANSLATE_NOOP("VersionPage", "Select LiteLoader version"),
     QT_TRANSLATE_NOOP(
         "VersionPage",
         "No LiteLoader versions are currently available for Minecraft %1"),
     QT_TRANSLATE_NOOP(
         "VersionPage",
         "Couldn't load or download the LiteLoader version lists!")},
};

const LoaderDescriptor* findLoaderDescriptor(const QString& uid)
{
    for (const auto& loader : k_loaders)
    {
        if (uid == loader.uid)
        {
            return &loader;
        }
    }
    return nullptr;
}
}  // namespace

class IconProxy : public QIdentityProxyModel
{
    Q_OBJECT
public:
    explicit IconProxy(QWidget* parent) : QIdentityProxyModel(parent)
    {
    }

    virtual QVariant data(const QModelIndex& index,
                          int role = Qt::DisplayRole) const override
    {
        const QVariant value = QIdentityProxyModel::data(index, role);
        if (index.column() == 0 && role == Qt::DecorationRole)
        {
            if (!value.isNull())
            {
                const auto status = value.toString();
                if (status == "warning"_L1)
                {
                    return APPLICATION->getThemedIcon(u"status-yellow"_s);
                }
                else if (status == "error"_L1)
                {
                    return APPLICATION->getThemedIcon(u"status-bad"_s);
                }
            }
            return APPLICATION->getThemedIcon(u"status-good"_s);
        }
        return value;
    }
};

QIcon VersionPage::icon() const
{
    return APPLICATION->icons()->getIcon(m_inst->iconKey());
}
bool VersionPage::shouldDisplay() const
{
    return true;
}

void VersionPage::retranslate()
{
    ui->retranslateUi(this);
}

QMenu* VersionPage::createPopupMenu()
{
    QMenu* filtered_menu = QMainWindow::createPopupMenu();
    filtered_menu->removeAction(ui->toolBar->toggleViewAction());
    return filtered_menu;
}

VersionPage::VersionPage(MinecraftInstance* instance, QWidget* parent)
    : QMainWindow(parent), ui(std::make_unique<Ui::VersionPage>()), m_inst(instance)
{
    ui->setupUi(this);
    connect(ui->actionChange_version, &QAction::triggered, this,
            &VersionPage::onActionChangeVersionTriggered);
    connect(ui->actionAdd_Empty, &QAction::triggered, this,
            &VersionPage::onActionAddEmptyTriggered);
    connect(ui->actionReload, &QAction::triggered, this,
            &VersionPage::onActionReloadTriggered);
    connect(ui->actionRemove, &QAction::triggered, this,
            &VersionPage::onActionRemoveTriggered);
    connect(ui->actionMove_up, &QAction::triggered, this,
            &VersionPage::onActionMoveUpTriggered);
    connect(ui->actionMove_down, &QAction::triggered, this,
            &VersionPage::onActionMoveDownTriggered);
    connect(ui->actionAdd_to_Minecraft_jar, &QAction::triggered, this,
            &VersionPage::onActionAddToMinecraftJarTriggered);
    connect(ui->actionReplace_Minecraft_jar, &QAction::triggered, this,
            &VersionPage::onActionReplaceMinecraftJarTriggered);
    connect(ui->actionRevert, &QAction::triggered, this,
            &VersionPage::onActionRevertTriggered);
    connect(ui->actionEdit, &QAction::triggered, this,
            &VersionPage::onActionEditTriggered);
    connect(ui->actionInstall_mods, &QAction::triggered, this,
            &VersionPage::onActionInstallModsTriggered);
    connect(ui->actionCustomize, &QAction::triggered, this,
            &VersionPage::onActionCustomizeTriggered);
    connect(ui->actionDownload_All, &QAction::triggered, this,
            &VersionPage::onActionDownloadAllTriggered);
    connect(ui->actionMinecraftFolder, &QAction::triggered, this,
            &VersionPage::onActionMinecraftFolderTriggered);
    connect(ui->actionLibrariesFolder, &QAction::triggered, this,
            &VersionPage::onActionLibrariesFolderTriggered);

    ui->toolBar->insertSpacer(ui->actionReload);

    m_profile = m_inst->getPackProfile();

    if (const auto res = m_profile->reload(Net::Mode::Online); !res)
    {
        qCWarning(lcLauncher) << res.error();
    }

    auto* icon_proxy = new IconProxy(ui->packageView);
    icon_proxy->setSourceModel(m_profile);

    m_filterModel = new QSortFilterProxyModel(this);
    m_filterModel->setDynamicSortFilter(true);
    m_filterModel->setFilterCaseSensitivity(Qt::CaseInsensitive);
    m_filterModel->setSortCaseSensitivity(Qt::CaseInsensitive);
    m_filterModel->setSourceModel(icon_proxy);
    m_filterModel->setFilterKeyColumn(-1);

    ui->packageView->setModel(m_filterModel);
    ui->packageView->setSelectionMode(QAbstractItemView::SingleSelection);
    ui->packageView->setContextMenuPolicy(Qt::CustomContextMenu);

    const std::pair<QAction*, QString> loader_actions[] = {
        {ui->actionInstall_Forge, u"net.minecraftforge"_s},
        {ui->actionInstall_NeoForge, u"net.neoforged.neoforge"_s},
        {ui->actionInstall_Fabric, u"net.fabricmc.fabric-loader"_s},
        {ui->actionInstall_Quilt, u"org.quiltmc.quilt-loader"_s},
        {ui->actionInstall_LiteLoader, u"com.mumfrey.liteloader"_s},
    };
    for (const auto& [action, uid] : loader_actions)
    {
        action->setData(uid);
        connect(action, &QAction::triggered, this,
                &VersionPage::onInstallLoaderTriggered);
    }

    auto* selection_model = ui->packageView->selectionModel();
    connect(selection_model, &QItemSelectionModel::currentChanged, this,
            &VersionPage::onCurrentChanged);

    connect(m_profile, &PackProfile::minecraftChanged, this,
            &VersionPage::updateVersionControls);
    controlsEnabled = !m_inst->isRunning();
    updateVersionControls();
    preselect(0);
    connect(m_inst, &MinecraftInstance::runningStatusChanged, this,
            &VersionPage::updateRunningStatus);
    connect(ui->packageView, &ModListView::customContextMenuRequested, this,
            &VersionPage::showContextMenu);
    connect(ui->filterEdit, &QLineEdit::textChanged, this,
            &VersionPage::onFilterTextChanged);
}

VersionPage::~VersionPage() = default;

void VersionPage::focusSearch()
{
    ui->filterEdit->setFocus();
    ui->filterEdit->selectAll();
}

void VersionPage::showContextMenu(const QPoint& pos)
{
    QPointer<QMenu> menu =
        ui->toolBar->createContextMenu(this, tr("Context menu"));
    menu->exec(ui->packageView->mapToGlobal(pos));
    delete menu.data();
}

void VersionPage::onCurrentChanged(const QModelIndex& current,
                                   const QModelIndex& /*previous*/)
{
    currentIdx = m_filterModel->mapToSource(current).row();
    updateButtons(currentIdx);

    if (!current.isValid())
    {
        ui->frame->clear();
        return;
    }
    auto* patch = m_profile->getComponent(currentIdx);
    if (!patch)
    {
        ui->frame->clear();
        return;
    }
    const auto severity = patch->getProblemSeverity();
    switch (severity)
    {
        case ProblemSeverity::Warning:
            ui->frame->setName(
                tr("%1 possibly has issues.").arg(patch->getName()));
            break;
        case ProblemSeverity::Error:
            ui->frame->setName(tr("%1 has issues!").arg(patch->getName()));
            break;
        default:
        case ProblemSeverity::None:
            ui->frame->clear();
            return;
    }

    const auto problems = patch->getProblems();
    QString problem_text;
    for (const auto& problem : problems)
    {
        if (problem.m_severity == ProblemSeverity::Error)
        {
            problem_text += tr("Error: %1\n").arg(problem.m_description);
        }
        else if (problem.m_severity == ProblemSeverity::Warning)
        {
            problem_text += tr("Warning: %1\n").arg(problem.m_description);
        }
        else
        {
            problem_text += problem.m_description + u"\n"_s;
        }
    }
    ui->frame->setDescription(problem_text);
}

void VersionPage::updateRunningStatus(bool running)
{
    if (controlsEnabled == running)
    {
        controlsEnabled = !running;
        updateVersionControls();
    }
}

void VersionPage::updateVersionControls()
{
    const QString minecraft_version =
        m_profile->getComponentVersion(u"net.minecraft"_s);

    ui->actionInstall_Forge->setEnabled(controlsEnabled);

    const std::pair<QAction*, QStringView> gated_loaders[] = {
        {ui->actionInstall_NeoForge, u"net.neoforged.neoforge"},
        {ui->actionInstall_Fabric, u"net.fabricmc.fabric-loader"},
        {ui->actionInstall_Quilt, u"org.quiltmc.quilt-loader"},
        {ui->actionInstall_LiteLoader, u"com.mumfrey.liteloader"},
    };
    for (const auto& [action, uid] : gated_loaders)
    {
        const auto* loader = InstanceOperations::findModLoader(uid);
        const bool supported =
            loader && InstanceOperations::isLoaderCompatibleWithMinecraft(
                          *loader, minecraft_version);
        action->setEnabled(controlsEnabled && supported);
    }

    updateButtons();
}

void VersionPage::updateButtons(int row)
{
    if (row == -1)
    {
        row = currentRow();
    }
    auto* patch = m_profile->getComponent(row);
    ui->actionRemove->setEnabled(controlsEnabled && patch &&
                                 patch->isRemovable());
    ui->actionMove_down->setEnabled(controlsEnabled && patch &&
                                    patch->isMoveable());
    ui->actionMove_up->setEnabled(controlsEnabled && patch &&
                                  patch->isMoveable());
    ui->actionChange_version->setEnabled(controlsEnabled && patch &&
                                         patch->isVersionChangeable());
    ui->actionEdit->setEnabled(controlsEnabled && patch && patch->isCustom());
    ui->actionCustomize->setEnabled(controlsEnabled && patch &&
                                    patch->isCustomizable());
    ui->actionRevert->setEnabled(controlsEnabled && patch &&
                                 patch->isRevertible());
    ui->actionDownload_All->setEnabled(controlsEnabled);
    ui->actionAdd_Empty->setEnabled(controlsEnabled);
    ui->actionReload->setEnabled(controlsEnabled);
    ui->actionInstall_mods->setEnabled(controlsEnabled);
    ui->actionReplace_Minecraft_jar->setEnabled(controlsEnabled);
    ui->actionAdd_to_Minecraft_jar->setEnabled(controlsEnabled);
}

void VersionPage::onActionReloadTriggered()
{
    if (const auto res = m_profile->reload(Net::Mode::Online); !res)
    {
        qCWarning(lcLauncher) << res.error();
    }
    if (m_container)
    {
        m_container->refreshContainer();
    }
}

void VersionPage::onActionRemoveTriggered()
{
    const auto row = currentRow();
    if (row >= 0)
    {
        // FIXME: use actual model, not reloading.
        if (!m_profile->remove(row))
        {
            QMessageBox::critical(this, tr("Error"),
                                  tr("Couldn't remove file"));
        }
    }
    updateButtons();
    if (const auto res = m_profile->reload(Net::Mode::Online); !res)
    {
        qCWarning(lcLauncher) << res.error();
    }
    if (m_container)
    {
        m_container->refreshContainer();
    }
}

void VersionPage::onActionInstallModsTriggered()
{
    if (m_container)
    {
        m_container->selectPage(u"mods"_s);
    }
}

void VersionPage::onActionAddToMinecraftJarTriggered()
{
    const auto files = GuiUtil::BrowseForFiles(
        u"jarmod"_s, tr("Select jar mods"), tr("Minecraft.jar mods (*.zip *.jar)"),
        APPLICATION->settings()->get(u"CentralModsDir"_s).toString(),
        this->parentWidget());
    if (!files.empty())
    {
        m_profile->installJarMods(files);
    }
    updateButtons();
}

void VersionPage::onActionReplaceMinecraftJarTriggered()
{
    const auto jar_path = GuiUtil::BrowseForFile(
        u"jar"_s, tr("Select jar"), tr("Minecraft.jar replacement (*.jar)"),
        APPLICATION->settings()->get(u"CentralModsDir"_s).toString(),
        this->parentWidget());
    if (!jar_path.isEmpty())
    {
        m_profile->installCustomJar(jar_path);
    }
    updateButtons();
}

void VersionPage::onActionMoveUpTriggered()
{
    const int row = currentRow();
    if (row < 0)
    {
        return;
    }
    m_profile->move(row, PackProfile::MoveUp);
    updateButtons();
}

void VersionPage::onActionMoveDownTriggered()
{
    const int row = currentRow();
    if (row < 0)
    {
        return;
    }
    m_profile->move(row, PackProfile::MoveDown);
    updateButtons();
}

void VersionPage::onActionChangeVersionTriggered()
{
    const auto version_row = currentRow();
    if (version_row == -1)
    {
        return;
    }
    auto* patch = m_profile->getComponent(version_row);
    if (!patch)
    {
        return;
    }
    const auto name = patch->getName();
    const auto version_list = patch->getVersionList();
    if (!version_list)
    {
        return;
    }
    const auto uid = version_list->uid();
    if (const auto* loader = InstanceOperations::findModLoader(uid);
        loader && loader->filter_by_minecraft && findLoaderDescriptor(uid))
    {
        installLoader(uid);
        return;
    }
    VersionSelectDialog version_dialog(version_list.get(),
                                       tr("Change %1 version").arg(name), this);
    if (uid == "net.fabricmc.intermediary"_L1 || uid == "org.quiltmc.hashed"_L1)
    {
        version_dialog.setEmptyString(
            tr("No intermediary mappings versions are currently available."));
        version_dialog.setEmptyErrorString(
            tr("Couldn't load or download the intermediary mappings version "
               "lists!"));
        version_dialog.setExactFilter(
            BaseVersionList::ParentVersionRole,
            m_profile->getComponentVersion(u"net.minecraft"_s));
    }
    const auto current_version = patch->getVersion();
    if (!current_version.isEmpty())
    {
        version_dialog.setCurrentVersion(current_version);
    }
    if (!version_dialog.exec() || !version_dialog.selectedVersion())
    {
        return;
    }

    qCDebug(lcLauncher) << "Change" << uid << "to"
             << version_dialog.selectedVersion()->descriptor();
    const bool important = (uid == "net.minecraft"_L1);
    m_profile->setComponentVersion(
        uid, version_dialog.selectedVersion()->descriptor(), important);
    if (const auto res = m_profile->resolve(Net::Mode::Online); !res)
    {
        qCWarning(lcLauncher) << res.error();
    }
    if (m_container)
    {
        m_container->refreshContainer();
    }
}

void VersionPage::onActionDownloadAllTriggered()
{
    if (!APPLICATION->accounts()->drmCheck())
    {
        CustomMessageBox::selectable(
            this, tr("Error"),
            tr("Cannot download Minecraft or update instances unless you have "
               "at least "
               "one account added.\nPlease add your Minecraft account."),
            QMessageBox::Warning)
            ->show();
        return;
    }

    auto update_task = m_inst->createUpdateTask(Net::Mode::Online);
    if (!update_task)
    {
        return;
    }
    const QPointer<VersionPage> self(this);
    ProgressDialog progress_dialog(this);
    connect(update_task.get(), &Task::failed, this,
            &VersionPage::onGameUpdateError);
    progress_dialog.execWithTask(update_task.get());
    if (!self)
    {
        return;
    }
    updateButtons();
    if (m_container)
    {
        m_container->refreshContainer();
    }
}

void VersionPage::onInstallLoaderTriggered()
{
    const auto* action = qobject_cast<QAction*>(sender());
    if (!action)
    {
        return;
    }
    installLoader(action->data().toString());
}

void VersionPage::installLoader(const QString& uid)
{
    const LoaderDescriptor* desc = findLoaderDescriptor(uid);
    const auto* loader = InstanceOperations::findModLoader(uid);
    if (!desc || !loader)
    {
        return;
    }

    const auto version_list = APPLICATION->metadataIndex()->get(uid);
    VersionSelectDialog version_dialog(
        version_list.get(),
        QCoreApplication::translate("VersionPage", desc->title), this);
    if (loader->filter_by_minecraft)
    {
        const QString mc_version =
            m_profile->getComponentVersion(u"net.minecraft"_s);
        version_dialog.setExactFilter(BaseVersionList::ParentVersionRole,
                                      mc_version);
        version_dialog.setEmptyString(
            QCoreApplication::translate("VersionPage", desc->empty_text)
                .arg(mc_version));
    }
    else
    {
        version_dialog.setEmptyString(
            QCoreApplication::translate("VersionPage", desc->empty_text));
    }
    version_dialog.setEmptyErrorString(
        QCoreApplication::translate("VersionPage", desc->error_text));

    const auto current_version = m_profile->getComponentVersion(uid);
    if (!current_version.isEmpty())
    {
        version_dialog.setCurrentVersion(current_version);
    }

    if (version_dialog.exec() && version_dialog.selectedVersion())
    {
        m_profile->setComponentVersion(
            uid, version_dialog.selectedVersion()->descriptor());
        if (const auto res = m_profile->resolve(Net::Mode::Online); !res)
    {
        qCWarning(lcLauncher) << res.error();
    }
        preselect(m_profile->rowCount(QModelIndex()) - 1);
        if (m_container)
        {
            m_container->refreshContainer();
        }
    }
}

void VersionPage::onActionAddEmptyTriggered()
{
    NewComponentDialog component_dialog(QString(), QString(), this);
    QStringList blacklist;
    for (int i = 0; i < m_profile->rowCount(); i++)
    {
        blacklist.push_back(m_profile->getComponent(i)->getID());
    }
    component_dialog.setBlacklist(blacklist);
    if (component_dialog.exec())
    {
        qCDebug(lcLauncher) << "name:" << component_dialog.name();
        qCDebug(lcLauncher) << "uid:" << component_dialog.uid();
        m_profile->installEmpty(component_dialog.uid(), component_dialog.name());
    }
}

void VersionPage::onActionLibrariesFolderTriggered()
{
    DesktopServices::openPath(m_inst->getLocalLibraryPath(), true);
}

void VersionPage::onActionMinecraftFolderTriggered()
{
    DesktopServices::openPath(m_inst->gameRoot(), true);
}

void VersionPage::preselect(int row)
{
    if (row < 0)
    {
        row = 0;
    }
    if (row >= m_profile->rowCount(QModelIndex()))
    {
        row = m_profile->rowCount(QModelIndex()) - 1;
    }
    if (row < 0)
    {
        return;
    }
    // The selection model belongs to the filtered model, so map the profile's
    // row to it
    auto* icon_proxy =
        static_cast<QAbstractProxyModel*>(m_filterModel->sourceModel());
    const auto model_index = m_filterModel->mapFromSource(
        icon_proxy->mapFromSource(m_profile->index(row)));
    if (!model_index.isValid())
    {
        ui->packageView->selectionModel()->clearSelection();
        ui->packageView->selectionModel()->clearCurrentIndex();
        updateButtons(-1);
        return;
    }
    ui->packageView->selectionModel()->setCurrentIndex(
        model_index,
        QItemSelectionModel::ClearAndSelect | QItemSelectionModel::Rows);
    updateButtons(row);
}

void VersionPage::onGameUpdateError(QString error)
{
    CustomMessageBox::selectable(this, tr("Error updating instance"), error,
                                 QMessageBox::Warning)
        ->show();
}

Component* VersionPage::current() const
{
    const auto row = currentRow();
    if (row < 0)
    {
        return nullptr;
    }
    return m_profile->getComponent(row);
}

int VersionPage::currentRow() const
{
    if (ui->packageView->selectionModel()->selectedRows().isEmpty())
    {
        return -1;
    }
    // The view shows the filtered model, its rows don't match the rows of the
    // profile
    return m_filterModel
        ->mapToSource(ui->packageView->selectionModel()->selectedRows().first())
        .row();
}

void VersionPage::onActionCustomizeTriggered()
{
    const auto row = currentRow();
    if (row == -1)
    {
        return;
    }
    auto* patch = m_profile->getComponent(row);
    if (!patch || !patch->getVersionFile())
    {
        CustomMessageBox::selectable(
            this, tr("Cannot customize"),
            tr("Component metadata is not loaded yet. Please wait for "
               "metadata to finish loading and try again."),
            QMessageBox::Warning)
            ->exec();
        return;
    }
    if (!m_profile->customize(row))
    {
        CustomMessageBox::selectable(
            this, tr("Customize failed"),
            tr("Failed to create a customized copy of %1.")
                .arg(patch->getName()),
            QMessageBox::Critical)
            ->exec();
    }
    updateButtons();
    preselect(row);
}

void VersionPage::onActionEditTriggered()
{
    auto* component = current();
    if (!component)
    {
        return;
    }
    const auto filename = component->getFilename();
    if (!QFileInfo::exists(filename))
    {
        qCWarning(lcLauncher) << "file" << filename
                   << "can't be opened for editing, doesn't exist!";
        return;
    }
    APPLICATION->openJsonEditor(filename);
}

void VersionPage::onActionRevertTriggered()
{
    const auto row = currentRow();
    if (row == -1)
    {
        return;
    }
    auto* patch = m_profile->getComponent(row);
    if (!m_profile->revertToBase(row))
    {
        const QString name = patch ? patch->getName() : tr("component");
        CustomMessageBox::selectable(
            this, tr("Revert failed"),
            tr("Failed to revert %1 to the base version.").arg(name),
            QMessageBox::Critical)
            ->exec();
    }
    updateButtons();
    preselect(row);
    if (m_container)
    {
        m_container->refreshContainer();
    }
}

void VersionPage::onFilterTextChanged(const QString& text)
{
    m_filterModel->setFilterFixedString(text);
}

#include "VersionPage.moc"

#include "moc_VersionPage.cpp"
