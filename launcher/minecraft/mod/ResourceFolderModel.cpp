// SPDX-License-Identifier: GPL-3.0-only
/*
 *  PolyMC - Minecraft Launcher
 *  Copyright (c) 2022 flowln <flowlnlnln@gmail.com>
 *  Copyright (C) 2022 Sefa Eyeoglu <contact@scrumplex.net>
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

#include "ResourceFolderModel.h"
#include "Logging.h"

#include <QChar>
#include <QDebug>
#include <QFile>
#include <QFileInfo>
#include <QFileSystemWatcher>
#include <QMimeData>
#include <QSortFilterProxyModel>
#include <QThreadPool>
#include <QTimer>
#include <QUrl>
#include <QUuid>

#include <array>
#include <optional>
#include <utility>

#include "Application.h"
#include "FileSystem.h"
#include "minecraft/mod/Mod.h"
#include "minecraft/mod/ResourcePack.h"
#include "minecraft/mod/tasks/BasicFolderLoadTask.h"
#include "minecraft/mod/tasks/LocalResourceParseTask.h"
#include "modplatform/ModIndex.h"
#include "modplatform/modrinth/ModrinthSource.h"
#include "tasks/Task.h"

using namespace Qt::StringLiterals;

namespace
{

using Column = ResourceFolderModel::Column;
using Kind = ResourceFolderModel::Kind;

constexpr std::array<Column, 3> k_generic_columns = {
    Column::Active, Column::Name, Column::Date};
constexpr std::array<Column, 6> k_mod_columns = {
    Column::Active, Column::Name,   Column::Version,
    Column::Date,   Column::Source, Column::UpdateChecks};
constexpr std::array<Column, 6> k_pack_columns = {
    Column::Active, Column::Name,   Column::PackFormat,
    Column::Date,   Column::Source, Column::UpdateChecks};
constexpr std::array<Column, 5> k_shader_columns = {
    Column::Active, Column::Name, Column::Date, Column::Source,
    Column::UpdateChecks};

Resource* createGenericResource(const QFileInfo& entry)
{
    return new Resource(entry);
}

Resource* createModResource(const QFileInfo& entry)
{
    return new Mod(entry);
}

Resource* createResourcePackResource(const QFileInfo& entry)
{
    return new ResourcePack(entry, ResourcePack::Kind::Resource);
}

Resource* createDataPackResource(const QFileInfo& entry)
{
    return new ResourcePack(entry, ResourcePack::Kind::Data);
}

Resource* createTexturePackResource(const QFileInfo& entry)
{
    return new ResourcePack(entry, ResourcePack::Kind::Texture);
}

using ResourceCreateFunc = Resource* (*)(const QFileInfo&);

ResourceCreateFunc resourceCreatorForKind(Kind kind)
{
    switch (kind)
    {
        case Kind::Mod:
            return &createModResource;
        case Kind::ResourcePack:
            return &createResourcePackResource;
        case Kind::DataPack:
            return &createDataPackResource;
        case Kind::TexturePack:
            return &createTexturePackResource;
        case Kind::Generic:
        case Kind::ShaderPack:
            return &createGenericResource;
    }
    return &createGenericResource;
}

std::optional<LocalResourceParseTask::Mode> parseModeForKind(Kind kind)
{
    switch (kind)
    {
        case Kind::Mod:
            return LocalResourceParseTask::Mode::Mod;
        case Kind::ResourcePack:
            return LocalResourceParseTask::Mode::ResourcePack;
        case Kind::DataPack:
            return LocalResourceParseTask::Mode::DataPack;
        case Kind::TexturePack:
            return LocalResourceParseTask::Mode::TexturePack;
        case Kind::Generic:
        case Kind::ShaderPack:
            return std::nullopt;
    }
    return std::nullopt;
}

class TaskRunner : public QRunnable
{
public:
    explicit TaskRunner(Task* task) : m_task(task)
    {
    }

    void run() override
    {
        m_task->run();
    }

private:
    Task* m_task;
};

class ResourceProxyModel : public QSortFilterProxyModel
{
public:
    explicit ResourceProxyModel(QObject* parent = nullptr)
        : QSortFilterProxyModel(parent)
    {
    }

protected:
    [[nodiscard]] bool filterAcceptsRow(
        int row, const QModelIndex& /*parent*/) const override
    {
        const auto* model = qobject_cast<ResourceFolderModel*>(sourceModel());
        if (!model)
        {
            return true;
        }
        return model->at(row)->applyFilter(filterRegularExpression());
    }

    [[nodiscard]] bool lessThan(const QModelIndex& left,
                                const QModelIndex& right) const override
    {
        const auto* model = qobject_cast<ResourceFolderModel*>(sourceModel());
        if (!model || !left.isValid() || !right.isValid() ||
            left.column() != right.column())
        {
            return QSortFilterProxyModel::lessThan(left, right);
        }

        const auto column_sort_key = model->columnToSortKey(left.column());
        const Resource* resource_left = model->at(left.row());
        const Resource* resource_right = model->at(right.row());

        const auto compare_result =
            resource_left->compare(*resource_right, column_sort_key);
        if (compare_result.first == 0)
        {
            return QSortFilterProxyModel::lessThan(left, right);
        }

        if (compare_result.second || sortOrder() != Qt::DescendingOrder)
        {
            return compare_result.first < 0;
        }
        return compare_result.first > 0;
    }
};

