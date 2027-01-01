// SPDX-License-Identifier: GPL-3.0-only
/*
 *  PolyMC - Minecraft Launcher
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

#include "WorldList.h"
#include "Logging.h"

#include <FileSystem.h>
#include <Qt>
#include <QMimeData>
#include <QUrl>
#include <QLocale>
#include <QString>
#include <QFileSystemWatcher>
#include <QDebug>
#include <QtConcurrentRun>

#include <filesystem>
#include <system_error>
#include <utility>

using namespace Qt::StringLiterals;

namespace
{
std::filesystem::path worldListToFsPath(const QString& path) noexcept
{
#ifdef Q_OS_WIN32
    return std::filesystem::path(
        QDir::toNativeSeparators(path).toStdWString());
#else
    return std::filesystem::path(QFile::encodeName(path).toStdString());
#endif
}

QList<World> scanDirectoryForModel(const QString& path)
{
    auto res = WorldList::scanDirectory(path);
    if (!res)
    {
        qCWarning(lcMinecraft) << "Failed to scan worlds directory" << path
                               << ":" << res.error();
        return {};
    }
    return std::move(res).value();
}

void installWorlds(const QList<QFileInfo>& files, const QString& destination)
{
    for (const QFileInfo& file : files)
    {
        qCDebug(lcMinecraft) << "installing: " << file.absoluteFilePath();
        auto world = World::fromPath(file);
        if (!world)
        {
            qCWarning(lcMinecraft) << "Skipping invalid world"
                                   << file.absoluteFilePath() << ":"
                                   << world.error();
            continue;
        }
        if (const auto res = world.value().install(destination); !res)
        {
            qCWarning(lcMinecraft) << "Failed to install world"
                                   << file.absoluteFilePath() << ":"
                                   << res.error();
        }
    }
}
}  // namespace

Result<QList<World>> WorldList::scanDirectory(const QString& path)
{
    if (path.isEmpty())
    {
        return Unexpected(tr("Saves directory path is empty."));
    }

    const QString clean_path = QDir::cleanPath(path);
    const QFileInfo dir_info(clean_path);
    const bool is_junction = dir_info.isJunction();
    const std::filesystem::path fs_path = worldListToFsPath(clean_path);
    std::error_code link_ec;
    const auto link_status = std::filesystem::symlink_status(fs_path, link_ec);
    if (!is_junction &&
        link_status.type() == std::filesystem::file_type::not_found)
    {
        const QString parent_path = dir_info.path();
        if (!parent_path.isEmpty() && parent_path != clean_path)
        {
            const bool parent_is_junction = QFileInfo(parent_path).isJunction();
            const std::filesystem::path parent_fs_path =
                worldListToFsPath(parent_path);
            std::error_code parent_link_ec;
            const auto parent_link_status = std::filesystem::symlink_status(
                parent_fs_path, parent_link_ec);
            if (!parent_is_junction &&
                parent_link_status.type() ==
                    std::filesystem::file_type::not_found)
            {
                return QList<World>{};
            }
            if (!parent_is_junction && parent_link_ec)
            {
                return Unexpected(
                    tr("Unable to inspect game folder: %1")
                        .arg(QString::fromStdString(parent_link_ec.message())));
            }
            std::error_code parent_ec;
            const auto parent_status =
                std::filesystem::status(parent_fs_path, parent_ec);
            if (parent_status.type() == std::filesystem::file_type::not_found)
            {
                return Unexpected(
                    tr("Game folder path is a broken symbolic link."));
            }
            if (parent_ec)
            {
                return Unexpected(
                    tr("Unable to access game folder: %1")
                        .arg(QString::fromStdString(parent_ec.message())));
            }
            if (parent_status.type() != std::filesystem::file_type::directory)
            {
                return Unexpected(tr("Game folder path is not a directory."));
            }
        }
        return QList<World>{};
    }
    if (!is_junction && link_ec)
    {
        return Unexpected(
            tr("Unable to inspect saves directory: %1")
                .arg(QString::fromStdString(link_ec.message())));
    }

    std::error_code target_ec;
    const auto target_status = std::filesystem::status(fs_path, target_ec);
    if (target_status.type() == std::filesystem::file_type::not_found)
    {
        return Unexpected(
            tr("Saves directory path is a broken symbolic link."));
    }
    if (target_ec)
    {
        return Unexpected(
            tr("Unable to access saves directory: %1")
                .arg(QString::fromStdString(target_ec.message())));
    }
    if (target_status.type() != std::filesystem::file_type::directory)
    {
        return Unexpected(tr("Saves path is not a directory."));
    }

    std::error_code iter_ec;
    const std::filesystem::directory_iterator iter(fs_path, iter_ec);
    (void)iter;
    if (iter_ec)
    {
        return Unexpected(
            tr("Unable to read saves directory: %1")
                .arg(QString::fromStdString(iter_ec.message())));
    }

    QDir dir(clean_path);
    dir.setFilter(QDir::Readable | QDir::NoDotAndDotDot | QDir::Files |
                  QDir::Dirs);
    dir.setSorting(QDir::Name | QDir::IgnoreCase | QDir::LocaleAware);

    QList<World> worlds;
    const auto folder_contents = dir.entryInfoList();
    for (const QFileInfo& entry : folder_contents)
    {
        if (!entry.isDir())
        {
            continue;
        }

        if (auto world = World::fromPath(entry); world)
        {
            worlds.append(std::move(world).value());
        }
    }
    return worlds;
}

WorldList::WorldList(const QString& dir, bool read_only)
    : QAbstractListModel(), m_read_only(read_only), m_dir(dir)
{
    if (!m_read_only)
    {
        FS::ensureFolderPathExists(m_dir.absolutePath());
    }
    m_dir.setFilter(QDir::Readable | QDir::NoDotAndDotDot | QDir::Files |
                    QDir::Dirs);
    m_dir.setSorting(QDir::Name | QDir::IgnoreCase | QDir::LocaleAware);
    m_watcher = new QFileSystemWatcher(this);
    is_watching = false;
    connect(m_watcher, &QFileSystemWatcher::directoryChanged, this,
            &WorldList::directoryChanged);
    connect(&m_update_watcher, &QFutureWatcher<QList<World>>::finished, this,
            &WorldList::updateFinished);
    connect(&m_install_watcher, &QFutureWatcher<void>::finished, this,
            &WorldList::installFinished);
}

WorldList::~WorldList()
{
    disconnect(&m_update_watcher, nullptr, this, nullptr);
    disconnect(&m_install_watcher, nullptr, this, nullptr);
    if (m_update_watcher.isRunning())
    {
        m_update_watcher.waitForFinished();
    }
    if (m_install_watcher.isRunning())
    {
        m_install_watcher.waitForFinished();
    }
}

void WorldList::updateFinished()
{
    beginResetModel();
    worlds = m_update_watcher.result();
    endResetModel();
    if (m_update_pending)
    {
        m_update_pending = false;
        update();
    }
}

void WorldList::startWatching()
{
    if (is_watching || m_read_only)
    {
        return;
    }
    FS::ensureFolderPathExists(m_dir.absolutePath());
    update();
    is_watching = m_watcher->addPath(m_dir.absolutePath());
    if (is_watching)
    {
        qCDebug(lcMinecraft) << "Started watching " << m_dir.absolutePath();
    }
    else
    {
        qCDebug(lcMinecraft) << "Failed to start watching " << m_dir.absolutePath();
    }
}

void WorldList::stopWatching()
{
    if (!is_watching)
    {
        return;
    }
    is_watching = !m_watcher->removePath(m_dir.absolutePath());
    if (!is_watching)
    {
        qCDebug(lcMinecraft) << "Stopped watching " << m_dir.absolutePath();
    }
    else
    {
        qCDebug(lcMinecraft) << "Failed to stop watching " << m_dir.absolutePath();
    }
}

bool WorldList::update()
{
    if (!isValid())
    {
        return false;
    }

    if (m_update_watcher.isRunning())
    {
        m_update_pending = true;
        return true;
    }
    m_update_watcher.setFuture(
        QtConcurrent::run(scanDirectoryForModel, m_dir.absolutePath()));
    return true;
}

void WorldList::directoryChanged(QString /*path*/)
{
    update();
}

