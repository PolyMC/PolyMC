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
#include "Exception.h"
#include "Version.h"
#include "DesktopServices.h"
#include "BaseVersionList.h"
#include "ProblemProvider.h"
#include "net/Mode.h"
#include "tasks/Task.h"

#include "meta/Index.h"
#include "meta/VersionList.h"

using namespace Qt::StringLiterals;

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
    : QMainWindow(parent), ui(new Ui::VersionPage), m_inst(instance)
{
    ui->setupUi(this);

    ui->toolBar->insertSpacer(ui->actionReload);

    m_profile = m_inst->getPackProfile();

    reloadPackProfile();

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

    auto* selection_model = ui->packageView->selectionModel();
    connect(selection_model, &QItemSelectionModel::currentChanged, this,
            &VersionPage::versionCurrent);
    connect(selection_model, &QItemSelectionModel::currentChanged, this,
            &VersionPage::packageCurrent);

    connect(m_profile, &PackProfile::minecraftChanged, this,
            &VersionPage::updateVersionControls);
    controlsEnabled = !m_inst->isRunning();
    updateVersionControls();
    preselect(0);
    connect(m_inst, &BaseInstance::runningStatusChanged, this,
            &VersionPage::updateRunningStatus);
    connect(ui->packageView, &ModListView::customContextMenuRequested, this,
            &VersionPage::showContextMenu);
    connect(ui->filterEdit, &QLineEdit::textChanged, this,
            &VersionPage::onFilterTextChanged);
}

VersionPage::~VersionPage()
{
    delete ui;
}

void VersionPage::showContextMenu(const QPoint& pos)
{
    QPointer<QMenu> menu =
        ui->toolBar->createContextMenu(this, tr("Context menu"));
    menu->exec(ui->packageView->mapToGlobal(pos));
    delete menu.data();
}

void VersionPage::packageCurrent(const QModelIndex& current,
                                 const QModelIndex& /*previous*/)
{
    if (!current.isValid())
    {
        ui->frame->clear();
        return;
    }
    // The view shows the filtered model, its rows don't match the rows of the
    // profile
    const int row = m_filterModel->mapToSource(current).row();
    auto* patch = m_profile->getComponent(row);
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
            problem_text += tr("Error: ");
        }
        else if (problem.m_severity == ProblemSeverity::Warning)
        {
            problem_text += tr("Warning: ");
        }
        problem_text += problem.m_description;
        problem_text += u"\n"_s;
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
    // FIXME: this is a dirty hack
    const auto minecraft_version =
        Version(m_profile->getComponentVersion(u"net.minecraft"_s));

    ui->actionInstall_Forge->setEnabled(controlsEnabled);

    const bool supports_neoforge = minecraft_version >= Version(u"1.20.1"_s);
    ui->actionInstall_NeoForge->setEnabled(controlsEnabled &&
                                           supports_neoforge);

    const bool supports_fabric = minecraft_version >= Version(u"1.14"_s);
    ui->actionInstall_Fabric->setEnabled(controlsEnabled && supports_fabric);

    const bool supports_quilt = minecraft_version >= Version(u"1.14"_s);
    ui->actionInstall_Quilt->setEnabled(controlsEnabled && supports_quilt);

    const bool supports_liteloader = minecraft_version <= Version(u"1.12.2"_s);
    ui->actionInstall_LiteLoader->setEnabled(controlsEnabled &&
                                             supports_liteloader);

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

bool VersionPage::reloadPackProfile()
{
    try
    {
        m_profile->reload(Net::Mode::Online);
        return true;
    }
    catch (const Exception& e)
    {
        QMessageBox::critical(this, tr("Error"), e.cause());
        return false;
    }
    catch (...)
    {
        QMessageBox::critical(this, tr("Error"),
                              tr("Couldn't load the instance profile."));
        return false;
    }
}

void VersionPage::on_actionReload_triggered()
{
    reloadPackProfile();
    if (m_container)
    {
        m_container->refreshContainer();
    }
}

void VersionPage::on_actionRemove_triggered()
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
    reloadPackProfile();
    if (m_container)
    {
        m_container->refreshContainer();
    }
}

void VersionPage::on_actionInstall_mods_triggered()
{
    if (m_container)
    {
        m_container->selectPage(u"mods"_s);
    }
}

void VersionPage::on_actionAdd_to_Minecraft_jar_triggered()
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

void VersionPage::on_actionReplace_Minecraft_jar_triggered()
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

void VersionPage::on_actionMove_up_triggered()
{
    try
    {
        m_profile->move(currentRow(), PackProfile::MoveUp);
    }
    catch (const Exception& e)
    {
        QMessageBox::critical(this, tr("Error"), e.cause());
    }
    updateButtons();
}