bool metadataEqual(const Metadata::ModStruct* first,
                   const Metadata::ModStruct* second)
{
    if (first == second)
    {
        return true;
    }
    if (!first || !second)
    {
        return false;
    }
    return first->slug == second->slug && first->name == second->name &&
           first->filename == second->filename && first->side == second->side &&
           first->mode == second->mode && first->url == second->url &&
           first->hash_format == second->hash_format &&
           first->hash == second->hash && first->provider == second->provider &&
           first->file_id == second->file_id &&
           first->project_id == second->project_id &&
           first->api_url == second->api_url &&
           first->do_updates == second->do_updates;
}

QString pickTempFilePath(const QDir& dir, const QString& prefix)
{
    for (int attempt = 0; attempt < 16; ++attempt)
    {
        const QString candidate =
            dir.filePath(prefix + QUuid::createUuid().toString(QUuid::Id128));
        const QFileInfo candidate_info(candidate);
        if (!candidate_info.exists() && !candidate_info.isSymLink() &&
            !candidate_info.isJunction())
        {
            return candidate;
        }
    }
    return {};
}

}  // namespace

ResourceFolderModel::ResourceFolderModel(QDir dir, Kind kind, bool indexed,
                                         QObject* parent, bool read_only)
    : QAbstractListModel(parent),
      m_kind(kind),
      m_is_indexed(indexed),
      m_read_only(read_only),
      m_dir(std::move(dir)),
      m_watcher(new QFileSystemWatcher(this)),
      m_watcher_update_timer(new QTimer(this)),
      m_thread_pool(new QThreadPool(this))
{
    if (!m_read_only)
    {
        FS::ensureFolderPathExists(m_dir.absolutePath());
    }

    m_dir.setFilter(QDir::Readable | QDir::NoDotAndDotDot | QDir::Files |
                    QDir::Dirs);
    m_dir.setSorting(QDir::Name | QDir::IgnoreCase | QDir::LocaleAware);

    m_watcher_update_timer->setSingleShot(true);
    m_watcher_update_timer->setInterval(250);
    connect(m_watcher_update_timer, &QTimer::timeout, this,
            &ResourceFolderModel::update);
    connect(m_watcher, &QFileSystemWatcher::directoryChanged, this,
            &ResourceFolderModel::directoryChanged);
}

ResourceFolderModel::~ResourceFolderModel()
{
    m_watcher_update_timer->stop();
    m_thread_pool->clear();
    if (m_current_update_task)
    {
        m_current_update_task->abort();
    }
    for (const auto& [ticket, entry] : m_active_parse_tasks)
    {
        entry.m_task->abort();
    }
    m_thread_pool->waitForDone();
}

std::span<const ResourceFolderModel::Column> ResourceFolderModel::columns()
    const noexcept
{
    switch (m_kind)
    {
        case Kind::Mod:
            return k_mod_columns;
        case Kind::ResourcePack:
        case Kind::DataPack:
            return k_pack_columns;
        case Kind::ShaderPack:
            return k_shader_columns;
        case Kind::Generic:
        case Kind::TexturePack:
            return k_generic_columns;
    }
    return k_generic_columns;
}

int ResourceFolderModel::columnIndex(Column column) const noexcept
{
    const auto cols = columns();
    for (size_t i = 0; i < cols.size(); ++i)
    {
        if (cols[i] == column)
        {
            return static_cast<int>(i);
        }
    }
    return -1;
}

bool ResourceFolderModel::startWatching()
{
    if (m_read_only)
    {
        return false;
    }
    FS::ensureFolderPathExists(m_dir.absolutePath());
    QStringList paths = {m_dir.absolutePath()};
    if (m_is_indexed)
    {
        m_first_folder_load = true;
        const QDir index_dir = indexDir();
        if (index_dir.exists())
        {
            paths.append(index_dir.absolutePath());
        }
    }
    return startWatching(paths);
}

bool ResourceFolderModel::stopWatching()
{
    if (m_is_indexed)
    {
        return stopWatching({m_dir.absolutePath(), indexDir().absolutePath()});
    }
    return stopWatching({m_dir.absolutePath()});
}

bool ResourceFolderModel::startWatching(const QStringList& paths)
{
    if (m_read_only || m_is_watching)
    {
        return false;
    }

    const auto failed_paths = m_watcher->addPaths(paths);
    for (const auto& path : paths)
    {
        if (failed_paths.contains(path))
        {
            qCDebug(lcMinecraft) << "Failed to start watching " << path;
        }
        else
        {
            qCDebug(lcMinecraft) << "Started watching " << path;
        }
    }

    update();

    m_is_watching =
        !m_watcher->directories().isEmpty() || !m_watcher->files().isEmpty();
    return m_is_watching;
}