bool WorldList::isValid()
{
    return m_dir.exists() && m_dir.isReadable();
}

bool WorldList::deleteWorld(int index)
{
    if (m_read_only || index >= worlds.size() || index < 0)
    {
        return false;
    }
    World& world = worlds[index];
    if (world.destroy())
    {
        beginRemoveRows(QModelIndex(), index, index);
        worlds.removeAt(index);
        endRemoveRows();
        Q_EMIT changed();
        return true;
    }
    return false;
}

bool WorldList::deleteWorlds(int first, int last)
{
    if (m_read_only || first < 0 || last < first || last >= worlds.size())
    {
        return false;
    }
    bool all_succeeded = true;
    bool any_removed = false;
    for (int row = last; row >= first; --row)
    {
        if (worlds[row].destroy())
        {
            beginRemoveRows(QModelIndex(), row, row);
            worlds.removeAt(row);
            endRemoveRows();
            any_removed = true;
        }
        else
        {
            all_succeeded = false;
        }
    }
    if (any_removed)
    {
        Q_EMIT changed();
    }
    return all_succeeded;
}

bool WorldList::resetIcon(int row)
{
    if (m_read_only || row >= worlds.size() || row < 0)
    {
        return false;
    }
    World& world = worlds[row];
    if (world.resetIcon())
    {
        Q_EMIT dataChanged(index(row), index(row), {WorldList::IconFileRole});
        return true;
    }
    return false;
}