void VersionPage::on_actionMove_down_triggered()
{
    try
    {
        m_profile->move(currentRow(), PackProfile::MoveDown);
    }
    catch (const Exception& e)
    {
        QMessageBox::critical(this, tr("Error"), e.cause());
    }
    updateButtons();
}

void VersionPage::on_actionChange_version_triggered()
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
    // FIXME: this is a horrible HACK. Get version filtering information from
    // the actual metadata...
    if (uid == "net.minecraftforge"_L1)
    {
        on_actionInstall_Forge_triggered();
        return;
    }
    else if (uid == "net.neoforged.neoforge"_L1)
    {
        on_actionInstall_NeoForge_triggered();
        return;
    }
    else if (uid == "com.mumfrey.liteloader"_L1)
    {
        on_actionInstall_LiteLoader_triggered();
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
    m_profile->resolve(Net::Mode::Online);
    if (m_container)
    {
        m_container->refreshContainer();
    }
}

void VersionPage::on_actionDownload_All_triggered()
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
    ProgressDialog progress_dialog(this);
    connect(update_task.get(), &Task::failed, this,
            &VersionPage::onGameUpdateError);
    // FIXME: unused return value
    progress_dialog.execWithTask(update_task.get());
    updateButtons();
    if (m_container)
    {
        m_container->refreshContainer();
    }
}

void VersionPage::on_actionInstall_Forge_triggered()
{
    const auto version_list =
        APPLICATION->metadataIndex()->get(u"net.minecraftforge"_s);
    VersionSelectDialog version_dialog(version_list.get(),
                                       tr("Select Forge version"), this);
    version_dialog.setExactFilter(
        BaseVersionList::ParentVersionRole,
        m_profile->getComponentVersion(u"net.minecraft"_s));
    version_dialog.setEmptyString(
        tr("No Forge versions are currently available for Minecraft ") +
        m_profile->getComponentVersion(u"net.minecraft"_s));
    version_dialog.setEmptyErrorString(
        tr("Couldn't load or download the Forge version lists!"));

    const auto current_version =
        m_profile->getComponentVersion(u"net.minecraftforge"_s);
    if (!current_version.isEmpty())
    {
        version_dialog.setCurrentVersion(current_version);
    }

    if (version_dialog.exec() && version_dialog.selectedVersion())
    {
        const auto selected_version = version_dialog.selectedVersion();
        m_profile->setComponentVersion(u"net.minecraftforge"_s,
                                       selected_version->descriptor());
        m_profile->resolve(Net::Mode::Online);
        // m_profile->installVersion();
        preselect(m_profile->rowCount(QModelIndex()) - 1);
        if (m_container)
        {
            m_container->refreshContainer();
        }
    }
}

void VersionPage::on_actionInstall_NeoForge_triggered()
{
    const auto version_list =
        APPLICATION->metadataIndex()->get(u"net.neoforged.neoforge"_s);
    VersionSelectDialog version_dialog(version_list.get(),
                                       tr("Select NeoForge version"), this);
    version_dialog.setExactFilter(
        BaseVersionList::ParentVersionRole,
        m_profile->getComponentVersion(u"net.minecraft"_s));
    version_dialog.setEmptyString(
        tr("No NeoForge versions are currently available for Minecraft ") +
        m_profile->getComponentVersion(u"net.minecraft"_s));
    version_dialog.setEmptyErrorString(
        tr("Couldn't load or download the NeoForge version lists!"));

    const auto current_version =
        m_profile->getComponentVersion(u"net.neoforged.neoforge"_s);
    if (!current_version.isEmpty())
    {
        version_dialog.setCurrentVersion(current_version);
    }

    if (version_dialog.exec() && version_dialog.selectedVersion())
    {
        const auto selected_version = version_dialog.selectedVersion();
        m_profile->setComponentVersion(u"net.neoforged.neoforge"_s,
                                       selected_version->descriptor());
        m_profile->resolve(Net::Mode::Online);
        // m_profile->installVersion();
        preselect(m_profile->rowCount(QModelIndex()) - 1);
        if (m_container)
        {
            m_container->refreshContainer();
        }
    }
}