bool ResourceFolderModel::stopWatching(const QStringList& paths)
{
    if (!m_is_watching)
    {
        return false;
    }

    m_watcher_update_timer->stop();
    const auto watched_dirs = m_watcher->directories();
    const auto watched_files = m_watcher->files();
    QStringList watched_paths;
    for (const auto& path : paths)
    {
        if (watched_dirs.contains(path) || watched_files.contains(path))
        {
            watched_paths.append(path);
        }
    }

    QStringList failed_paths;
    if (!watched_paths.isEmpty())
    {
        failed_paths = m_watcher->removePaths(watched_paths);
    }
    for (const auto& path : watched_paths)
    {
        if (failed_paths.contains(path))
        {
            qCDebug(lcMinecraft) << "Failed to stop watching " << path;
        }
        else
        {
            qCDebug(lcMinecraft) << "Stopped watching " << path;
        }
    }

    m_is_watching =
        !m_watcher->directories().isEmpty() || !m_watcher->files().isEmpty();
    return failed_paths.isEmpty();
}

bool ResourceFolderModel::hasResourceFile(QStringView filename) const
{
    if (filename.isEmpty())
    {
        return false;
    }
    const QString target = m_dir.filePath(filename.toString());
    return QFileInfo::exists(target) ||
           QFileInfo::exists(Resource::toggleDisabledSuffix(target));
}

Result<> ResourceFolderModel::installResource(QString path)
{
    if (!canAdd())
    {
        return Unexpected(
            tr("Cannot add items while the instance is running."));
    }

    // Remove trailing slash so QFileInfo::fileName() is non-empty
    const QString source_path = FS::normalizePath(path);
    const QFileInfo file_info(source_path);

    if (!file_info.exists() || !file_info.isReadable())
    {
        qCWarning(lcMinecraft)
            << "Caught attempt to install non-existing file or "
               "file-like object:"
            << source_path;
        return Unexpected(tr("File does not exist or is not readable."));
    }
    qCDebug(lcMinecraft) << "Installing: " << file_info.absoluteFilePath();

    Resource resource(file_info);
    if (!resource.valid())
    {
        qCWarning(lcMinecraft)
            << source_path << "is not a valid resource. Ignoring it.";
        return Unexpected(tr("Not a valid resource."));
    }

    const QString new_path =
        FS::normalizePath(m_dir.filePath(file_info.fileName()));
    const QString canonical_source = file_info.canonicalFilePath();
    const QString canonical_new = QFileInfo(new_path).canonicalFilePath();
    if (source_path == new_path ||
        (!canonical_source.isEmpty() && !canonical_new.isEmpty() &&
         canonical_source == canonical_new))
    {
        qCWarning(lcMinecraft) << "Overwriting the mod (" << source_path
                               << ") with itself makes no sense...";
        return Unexpected(tr("Already in this folder."));
    }

    switch (resource.type())
    {
        case ResourceType::SINGLEFILE:
        case ResourceType::ZIPFILE:
        case ResourceType::LITEMOD:
        {
            const QString twin_path = Resource::toggleDisabledSuffix(new_path);
            const QFileInfo target_info(new_path);
            const QFileInfo twin_info(twin_path);
            const bool target_existed = target_info.exists() ||
                                        target_info.isSymLink() ||
                                        target_info.isJunction();
            const bool has_twin =
                twin_path != new_path &&
                (twin_info.exists() || twin_info.isSymLink() ||
                 twin_info.isJunction());
            if (!canInteract() && (target_existed || has_twin))
            {
                qCWarning(lcMinecraft)
                    << "Refusing to overwrite existing resource while "
                       "locked:"
                    << new_path;
                return Unexpected(
                    tr("Cannot overwrite an existing file while the "
                       "instance is running."));
            }

            if (target_info.isDir() || target_info.isJunction())
            {
                qCWarning(lcMinecraft)
                    << "Refusing to overwrite existing directory:" << new_path;
                return Unexpected(
                    tr("Cannot overwrite a directory with a file."));
            }

            if (!FS::ensureFolderPathExists(m_dir.absolutePath()))
            {
                qCCritical(lcMinecraft)
                    << "Failed to create resource directory:"
                    << m_dir.absolutePath();
                return Unexpected(tr("Failed to create resource directory."));
            }

            const QString temp_path =
                pickTempFilePath(m_dir, u".polymc-install-"_s);
            if (temp_path.isEmpty())
            {
                qCCritical(lcMinecraft)
                    << "Failed to pick temporary file name in"
                    << m_dir.absolutePath();
                return Unexpected(tr("Failed to create temporary file."));
            }

            {
                QFile src_file(source_path);
                if (!src_file.copy(temp_path))
                {
                    FS::deletePath(temp_path);
                    qCCritical(lcMinecraft)
                        << "Copy from" << source_path << "to" << new_path
                        << "has failed:" << src_file.errorString();
                    return Unexpected(tr("Failed to copy file: %1")
                                          .arg(src_file.errorString()));
                }
            }

            QString backup_path;
            if (has_twin && target_existed)
            {
                backup_path = pickTempFilePath(m_dir, u".polymc-bak-"_s);
                if (backup_path.isEmpty())
                {
                    FS::deletePath(temp_path);
                    qCCritical(lcMinecraft)
                        << "Failed to pick backup file name in"
                        << m_dir.absolutePath();
                    return Unexpected(tr("Failed to create temporary file."));
                }
                if (!FS::replaceFile(new_path, backup_path))
                {
                    FS::deletePath(temp_path);
                    qCCritical(lcMinecraft) << "Failed to back up existing file"
                                            << new_path << "to" << backup_path;
                    return Unexpected(
                        tr("Failed to back up existing file before replace."));
                }
            }

            if (!FS::replaceFile(temp_path, new_path))
            {
                FS::deletePath(temp_path);
                if (!backup_path.isEmpty() &&
                    !FS::replaceFile(backup_path, new_path))
                {
                    qCCritical(lcMinecraft)
                        << "Failed to restore backup" << backup_path << "to"
                        << new_path;
                }
                qCCritical(lcMinecraft) << "Failed to replace" << new_path
                                        << "with" << temp_path;
                return Unexpected(tr("Failed to replace existing file."));
            }

            if (has_twin)
            {
                QFile twin_file(twin_path);
                if (!twin_file.remove())
                {
                    if (!backup_path.isEmpty())
                    {
                        if (!FS::replaceFile(backup_path, new_path))
                        {
                            qCCritical(lcMinecraft)
                                << "Failed to restore backup" << backup_path
                                << "to" << new_path;
                        }
                    }
                    else if (!FS::deletePath(new_path))
                    {
                        qCCritical(lcMinecraft)
                            << "Failed to roll back installed file" << new_path;
                    }
                    if (!m_is_watching)
                    {
                        update();
                    }
                    qCCritical(lcMinecraft)
                        << "Cleaning up alternate location (" << twin_path
                        << ") was unsuccessful!" << twin_file.errorString();
                    return Unexpected(tr("Failed to remove existing file: %1")
                                          .arg(twin_file.errorString()));
                }
                qCDebug(lcMinecraft) << twin_path << "has been deleted.";
            }

            if (!backup_path.isEmpty())
            {
                FS::deletePath(backup_path);
            }

            FS::updateTimestamp(new_path);

            if (!m_is_watching)
            {
                update();
            }

            return {};
        }
        case ResourceType::FOLDER:
        {
            if (QFile::exists(new_path))
            {
                qCDebug(lcMinecraft) << "Ignoring folder '" << source_path
                                     << "', it would merge with" << new_path;
                return Unexpected(
                    tr("A folder with the same name already exists."));
            }

            if (!FS::copy(source_path, new_path).run())
            {
                qCWarning(lcMinecraft)
                    << "Copy of folder from" << source_path << "to" << new_path
                    << "has (potentially partially) failed.";
                return Unexpected(tr("Failed to copy folder."));
            }

            if (!m_is_watching)
            {
                update();
            }

            return {};
        }
        default:
            break;
    }
    return Unexpected(tr("Unsupported resource type."));
}

