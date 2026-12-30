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

#include "WorldListPage.h"
#include "Logging.h"
#include "ui/dialogs/WorldDataPacksDialog.h"
#include "ui_WorldListPage.h"
#include "minecraft/WorldList.h"
#include "minecraft/World.h"
#include "minecraft/MinecraftInstance.h"

#include <QEvent>
#include <QMenu>
#include <QKeyEvent>
#include <QClipboard>
#include <QMessageBox>
#include <QTreeView>
#include <QInputDialog>
#include <QProcess>
#include <Qt>
#include <QApplication>
#include <QDateTime>
#include <QDebug>
#include <QFileInfo>
#include <QHeaderView>
#include <QItemSelectionModel>
#include <QLineEdit>
#include <QPersistentModelIndex>
#include <QPointer>
#include <QSize>
#include <QSortFilterProxyModel>
#include <QVariant>

#include <cstdint>
#include <memory>
#include <utility>

#include "tools/MCEditTool.h"
#include "FileSystem.h"

#include "ui/GuiUtil.h"
#include "ui/themes/AssetColorSampler.h"
#include "ui/themes/ThemeUtils.h"
#include "DesktopServices.h"

#include "Application.h"

using namespace Qt::StringLiterals;

QIcon WorldListPage::icon() const
{
    return APPLICATION->getThemedIcon(u"worlds"_s);
}

class WorldListProxyModel : public QSortFilterProxyModel
{
    Q_OBJECT

public:
    WorldListProxyModel(QObject* parent) : QSortFilterProxyModel(parent)
    {
    }

    virtual QVariant data(const QModelIndex& index,
                          int role = Qt::DisplayRole) const
    {
        const QModelIndex source_index = mapToSource(index);

        if (index.column() == 0 && role == Qt::DecorationRole)
        {
            const auto* worlds = qobject_cast<WorldList*>(sourceModel());
            if (!worlds)
            {
                return {};
            }
            const auto icon_file =
                worlds->data(source_index, WorldList::IconFileRole).toString();
            if (icon_file.isNull())
            {
                // NOTE: Minecraft uses the same placeholder for servers AND
                // worlds
                return APPLICATION->getThemedIcon(u"unknown_server"_s);
            }
            return QIcon(icon_file);
        }

        return source_index.data(role);
    }
};

WorldListPage::WorldListPage(MinecraftInstance* instance,
                             WorldList* worlds, QWidget* parent)
    : QMainWindow(parent),
      m_inst(instance),
      ui(std::make_unique<Ui::WorldListPage>()),
      m_worlds(worlds)
{
    ui->setupUi(this);
    connect(ui->actionCopy_Seed, &QAction::triggered, this,
            &WorldListPage::onActionCopySeedTriggered);
    connect(ui->actionMCEdit, &QAction::triggered, this,
            &WorldListPage::onActionMCEditTriggered);
    connect(ui->actionRemove, &QAction::triggered, this,
            &WorldListPage::onActionRemoveTriggered);
    connect(ui->actionAdd, &QAction::triggered, this,
            &WorldListPage::onActionAddTriggered);
    connect(ui->actionCopy, &QAction::triggered, this,
            &WorldListPage::onActionCopyTriggered);
    connect(ui->actionRename, &QAction::triggered, this,
            &WorldListPage::onActionRenameTriggered);
    connect(ui->actionRefresh, &QAction::triggered, this,
            &WorldListPage::onActionRefreshTriggered);
    connect(ui->actionView_Folder, &QAction::triggered, this,
            &WorldListPage::onActionViewFolderTriggered);
    connect(ui->actionDatapacks, &QAction::triggered, this,
            &WorldListPage::onActionDatapacksTriggered);
    connect(ui->actionReset_Icon, &QAction::triggered, this,
            &WorldListPage::onActionResetIconTriggered);

    ui->toolBar->insertSpacer(ui->actionRefresh);

    auto* proxy = new WorldListProxyModel(this);
    proxy->setSortCaseSensitivity(Qt::CaseInsensitive);
    proxy->setSourceModel(m_worlds);
    proxy->setSortRole(Qt::UserRole);
    ui->worldTreeView->setSortingEnabled(true);
    ui->worldTreeView->setModel(proxy);
    ui->worldTreeView->installEventFilter(this);
    ui->worldTreeView->setContextMenuPolicy(Qt::CustomContextMenu);
    ui->worldTreeView->setIconSize(QSize(64, 64));
    connect(ui->worldTreeView, &QTreeView::customContextMenuRequested, this,
            &WorldListPage::ShowContextMenu);

    auto* header = ui->worldTreeView->header();
    header->setSectionResizeMode(0, QHeaderView::Stretch);
    header->setSectionResizeMode(1, QHeaderView::ResizeToContents);

    connect(ui->worldTreeView->selectionModel(),
            &QItemSelectionModel::currentChanged, this,
            &WorldListPage::worldChanged);
    connect(APPLICATION, &Application::applicationThemeChanged, this,
            &WorldListPage::updateWorldAccent);
    connect(APPLICATION, &Application::dynamicAccentChanged, this,
            &WorldListPage::updateWorldAccent);
    worldChanged(QModelIndex(), QModelIndex());
}