void VersionPage::on_actionInstall_Fabric_triggered()
{
    const auto version_list =
        APPLICATION->metadataIndex()->get(u"net.fabricmc.fabric-loader"_s);
    VersionSelectDialog version_dialog(
        version_list.get(), tr("Select Fabric Loader version"), this);
    version_dialog.setEmptyString(
        tr("No Fabric Loader versions are currently available."));
    version_dialog.setEmptyErrorString(
        tr("Couldn't load or download the Fabric Loader version lists!"));

    const auto current_version =
        m_profile->getComponentVersion(u"net.fabricmc.fabric-loader"_s);
    if (!current_version.isEmpty())
    {
        version_dialog.setCurrentVersion(current_version);
    }

    if (version_dialog.exec() && version_dialog.selectedVersion())
    {
        const auto selected_version = version_dialog.selectedVersion();
        m_profile->setComponentVersion(u"net.fabricmc.fabric-loader"_s,
                                       selected_version->descriptor());
        m_profile->resolve(Net::Mode::Online);
        preselect(m_profile->rowCount(QModelIndex()) - 1);
        if (m_container)
        {
            m_container->refreshContainer();
        }
    }
}

void VersionPage::on_actionInstall_Quilt_triggered()
{
    const auto version_list =
        APPLICATION->metadataIndex()->get(u"org.quiltmc.quilt-loader"_s);
    VersionSelectDialog version_dialog(version_list.get(),
                                       tr("Select Quilt Loader version"), this);
    version_dialog.setEmptyString(
        tr("No Quilt Loader versions are currently available."));
    version_dialog.setEmptyErrorString(
        tr("Couldn't load or download the Quilt Loader version lists!"));

    const auto current_version =
        m_profile->getComponentVersion(u"org.quiltmc.quilt-loader"_s);
    if (!current_version.isEmpty())
    {
        version_dialog.setCurrentVersion(current_version);
    }

    if (version_dialog.exec() && version_dialog.selectedVersion())
    {
        const auto selected_version = version_dialog.selectedVersion();
        m_profile->setComponentVersion(u"org.quiltmc.quilt-loader"_s,
                                       selected_version->descriptor());
        m_profile->resolve(Net::Mode::Online);
        preselect(m_profile->rowCount(QModelIndex()) - 1);
        if (m_container)
        {
            m_container->refreshContainer();
        }
    }
}

void VersionPage::on_actionAdd_Empty_triggered()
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

void VersionPage::on_actionInstall_LiteLoader_triggered()
{
    const auto version_list =
        APPLICATION->metadataIndex()->get(u"com.mumfrey.liteloader"_s);
    VersionSelectDialog version_dialog(version_list.get(),
                                       tr("Select LiteLoader version"), this);
    version_dialog.setExactFilter(
        BaseVersionList::ParentVersionRole,
        m_profile->getComponentVersion(u"net.minecraft"_s));
    version_dialog.setEmptyString(
        tr("No LiteLoader versions are currently available for Minecraft ") +
        m_profile->getComponentVersion(u"net.minecraft"_s));
    version_dialog.setEmptyErrorString(
        tr("Couldn't load or download the LiteLoader version lists!"));

    const auto current_version =
        m_profile->getComponentVersion(u"com.mumfrey.liteloader"_s);
    if (!current_version.isEmpty())
    {
        version_dialog.setCurrentVersion(current_version);
    }

    if (version_dialog.exec() && version_dialog.selectedVersion())
    {
        const auto selected_version = version_dialog.selectedVersion();
        m_profile->setComponentVersion(u"com.mumfrey.liteloader"_s,
                                       selected_version->descriptor());
        m_profile->resolve(Net::Mode::Online);
        // m_profile->installVersion(version_dialog.selectedVersion());
        preselect(m_profile->rowCount(QModelIndex()) - 1);
        if (m_container)
        {
            m_container->refreshContainer();
        }
    }
}

void VersionPage::on_actionLibrariesFolder_triggered()
{
    DesktopServices::openPath(m_inst->getLocalLibraryPath(), true);
}

void VersionPage::on_actionMinecraftFolder_triggered()
{
    DesktopServices::openPath(m_inst->gameRoot(), true);
}

void VersionPage::versionCurrent(const QModelIndex& current,
                                 const QModelIndex& /*previous*/)
{
    currentIdx = m_filterModel->mapToSource(current).row();
    updateButtons(currentIdx);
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

void VersionPage::on_actionCustomize_triggered()
{
    const auto row = currentRow();
    if (row == -1)
    {
        return;
    }
    auto* patch = m_profile->getComponent(row);
    if (!patch || !patch->getVersionFile())
    {
        // TODO: wait for the update task to finish here...
        return;
    }
    if (!m_profile->customize(row))
    {
        // TODO: some error box here
    }
    updateButtons();
    preselect(currentIdx);
}

void VersionPage::on_actionEdit_triggered()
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

void VersionPage::on_actionRevert_triggered()
{
    const auto row = currentRow();
    if (row == -1)
    {
        return;
    }
    if (!m_profile->revertToBase(row))
    {
        // TODO: some error box here
    }
    updateButtons();
    preselect(currentIdx);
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