bool ResourceFolderModel::uninstallResource(QString filename, bool preserve)
{
    if (m_read_only)
    {
        return false;
    }
    Resource* target = nullptr;
    const QString alternate = Resource::toggleDisabledSuffix(filename);
    for (auto& resource : m_resources)
    {
        const QString name = resource->fileinfo().fileName();
        if (name == filename)
        {
            target = resource.get();
            break;
        }
        if (!target && name == alternate)
        {
            target = resource.get();
        }
    }
    if (!target)
    {
        return false;
    }

    bool destroyed = false;
    if (m_is_indexed)
    {
        QDir index_dir = indexDir();
        destroyed = target->destroy(index_dir, preserve);
    }
    else
    {
        destroyed = target->destroy();
    }
    update();
    return destroyed;
}

bool ResourceFolderModel::deleteResources(const QModelIndexList& indexes)
{
    if (!canInteract())
    {
        return false;
    }

    if (indexes.isEmpty())
    {
        return true;
    }

    bool succeeded = true;
    for (const auto& model_index : indexes)
    {
        if (!validateIndex(model_index) || model_index.column() != 0)
        {
            continue;
        }

        auto& resource = m_resources.at(static_cast<size_t>(model_index.row()));
        bool destroyed = false;
        if (m_is_indexed)
        {
            QDir index_dir = indexDir();
            destroyed = resource->destroy(index_dir);
        }
        else
        {
            destroyed = resource->destroy();
        }
        if (!destroyed)
        {
            succeeded = false;
        }
    }

    update();
    return succeeded;
}

QList<Resource*> ResourceFolderModel::selectedResources(
    const QModelIndexList& indexes)
{
    QList<Resource*> selected;
    for (const auto& model_index : indexes)
    {
        if (!validateIndex(model_index) || model_index.column() != 0)
        {
            continue;
        }
        selected.push_back(
            m_resources.at(static_cast<size_t>(model_index.row())).get());
    }
    return selected;
}

QList<Resource*> ResourceFolderModel::allResources()
{
    QList<Resource*> resources;
    resources.reserve(static_cast<qsizetype>(m_resources.size()));
    for (const auto& resource : std::as_const(m_resources))
    {
        resources.append(resource.get());
    }
    return resources;
}

QList<Mod*> ResourceFolderModel::allMods()
{
    Q_ASSERT(m_kind == Kind::Mod);
    QList<Mod*> mods;
    mods.reserve(static_cast<qsizetype>(m_resources.size()));
    for (const auto& resource : std::as_const(m_resources))
    {
        mods.append(static_cast<Mod*>(resource.get()));
    }
    return mods;
}