void WorldListPage::openedImpl()
{
    m_worlds->startWatching();
}

void WorldListPage::closedImpl()
{
    m_worlds->stopWatching();
}

WorldListPage::~WorldListPage()
{
    m_worlds->stopWatching();
}

void WorldListPage::ShowContextMenu(const QPoint& pos)
{
    QPointer<QMenu> menu =
        ui->toolBar->createContextMenu(this, tr("Context menu"));
    menu->exec(ui->worldTreeView->mapToGlobal(pos));
    delete menu.data();
}

QMenu* WorldListPage::createPopupMenu()
{
    QMenu* filtered_menu = QMainWindow::createPopupMenu();
    filtered_menu->removeAction(ui->toolBar->toggleViewAction());
    return filtered_menu;
}

bool WorldListPage::shouldDisplay() const
{
    return true;
}

void WorldListPage::retranslate()
{
    ui->retranslateUi(this);
}

bool WorldListPage::worldListFilter(QKeyEvent* event)
{
    switch (event->key())
    {
        case Qt::Key_Delete:
            onActionRemoveTriggered();
            return true;
        default:
            break;
    }
    return QWidget::eventFilter(ui->worldTreeView, event);
}

bool WorldListPage::eventFilter(QObject* object, QEvent* event)
{
    if (event->type() != QEvent::KeyPress)
    {
        return QWidget::eventFilter(object, event);
    }
    auto* key_event = static_cast<QKeyEvent*>(event);
    if (object == ui->worldTreeView)
    {
        return worldListFilter(key_event);
    }
    return QWidget::eventFilter(object, event);
}

void WorldListPage::onActionRemoveTriggered()
{
    const auto selected_index = getSelectedWorld();

    if (!selected_index.isValid())
    {
        return;
    }

    // The world list can be reloaded while the questions below are shown.
    // Remember which world was picked, so we never delete another one that
    // ended up in its row.
    const QPointer<WorldListPage> self(this);
    QPersistentModelIndex world_index(selected_index);

    if (!worldSafetyNagQuestion(tr("Remove World")) || !self ||
        !world_index.isValid())
    {
        return;
    }

    const auto result = QMessageBox::question(
        this, tr("Are you sure?"),
        tr("This will remove the selected world permanently.\n"
           "The world will be gone forever (A LONG TIME).\n"
           "\n"
           "Do you want to continue?"));
    if (result != QMessageBox::Yes || !self)
    {
        return;
    }
    if (!world_index.isValid())
    {
        return;
    }
    m_worlds->stopWatching();
    m_worlds->deleteWorld(world_index.row());
    m_worlds->startWatching();
}

void WorldListPage::onActionViewFolderTriggered()
{
    DesktopServices::openPath(m_worlds->dir().absolutePath(), true);
}

void WorldListPage::onActionDatapacksTriggered()
{
    const QModelIndex index = getSelectedWorld();

    if (!index.isValid())
    {
        return;
    }

    // datapacks are fine to edit while the world is open

    const auto full_path =
        m_worlds->data(index, WorldList::FolderRole).toString();
    const auto world_name =
        m_worlds->data(index, WorldList::NameRole).toString();

    WorldDataPacksDialog dialog(m_inst,
                                world_name,
                                FS::pathCombine(full_path, u"datapacks"_s),
                                this);

    dialog.exec();
}

void WorldListPage::onActionResetIconTriggered()
{
    const auto selected_index = getSelectedWorld();

    if (!selected_index.isValid())
    {
        return;
    }

    if (m_worlds->resetIcon(selected_index.row()))
    {
        ui->actionReset_Icon->setEnabled(false);
        updateWorldAccent();
    }
}