int WorldList::columnCount(const QModelIndex& /*parent*/) const
{
    return 4;
}

QVariant WorldList::data(const QModelIndex& index, int role) const
{
    if (!index.isValid())
    {
        return QVariant();
    }

    const int row = index.row();
    const int column = index.column();

    if (row < 0 || row >= worlds.size())
    {
        return QVariant();
    }

    const auto& world = worlds[row];
    switch (role)
    {
        case Qt::DisplayRole:
            switch (column)
            {
                case NameColumn:
                    return world.name();

                case GameModeColumn:
                    return world.gameType().toTranslatedString();

                case LastPlayedColumn:
                    return world.lastPlayed();

                case SizeColumn:
                    return QLocale().formattedDataSize(world.bytes());

                default:
                    return QVariant();
            }

        case Qt::UserRole:
            switch (column)
            {
                case SizeColumn:
                    return QVariant::fromValue<qlonglong>(world.bytes());

                default:
                    return data(index, Qt::DisplayRole);
            }

        case Qt::ToolTipRole:
        {
            return world.folderName();
        }
        case FolderRole:
        {
            return QDir::toNativeSeparators(
                dir().absoluteFilePath(world.folderName()));
        }
        case SeedRole:
        {
            return QVariant::fromValue<qlonglong>(world.seed());
        }
        case NameRole:
        {
            return world.name();
        }
        case GameModeRole:
        {
            return world.gameType().toTranslatedString();
        }
        case LastPlayedRole:
        {
            return world.lastPlayed();
        }
        case SizeRole:
        {
            return QVariant::fromValue<qlonglong>(world.bytes());
        }
        case IconFileRole:
        {
            return world.iconFile();
        }
        default:
            return QVariant();
    }
}

std::optional<World> WorldList::worldAt(int row) const
{
    if (row < 0 || row >= worlds.size())
    {
        return std::nullopt;
    }
    return worlds[row];
}

QVariant WorldList::headerData(int section, Qt::Orientation orientation,
                               int role) const
{
    if (orientation != Qt::Horizontal)
    {
        return QVariant();
    }
    switch (role)
    {
        case Qt::DisplayRole:
            switch (section)
            {
                case NameColumn:
                    return tr("Name");
                case GameModeColumn:
                    return tr("Game Mode");
                case LastPlayedColumn:
                    return tr("Last Played");
                case SizeColumn:
                    //: World size on disk
                    return tr("Size");
                default:
                    return QVariant();
            }

        case Qt::ToolTipRole:
            switch (section)
            {
                case NameColumn:
                    return tr("The name of the world.");
                case GameModeColumn:
                    return tr("Game mode of the world.");
                case LastPlayedColumn:
                    return tr("Date and time the world was last played.");
                case SizeColumn:
                    return tr("Size of the world on disk.");
                default:
                    return QVariant();
            }
        default:
            return QVariant();
    }
}

QStringList WorldList::mimeTypes() const
{
    QStringList types;
    types << u"text/uri-list"_s;
    return types;
}