bool ResourceFolderModel::updateUnchangedResource(Resource* current,
                                                  Resource* updated)
{
    if (!m_is_indexed)
    {
        return false;
    }
    const bool metadata_changed =
        !metadataEqual(current->metadata().get(), updated->metadata().get());
    const bool status_changed = current->status() != updated->status();
    if (!metadata_changed && !status_changed)
    {
        return false;
    }

    auto new_metadata = updated->metadata();
    current->setMetadata(std::move(new_metadata));
    current->setStatus(updated->status());
    return true;
}

bool ResourceFolderModel::isUpdateLocked(int row) const
{
    const auto metadata = at(row)->metadata();
    return metadata && metadata->do_updates == "false"_L1;
}

QVariant ResourceFolderModel::sourceIcon(int row) const
{
    const auto metadata = at(row)->metadata();
    if (!metadata)
    {
        return {};
    }
    if (metadata->provider == ModPlatform::Provider::FLAME)
    {
        return APPLICATION->getThemedIcon(u"flame"_s);
    }

    auto source = Modrinth::findSource(metadata->api_url);
    if (!source)
    {
        source = Modrinth::Source();
        source->api_url = metadata->api_url;
    }
    return Modrinth::sourceIcon(*source);
}

QString ResourceFolderModel::sourceToolTip(int row) const
{
    const Resource* resource = at(row);
    const auto metadata = resource->metadata();
    if (!metadata)
    {
        return {};
    }
    if (metadata->provider == ModPlatform::Provider::MODRINTH &&
        !Modrinth::findSource(metadata->api_url))
    {
        return tr("%1 (not in your Modrinth sources)")
            .arg(resource->provider());
    }
    return resource->provider();
}

QString ResourceFolderModel::updateCheckText(int row) const
{
    const auto metadata = at(row)->metadata();
    if (metadata && metadata->hasDoUpdates() &&
        metadata->do_updates == "true"_L1)
    {
        return tr("Yes");
    }
    return tr("No");
}

QString ResourceFolderModel::updateCheckToolTip(int row) const
{
    const auto metadata = at(row)->metadata();
    if (metadata && metadata->hasDoUpdates() &&
        metadata->do_updates == "true"_L1)
    {
        return tr("Update checks are enabled");
    }
    if (!metadata)
    {
        return tr("No update metadata");
    }
    return tr("Update checks are disabled");
}

QString ResourceFolderModel::packFormatToolTip() const
{
    if (m_kind == Kind::DataPack)
    {
        //: The string being explained by this is in the format: ID
        //: (Lower version - Upper version)
        return tr(
            "The data pack format ID, as well as the Minecraft "
            "versions it was designed for.");
    }
    //: The string being explained by this is in the format: ID
    //: (Lower version - Upper version)
    return tr(
        "The resource pack format ID, as well as the Minecraft "
        "versions it was designed for.");
}

bool ResourceFolderModel::setResourceEnabled(const QModelIndexList& indexes,
                                             EnableAction action)
{
    if (!canInteract())
    {
        return false;
    }

    if (indexes.isEmpty())
    {
        return true;
    }

    bool succeeded = true;
    for (const auto& model_index : indexes)
    {
        if (!validateIndex(model_index) || model_index.column() != 0)
        {
            continue;
        }

        const int row = model_index.row();
        auto& resource = m_resources[static_cast<size_t>(row)];

        const QString old_id = resource->internal_id();
        if (!resource->enable(action))
        {
            succeeded = false;
            continue;
        }

        const QString new_id = resource->internal_id();
        m_resources_index.remove(old_id);
        m_resources_index[new_id] = row;

        Q_EMIT dataChanged(index(row, 0),
                           index(row, columnCount(QModelIndex()) - 1));
    }

    return succeeded;
}

bool ResourceFolderModel::update()
{
    watchIndexDirIfPresent();

    if (m_current_update_task)
    {
        m_scheduled_update = true;
        return false;
    }

    m_current_update_task.reset(createUpdateTask());
    if (!m_current_update_task)
    {
        return false;
    }

    connect(m_current_update_task.get(), &Task::succeeded, this,
            &ResourceFolderModel::onUpdateSucceeded,
            Qt::ConnectionType::QueuedConnection);
    connect(m_current_update_task.get(), &Task::finished, this,
            &ResourceFolderModel::updateTaskFinished,
            Qt::ConnectionType::QueuedConnection);

    m_thread_pool->start(new TaskRunner(m_current_update_task.get()));
    return true;
}

void ResourceFolderModel::updateTaskFinished()
{
    m_current_update_task.reset();
    if (m_scheduled_update)
    {
        m_scheduled_update = false;
        update();
    }
    else
    {
        Q_EMIT updateFinished();
    }
}

void ResourceFolderModel::resolveResource(Resource* resource)
{
    if (!resource || !resource->shouldResolve())
    {
        return;
    }

    const auto parse_mode = parseModeForKind(m_kind);
    if (!parse_mode)
    {
        return;
    }

    const int ticket = m_next_resolution_ticket++;
    auto* task = new LocalResourceParseTask(*parse_mode, resource->type(),
                                            resource->fileinfo());

    resource->setResolving(true, ticket);
    m_active_parse_tasks.emplace(ticket,
                                 ActiveParseTask{Task::Ptr(task), resource});
    m_parse_task_tickets.insert(task, ticket);

    connect(task, &Task::finished, this,
            &ResourceFolderModel::parseTaskFinished,
            Qt::ConnectionType::QueuedConnection);

    m_thread_pool->start(new TaskRunner(task));
}