QModelIndex WorldListPage::getSelectedWorld() const
{
    const auto index = ui->worldTreeView->selectionModel()->currentIndex();

    const auto* proxy =
        static_cast<QSortFilterProxyModel*>(ui->worldTreeView->model());
    return proxy->mapToSource(index);
}

void WorldListPage::onActionCopySeedTriggered()
{
    const QModelIndex index = getSelectedWorld();

    if (!index.isValid())
    {
        return;
    }
    const int64_t seed = m_worlds->data(index, WorldList::SeedRole).toLongLong();
    APPLICATION->clipboard()->setText(QString::number(seed));
}

void WorldListPage::onActionMCEditTriggered()
{
    if (m_mceditStarting)
    {
        return;
    }

    auto* mcedit = APPLICATION->mcedit();

    const QString mcedit_path = mcedit->path();

    const QModelIndex index = getSelectedWorld();

    if (!index.isValid())
    {
        return;
    }

    QPersistentModelIndex world_index(index);
    QPointer<WorldListPage> self(this);
    if (!worldSafetyNagQuestion(tr("Open World in MCEdit")) || !self ||
        !world_index.isValid())
    {
        return;
    }

    const auto full_path =
        m_worlds->data(world_index, WorldList::FolderRole).toString();

    const auto program = mcedit->getProgramPath();
    if (program.size())
    {
#ifdef Q_OS_WIN32
        if (!QProcess::startDetached(program, {full_path}, mcedit_path))
        {
            mceditError();
        }
#else
        m_mceditProcess.reset(new LoggedProcess());
        m_mceditProcess->setDetachable(true);
        m_mceditProcess->setWorkingDirectory(mcedit_path);
        connect(m_mceditProcess.get(), &LoggedProcess::stateChanged, this,
                &WorldListPage::mceditState);
        m_mceditStarting = true;
        m_mceditProcess->start(program, {full_path});
#endif
    }
    else
    {
        QMessageBox::warning(
            this->parentWidget(), tr("No MCEdit found or set up!"),
            tr("You do not have MCEdit set up or it was moved.\nYou can set it "
               "up in the global settings."));
    }
}

void WorldListPage::mceditError()
{
    QMessageBox::warning(
        this->parentWidget(), tr("MCEdit failed to start!"),
        tr("MCEdit failed to start.\nIt may be necessary to reinstall it."));
}

void WorldListPage::mceditState(LoggedProcess::State state)
{
    switch (state)
    {
        case LoggedProcess::NotRunning:
        case LoggedProcess::Starting:
            return;
        case LoggedProcess::Running:
        case LoggedProcess::Finished:
            m_mceditStarting = false;
            return;
        case LoggedProcess::FailedToStart:
        case LoggedProcess::Crashed:
        case LoggedProcess::Aborted:
            m_mceditStarting = false;
            mceditError();
            return;
        default:
            qCWarning(lcLauncher) << "Invalid MCEdit state";
    }
}

void WorldListPage::worldChanged(const QModelIndex& /*current*/,
                                 const QModelIndex& /*previous*/)
{
    const QModelIndex index = getSelectedWorld();
    const bool enable = index.isValid();
    ui->actionCopy_Seed->setEnabled(enable);
    ui->actionMCEdit->setEnabled(enable);
    ui->actionRemove->setEnabled(enable);
    ui->actionCopy->setEnabled(enable);
    ui->actionRename->setEnabled(enable);
    ui->actionDatapacks->setEnabled(enable);
    const bool has_icon = !index.data(WorldList::IconFileRole).isNull();
    ui->actionReset_Icon->setEnabled(enable && has_icon);
    updateWorldAccent();
}