QMimeData* WorldList::mimeData(const QModelIndexList& indexes) const
{
    auto* mime = new QMimeData();
    if (indexes.isEmpty())
    {
        return mime;
    }

    QList<QUrl> urls;
    for (const auto& model_index : indexes)
    {
        if (model_index.column() != 0)
        {
            continue;
        }
        const int row = model_index.row();
        if (row < 0 || row >= this->worlds.size())
        {
            continue;
        }
        const auto& world = this->worlds[row];
        if (!world.isOnFS())
        {
            continue;
        }
        urls.append(QUrl::fromLocalFile(world.container().absoluteFilePath()));
    }
    if (!urls.isEmpty())
    {
        mime->setUrls(urls);
    }
    return mime;
}

Qt::ItemFlags WorldList::flags(const QModelIndex& index) const
{
    const Qt::ItemFlags default_flags = QAbstractListModel::flags(index);
    if (m_read_only)
    {
        return default_flags;
    }
    if (index.isValid())
    {
        return Qt::ItemIsUserCheckable | Qt::ItemIsDragEnabled |
               Qt::ItemIsDropEnabled | default_flags;
    }
    else
    {
        return Qt::ItemIsDropEnabled | default_flags;
    }
}

Qt::DropActions WorldList::supportedDragActions() const
{
    if (m_read_only)
    {
        return Qt::IgnoreAction;
    }
    // move to other mod lists or VOID
    return Qt::MoveAction;
}

Qt::DropActions WorldList::supportedDropActions() const
{
    if (m_read_only)
    {
        return Qt::IgnoreAction;
    }
    // copy from outside, move from within and other mod lists
    return Qt::CopyAction | Qt::MoveAction;
}

void WorldList::installWorld(const QFileInfo& filename)
{
    if (m_read_only)
    {
        return;
    }
    qCDebug(lcMinecraft) << "installing: " << filename.absoluteFilePath();
    auto world = World::fromPath(filename);
    if (!world)
    {
        qCWarning(lcMinecraft) << "Failed to read world"
                               << filename.absoluteFilePath() << ":"
                               << world.error();
        return;
    }
    if (const auto res = world.value().install(m_dir.absolutePath()); !res)
    {
        qCWarning(lcMinecraft) << "Failed to install world"
                               << filename.absoluteFilePath() << ":"
                               << res.error();
    }
}

void WorldList::startPendingInstalls()
{
    QList<QFileInfo> batch;
    batch.swap(m_pending_installs);
    m_install_watcher.setFuture(
        QtConcurrent::run(installWorlds, batch, m_dir.absolutePath()));
}

void WorldList::installFinished()
{
    if (!m_pending_installs.isEmpty())
    {
        startPendingInstalls();
        return;
    }
    if (m_resume_watching_after_install)
    {
        m_resume_watching_after_install = false;
        startWatching();
    }
    else
    {
        update();
    }
}

bool WorldList::queueWorldInstalls(const QList<QFileInfo>& files)
{
    if (m_read_only)
    {
        return false;
    }
    const auto existing = m_dir.entryInfoList();
    QList<QFileInfo> to_install;
    for (const auto& info : files)
    {
        if (!existing.contains(info))
        {
            to_install.append(info);
        }
    }
    if (to_install.isEmpty())
    {
        return false;
    }
    if (is_watching)
    {
        m_resume_watching_after_install = true;
        stopWatching();
    }
    m_pending_installs.append(to_install);
    if (!m_install_watcher.isRunning())
    {
        startPendingInstalls();
    }
    return true;
}

bool WorldList::dropMimeData(const QMimeData* data, Qt::DropAction action,
                             int /*row*/, int /*column*/,
                             const QModelIndex& /*parent*/)
{
    if (m_read_only)
    {
        return false;
    }
    if (action == Qt::IgnoreAction)
    {
        return true;
    }
    // check if the action is supported
    if (!data || !(action & supportedDropActions()))
    {
        return false;
    }
    // files dropped from outside?
    if (data->hasUrls())
    {
        const auto urls = data->urls();
        QList<QFileInfo> to_install;
        for (const auto& url : urls)
        {
            // only local files may be dropped...
            if (!url.isLocalFile())
            {
                continue;
            }
            to_install.append(QFileInfo(url.toLocalFile()));
        }
        queueWorldInstalls(to_install);
        return true;
    }
    return false;
}

#include "moc_WorldList.cpp"