void ResourceFolderModel::parseTaskFinished()
{
    auto* task_raw = qobject_cast<Task*>(sender());
    if (!task_raw)
    {
        return;
    }

    const auto ticket_it = m_parse_task_tickets.find(task_raw);
    if (ticket_it == m_parse_task_tickets.end())
    {
        return;
    }

    const int ticket = ticket_it.value();
    m_parse_task_tickets.erase(ticket_it);

    const auto task_it = m_active_parse_tasks.find(ticket);
    Q_ASSERT(task_it != m_active_parse_tasks.end());

    ActiveParseTask entry = std::move(task_it->second);
    m_active_parse_tasks.erase(task_it);

    Resource* resource = entry.m_resource.get();
    if (!resource)
    {
        if (m_active_parse_tasks.empty())
        {
            Q_EMIT parseFinished();
        }
        return;
    }

    const bool succeeded = entry.m_task->wasSuccessful();
    if (succeeded)
    {
        static_cast<LocalResourceParseTask*>(entry.m_task.get())
            ->applyTo(*resource);
        const QString id = resource->internal_id();
        if (const auto row_it = m_resources_index.constFind(id);
            row_it != m_resources_index.constEnd())
        {
            const int row = row_it.value();
            Q_EMIT dataChanged(index(row),
                               index(row, columnCount(QModelIndex()) - 1));
        }
    }

    if (entry.m_resource && entry.m_resource->resolutionTicket() == ticket)
    {
        resource->finishResolving(succeeded || resource->isResolved());
    }
    if (m_active_parse_tasks.empty())
    {
        Q_EMIT parseFinished();
    }
}

void ResourceFolderModel::abortParseTaskFor(const Resource& resource)
{
    if (!resource.isResolving())
    {
        return;
    }
    const auto task_it = m_active_parse_tasks.find(resource.resolutionTicket());
    if (task_it != m_active_parse_tasks.end())
    {
        task_it->second.m_task->abort();
    }
}

void ResourceFolderModel::applyUpdates(
    std::map<QString, Resource::Ptr>& resources)
{
    QList<int> removed_rows;
    for (int row = 0; row < static_cast<int>(m_resources.size()); ++row)
    {
        const auto& current_resource = m_resources[static_cast<size_t>(row)];
        const auto it = resources.find(current_resource->internal_id());
        if (it == resources.end())
        {
            removed_rows.append(row);
            continue;
        }

        auto new_resource = std::move(it->second);
        resources.erase(it);

        if (new_resource->dateTimeChanged() ==
            current_resource->dateTimeChanged())
        {
            if (updateUnchangedResource(current_resource.get(),
                                        new_resource.get()))
            {
                Q_EMIT dataChanged(
                    index(row, 0),
                    index(row, columnCount(QModelIndex()) - 1));
            }
            continue;
        }

        abortParseTaskFor(*current_resource);
        m_resources[static_cast<size_t>(row)] = std::move(new_resource);
        resolveResource(m_resources[static_cast<size_t>(row)].get());
        Q_EMIT dataChanged(index(row, 0),
                           index(row, columnCount(QModelIndex()) - 1));
    }

    for (auto it = removed_rows.rbegin(); it != removed_rows.rend(); ++it)
    {
        const int removed_index = *it;
        const auto removed_it = m_resources.begin() + removed_index;
        abortParseTaskFor(**removed_it);

        beginRemoveRows(QModelIndex(), removed_index, removed_index);
        m_resources.erase(removed_it);
        endRemoveRows();
    }

    if (!resources.empty())
    {
        const int first_row = static_cast<int>(m_resources.size());
        beginInsertRows(QModelIndex(), first_row,
                        first_row + static_cast<int>(resources.size()) - 1);

        for (auto& [id, resource] : resources)
        {
            m_resources.push_back(std::move(resource));
            resolveResource(m_resources.back().get());
        }

        endInsertRows();
    }

    m_resources_index.clear();
    m_resources_index.reserve(static_cast<qsizetype>(m_resources.size()));
    for (int row = 0; row < static_cast<int>(m_resources.size()); ++row)
    {
        m_resources_index.insert(
            m_resources[static_cast<size_t>(row)]->internal_id(), row);
    }
}

void ResourceFolderModel::onUpdateSucceeded()
{
    if (!m_current_update_task)
    {
        return;
    }
    applyUpdates(
        static_cast<BasicFolderLoadTask*>(m_current_update_task.get())
            ->result()
            .resources);
}

Task* ResourceFolderModel::createUpdateTask()
{
    auto* task = new BasicFolderLoadTask(
        m_dir, m_is_indexed ? indexDir() : QDir(), m_is_indexed,
        m_first_folder_load && !m_read_only, resourceCreatorForKind(m_kind));
    m_first_folder_load = false;
    return task;
}