void WorldListPage::updateWorldAccent()
{
    if (!APPLICATION->isDynamicAccentEnabled())
    {
        ThemeUtils::clearSparseAccentPalette(ui->worldTreeView);
        return;
    }

    const QModelIndex index = getSelectedWorld();
    if (!index.isValid())
    {
        ThemeUtils::clearSparseAccentPalette(ui->worldTreeView);
        return;
    }

    const QString icon_file =
        m_worlds->data(index, WorldList::IconFileRole).toString();
    if (icon_file.isEmpty())
    {
        ThemeUtils::clearSparseAccentPalette(ui->worldTreeView);
        return;
    }

    const QFileInfo icon_info(icon_file);
    if (!icon_info.isFile())
    {
        ThemeUtils::clearSparseAccentPalette(ui->worldTreeView);
        return;
    }

    const QString cache_key =
        u"world:"_s + icon_file + u':' +
        QString::number(icon_info.lastModified().toMSecsSinceEpoch());
    const QColor raw_color =
        AssetColorSampler::cachedColorForFile(cache_key, icon_file);
    if (!raw_color.isValid())
    {
        ThemeUtils::clearSparseAccentPalette(ui->worldTreeView);
        return;
    }

    const auto tuned =
        AssetColorSampler::tuneForPalette(raw_color, QApplication::palette());
    ThemeUtils::applySparseAccentPalette(ui->worldTreeView, tuned.m_accent,
                                         QApplication::palette());
}

void WorldListPage::onActionAddTriggered()
{
    const auto files = GuiUtil::BrowseForFiles(
        displayName(), tr("Select a Minecraft world zip"),
        tr("Minecraft World Zip File (*.zip)"), QString(),
        this->parentWidget());
    if (!files.empty())
    {
        m_worlds->stopWatching();
        for (const auto& filename : std::as_const(files))
        {
            m_worlds->installWorld(QFileInfo(filename));
        }
        m_worlds->startWatching();
    }
}

bool WorldListPage::isWorldSafe(const QModelIndex& /*index*/) const
{
    return !m_inst->isRunning();
}

bool WorldListPage::worldSafetyNagQuestion(const QString& action)
{
    if (!isWorldSafe(getSelectedWorld()))
    {
        const auto result = QMessageBox::question(
            this, action,
            tr("Changing a world while Minecraft is running is potentially "
               "unsafe.\nDo you wish to proceed?"));
        if (result == QMessageBox::No)
        {
            return false;
        }
    }
    return true;
}

void WorldListPage::onActionCopyTriggered()
{
    const QModelIndex index = getSelectedWorld();
    if (!index.isValid())
    {
        return;
    }

    QPersistentModelIndex world_index(index);
    QPointer<WorldListPage> self(this);
    if (!worldSafetyNagQuestion(tr("Copy World")) || !self ||
        !world_index.isValid())
    {
        return;
    }

    // Take a copy, the world list can be reloaded while the dialog below is
    // shown, which frees the original
    const auto world_variant =
        m_worlds->data(world_index, WorldList::ObjectRole);
    const auto* world_ptr = static_cast<World*>(world_variant.value<void*>());
    if (!world_ptr)
    {
        return;
    }
    World world = *world_ptr;
    bool ok = false;
    const QString name = QInputDialog::getText(
        this, tr("World name"), tr("Enter a new name for the copy."),
        QLineEdit::Normal, world.name(), &ok);

    if (self && ok && name.length() > 0)
    {
        if (const auto res = world.install(m_worlds->dir().absolutePath(), name);
            !res)
        {
            QMessageBox::warning(this, tr("Copy World"), res.error());
        }
    }
}

void WorldListPage::onActionRenameTriggered()
{
    const QModelIndex index = getSelectedWorld();
    if (!index.isValid())
    {
        return;
    }

    QPersistentModelIndex world_index(index);
    QPointer<WorldListPage> self(this);
    if (!worldSafetyNagQuestion(tr("Rename World")) || !self ||
        !world_index.isValid())
    {
        return;
    }

    // Take a copy, the world list can be reloaded while the dialog below is
    // shown, which frees the original
    const auto world_variant =
        m_worlds->data(world_index, WorldList::ObjectRole);
    const auto* world_ptr = static_cast<World*>(world_variant.value<void*>());
    if (!world_ptr)
    {
        return;
    }
    World world = *world_ptr;

    bool ok = false;
    const QString name = QInputDialog::getText(
        this, tr("World name"), tr("Enter a new world name."),
        QLineEdit::Normal, world.name(), &ok);

    if (self && ok && name.length() > 0)
    {
        if (const auto res = world.rename(name); !res)
        {
            QMessageBox::warning(this, tr("Rename World"), res.error());
        }
    }
}

void WorldListPage::onActionRefreshTriggered()
{
    m_worlds->update();
}

#include "WorldListPage.moc"

#include "moc_WorldListPage.cpp"