void ResourceFolderModel::watchIndexDirIfPresent()
{
    if (!m_is_watching || !m_is_indexed)
    {
        return;
    }

    const QString index_path = indexDir().absolutePath();
    if (!QDir(index_path).exists() ||
        m_watcher->directories().contains(index_path))
    {
        return;
    }

    if (m_watcher->addPath(index_path))
    {
        qCDebug(lcMinecraft) << "Started watching " << index_path;
    }
    else
    {
        qCDebug(lcMinecraft) << "Failed to start watching " << index_path;
    }
}

void ResourceFolderModel::directoryChanged(const QString& /*path*/)
{
    watchIndexDirIfPresent();
    m_watcher_update_timer->start();
}

Qt::DropActions ResourceFolderModel::supportedDropActions() const
{
    if (!canAdd())
    {
        return Qt::IgnoreAction;
    }
    return Qt::CopyAction | Qt::MoveAction;
}

Qt::ItemFlags ResourceFolderModel::flags(const QModelIndex& index) const
{
    Qt::ItemFlags flags = QAbstractListModel::flags(index);
    if (canAdd())
    {
        flags |= Qt::ItemIsDropEnabled;
    }
    else
    {
        flags &= ~Qt::ItemIsDropEnabled;
    }
    if (canInteract() && index.isValid())
    {
        flags |= Qt::ItemIsUserCheckable;
    }
    return flags;
}

QStringList ResourceFolderModel::mimeTypes() const
{
    return {u"text/uri-list"_s};
}

bool ResourceFolderModel::dropMimeData(const QMimeData* data,
                                       Qt::DropAction action, int, int,
                                       const QModelIndex&)
{
    if (!canAdd())
    {
        return false;
    }

    if (action == Qt::IgnoreAction)
    {
        return true;
    }

    if (!data || !(action & supportedDropActions()))
    {
        return false;
    }

    if (data->hasUrls())
    {
        const auto urls = data->urls();
        for (const auto& url : std::as_const(urls))
        {
            if (!url.isLocalFile())
            {
                continue;
            }
            if (auto res = installResource(url.toLocalFile()); !res)
            {
                qCWarning(lcMinecraft)
                    << "Failed to install dropped resource"
                    << url.toLocalFile() << ":" << res.error();
            }
        }
        return true;
    }
    return false;
}

bool ResourceFolderModel::validateIndex(const QModelIndex& index) const
{
    if (!index.isValid())
    {
        return false;
    }

    const int row = index.row();
    const int column = index.column();
    return row >= 0 && static_cast<size_t>(row) < m_resources.size() &&
           column >= 0 && static_cast<size_t>(column) < columns().size();
}

QVariant ResourceFolderModel::data(const QModelIndex& index, int role) const
{
    if (!validateIndex(index))
    {
        return {};
    }

    const int row = index.row();
    const Column column = columns()[static_cast<size_t>(index.column())];
    const Resource* resource = at(row);

    switch (role)
    {
        case Qt::DisplayRole:
            switch (column)
            {
                case Column::Name:
                    return resource->name();
                case Column::Version:
                {
                    switch (resource->type())
                    {
                        case ResourceType::FOLDER:
                            return tr("Folder");
                        case ResourceType::SINGLEFILE:
                            return tr("File");
                        default:
                            return static_cast<const Mod*>(resource)->version();
                    }
                }
                case Column::PackFormat:
                    return static_cast<const ResourcePack*>(resource)
                        ->toString();
                case Column::Date:
                    return resource->dateTimeChanged();
                case Column::UpdateChecks:
                    return updateCheckText(row);
                case Column::Active:
                case Column::Source:
                    return {};
            }
            return {};

        case Qt::ToolTipRole:
            if (column == Column::Version && isUpdateLocked(row))
            {
                return tr("Update checks are disabled for this mod");
            }
            if (column == Column::PackFormat)
            {
                if (isUpdateLocked(row))
                {
                    return tr("Update checks are disabled for this pack");
                }
                return packFormatToolTip();
            }
            if (column == Column::Name && m_kind == Kind::ShaderPack &&
                isUpdateLocked(row))
            {
                return tr("Update checks are disabled for this shader pack");
            }
            if (column == Column::Source && resource->metadata())
            {
                return sourceToolTip(row);
            }
            if (column == Column::UpdateChecks)
            {
                return updateCheckToolTip(row);
            }
            return resource->internal_id();

        case Qt::DecorationRole:
            if (isUpdateLocked(row) &&
                (column == Column::Version || column == Column::PackFormat ||
                 (column == Column::Name && m_kind == Kind::ShaderPack)))
            {
                return APPLICATION->getThemedIcon(u"status-locked"_s);
            }
            if (column == Column::Source)
            {
                return sourceIcon(row);
            }
            return {};

        case Qt::CheckStateRole:
            if (column == Column::Active)
            {
                return resource->enabled() ? Qt::Checked : Qt::Unchecked;
            }
            return {};

        default:
            return {};
    }
}

bool ResourceFolderModel::setData(const QModelIndex& index,
                                  const QVariant& /*value*/, int role)
{
    if (!validateIndex(index))
    {
        return false;
    }

    if (role == Qt::CheckStateRole)
    {
        return setResourceEnabled({index}, EnableAction::TOGGLE);
    }

    return false;
}

QVariant ResourceFolderModel::headerData(int section,
                                         Qt::Orientation /*orientation*/,
                                         int role) const
{
    const auto cols = columns();
    if (section < 0 || static_cast<size_t>(section) >= cols.size())
    {
        return {};
    }
    const Column column = cols[static_cast<size_t>(section)];

    switch (role)
    {
        case Qt::DisplayRole:
            switch (column)
            {
                case Column::Active:
                case Column::Source:
                    return QString();
                case Column::Name:
                    return tr("Name");
                case Column::Version:
                    return tr("Version");
                case Column::PackFormat:
                    return tr("Pack Format");
                case Column::Date:
                    return (m_kind == Kind::Generic ||
                            m_kind == Kind::TexturePack)
                               ? tr("Last modified")
                               : tr("Last changed");
                case Column::UpdateChecks:
                    return tr("Update checks");
            }
            return {};

        case Qt::ToolTipRole:
            switch (column)
            {
                case Column::Active:
                    switch (m_kind)
                    {
                        case Kind::Mod:
                            return tr("Is the mod enabled?");
                        case Kind::ResourcePack:
                            return tr(
                                "Is the resource pack enabled? (Only valid for "
                                "ZIPs)");
                        case Kind::DataPack:
                            return tr(
                                "Is the data pack enabled? (Only valid for "
                                "ZIPs)");
                        case Kind::ShaderPack:
                            return tr("Is the shader pack enabled?");
                        case Kind::Generic:
                        case Kind::TexturePack:
                            //: Here, resource is a generic term for external
                            //: resources, like Mods, Resource Packs, Shader
                            //: Packs, etc.
                            return tr("Is the resource enabled?");
                    }
                    return {};

                case Column::Name:
                    switch (m_kind)
                    {
                        case Kind::Mod:
                            return tr("The name of the mod.");
                        case Kind::ResourcePack:
                            return tr("The name of the resource pack.");
                        case Kind::DataPack:
                            return tr("The name of the data pack.");
                        case Kind::ShaderPack:
                            return tr("The name of the shader pack.");
                        case Kind::Generic:
                        case Kind::TexturePack:
                            //: Here, resource is a generic term for external
                            //: resources, like Mods, Resource Packs, Shader
                            //: Packs, etc.
                            return tr("The name of the resource.");
                    }
                    return {};

                case Column::Version:
                    return tr("The version of the mod.");

                case Column::PackFormat:
                    return packFormatToolTip();

                case Column::Date:
                    switch (m_kind)
                    {
                        case Kind::Mod:
                            return tr(
                                "The date and time this mod was last changed "
                                "(or added).");
                        case Kind::ResourcePack:
                            return tr(
                                "The date and time this resource pack was last "
                                "changed (or added).");
                        case Kind::DataPack:
                            return tr(
                                "The date and time this data pack was last "
                                "changed (or added).");
                        case Kind::ShaderPack:
                            return tr(
                                "The date and time this shader pack was last "
                                "changed (or added).");
                        case Kind::Generic:
                        case Kind::TexturePack:
                            //: Here, resource is a generic term for external
                            //: resources, like Mods, Resource Packs, Shader
                            //: Packs, etc.
                            return tr(
                                "The date and time this resource was last "
                                "changed (or added).");
                    }
                    return {};

                case Column::Source:
                    switch (m_kind)
                    {
                        case Kind::Mod:
                            return tr("The source of the mod.");
                        case Kind::ResourcePack:
                            return tr("The source of the resource pack.");
                        case Kind::DataPack:
                            return tr("The source of the data pack.");
                        case Kind::ShaderPack:
                            return tr("The source of the shader pack.");
                        case Kind::Generic:
                        case Kind::TexturePack:
                            return {};
                    }
                    return {};

                case Column::UpdateChecks:
                    return tr("Are update checks enabled?");
            }
            return {};

        default:
            return {};
    }
}

QSortFilterProxyModel* ResourceFolderModel::createFilterProxyModel(
    QObject* parent)
{
    return new ResourceProxyModel(parent);
}

SortType ResourceFolderModel::columnToSortKey(size_t column) const
{
    const auto cols = columns();
    Q_ASSERT(column < cols.size());
    switch (cols[column])
    {
        case Column::Active:
            return SortType::ENABLED;
        case Column::Name:
            return SortType::NAME;
        case Column::Version:
            return SortType::VERSION;
        case Column::PackFormat:
            return SortType::PACK_FORMAT;
        case Column::Date:
            return SortType::DATE;
        case Column::Source:
            return SortType::PROVIDER;
        case Column::UpdateChecks:
            return SortType::DO_UPDATES;
    }
    return SortType::NAME;
}

void ResourceFolderModel::enableInteraction(bool enabled)
{
    if (m_can_interact == enabled)
    {
        return;
    }

    m_can_interact = enabled;
    if (!m_resources.empty())
    {
        Q_EMIT dataChanged(index(0, 0),
                           index(static_cast<int>(m_resources.size()) - 1,
                                 columnCount(QModelIndex()) - 1));
    }
}

void ResourceFolderModel::enableAdding(bool enabled)
{
    m_can_add = enabled;
}

#include "moc_ResourceFolderModel.cpp"
