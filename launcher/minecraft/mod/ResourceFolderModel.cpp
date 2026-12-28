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

#include <utility>

#include "Application.h"
#include "FileSystem.h"
#include "minecraft/mod/tasks/BasicFolderLoadTask.h"
#include "modplatform/ModIndex.h"
#include "modplatform/modrinth/ModrinthSource.h"
#include "tasks/Task.h"

using namespace Qt::StringLiterals;

namespace
{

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
        return model->at(row).applyFilter(filterRegularExpression());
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
        const auto& resource_left = model->at(left.row());
        const auto& resource_right = model->at(right.row());

        const auto compare_result =
            resource_left.compare(resource_right, column_sort_key);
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

}  // namespace

ResourceFolderModel::ResourceFolderModel(QDir dir, bool indexed,
                                         QObject* parent)
    : QAbstractListModel(parent),
      m_is_indexed(indexed),
      m_dir(std::move(dir)),
      m_watcher(new QFileSystemWatcher(this)),
      m_watcher_update_timer(new QTimer(this)),
      m_thread_pool(new QThreadPool(this))
{
    FS::ensureFolderPathExists(m_dir.absolutePath());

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

bool ResourceFolderModel::startWatching()
{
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
    if (m_is_watching)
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

bool ResourceFolderModel::hasResourceFile(QStringView file_name) const
{
    if (file_name.isEmpty())
    {
        return false;
    }
    const QString target = m_dir.filePath(file_name.toString());
    return QFileInfo::exists(target) ||
           QFileInfo::exists(Resource::toggleDisabledSuffix(target));
}

bool ResourceFolderModel::installResource(QString path)
{
    if (!canAdd())
    {
        return false;
    }

    // NOTE: fix for GH-1178: remove trailing slash to avoid issues with using
    // the empty result of QFileInfo::fileName
    const QString source_path = FS::normalizePath(path);
    const QFileInfo file_info(source_path);

    if (!file_info.exists() || !file_info.isReadable())
    {
        qCWarning(lcMinecraft) << "Caught attempt to install non-existing file or "
                                  "file-like object:"
                               << source_path;
        return false;
    }
    qCDebug(lcMinecraft) << "Installing: " << file_info.absoluteFilePath();

    Resource resource(file_info);
    if (!resource.valid())
    {
        qCWarning(lcMinecraft) << source_path
                               << "is not a valid resource. Ignoring it.";
        return false;
    }

    const QString new_path =
        FS::normalizePath(m_dir.filePath(file_info.fileName()));
    if (source_path == new_path)
    {
        qCWarning(lcMinecraft) << "Overwriting the mod (" << source_path
                               << ") with itself makes no sense...";
        return false;
    }

    switch (resource.type())
    {
        case ResourceType::SINGLEFILE:
        case ResourceType::ZIPFILE:
        case ResourceType::LITEMOD:
        {
            // When full interaction is locked (e.g. instance running), only
            // allow adding brand-new files without deleting/overwriting
            // existing ones that the game may have open.
            for (const QString& old_path :
                 {new_path, Resource::toggleDisabledSuffix(new_path)})
            {
                if (!QFile::exists(old_path))
                {
                    continue;
                }
                if (!m_can_interact)
                {
                    qCWarning(lcMinecraft)
                        << "Refusing to overwrite existing resource while "
                           "locked:"
                        << old_path;
                    return false;
                }
                if (!QFile::remove(old_path))
                {
                    qCCritical(lcMinecraft)
                        << "Cleaning up new location (" << old_path
                        << ") was unsuccessful!";
                    return false;
                }
                qCDebug(lcMinecraft) << old_path << "has been deleted.";
            }

            if (!QFile::copy(source_path, new_path))
            {
                qCCritical(lcMinecraft) << "Copy from" << source_path << "to"
                                        << new_path << "has failed.";
                return false;
            }

            FS::updateTimestamp(new_path);

            if (!m_is_watching)
            {
                update();
            }

            return true;
        }
        case ResourceType::FOLDER:
        {
            if (QFile::exists(new_path))
            {
                qCDebug(lcMinecraft) << "Ignoring folder '" << source_path
                                     << "', it would merge with" << new_path;
                return false;
            }

            if (!FS::copy(source_path, new_path).run())
            {
                qCWarning(lcMinecraft)
                    << "Copy of folder from" << source_path << "to" << new_path
                    << "has (potentially partially) failed.";
                return false;
            }

            if (!m_is_watching)
            {
                update();
            }

            return true;
        }
        default:
            break;
    }
    return false;
}

bool ResourceFolderModel::uninstallResource(QString filename, bool preserve)
{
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
    if (!m_can_interact)
    {
        return false;
    }

    if (indexes.isEmpty())
    {
        return true;
    }

    for (const auto& model_index : indexes)
    {
        if (!validateIndex(model_index) || model_index.column() != 0)
        {
            continue;
        }

        auto& resource = m_resources.at(static_cast<size_t>(model_index.row()));
        if (m_is_indexed)
        {
            QDir index_dir = indexDir();
            resource->destroy(index_dir);
        }
        else
        {
            resource->destroy();
        }
    }

    update();
    return true;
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
    const auto metadata = at(row).metadata();
    return metadata && metadata->do_updates == "false"_L1;
}

QVariant ResourceFolderModel::sourceIcon(int row) const
{
    const auto metadata = at(row).metadata();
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
    const auto& resource = at(row);
    const auto metadata = resource.metadata();
    if (!metadata)
    {
        return {};
    }
    if (metadata->provider == ModPlatform::Provider::MODRINTH &&
        !Modrinth::findSource(metadata->api_url))
    {
        return tr("%1 (not in your Modrinth sources)").arg(resource.provider());
    }
    return resource.provider();
}

QString ResourceFolderModel::updateCheckText(int row) const
{
    const auto metadata = at(row).metadata();
    if (metadata && metadata->hasDoUpdates() &&
        metadata->do_updates == "true"_L1)
    {
        return tr("Yes");
    }
    return tr("No");
}

QString ResourceFolderModel::updateCheckToolTip(int row) const
{
    const auto metadata = at(row).metadata();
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

bool ResourceFolderModel::setResourceEnabled(const QModelIndexList& indexes,
                                             EnableAction action)
{
    if (!m_can_interact)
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

        // Preserve the row, but change its ID
        const QString old_id = resource->internal_id();
        if (!resource->enable(action))
        {
            succeeded = false;
            continue;
        }

        const QString new_id = resource->internal_id();
        if (m_resources_index.contains(new_id))
        {
            // FIXME: https://github.com/PolyMC/PolyMC/issues/550
        }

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

    const int ticket = m_next_resolution_ticket++;
    auto* task = createParseTask(*resource, ticket);
    if (!task)
    {
        return;
    }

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

    if (!entry.m_resource)
    {
        return;
    }

    const bool succeeded = entry.m_task->wasSuccessful();
    if (succeeded)
    {
        applyParseResult(*entry.m_resource, *entry.m_task);
        const QString id = entry.m_resource->internal_id();
        if (const auto row_it = m_resources_index.constFind(id);
            row_it != m_resources_index.constEnd())
        {
            const int row = row_it.value();
            Q_EMIT dataChanged(index(row),
                               index(row, columnCount(QModelIndex()) - 1));
        }
    }

    if (entry.m_resource->resolutionTicket() == ticket)
    {
        entry.m_resource->finishResolving(succeeded ||
                                          entry.m_resource->isResolved());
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
    // Pass 1: inspect existing items (keep/update or mark for removal)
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

    // Pass 2: remove rows no longer present (reverse order preserves indices)
    for (auto it = removed_rows.rbegin(); it != removed_rows.rend(); ++it)
    {
        const int removed_index = *it;
        const auto removed_it = m_resources.begin() + removed_index;
        abortParseTaskFor(**removed_it);

        beginRemoveRows(QModelIndex(), removed_index, removed_index);
        m_resources.erase(removed_it);
        endRemoveRows();
    }

    // Pass 3: append newly discovered resources remaining in the map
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

    // Pass 4: rebuild ID -> row index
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
        static_cast<BasicFolderLoadTask&>(*m_current_update_task)
            .result()
            .resources);
}

Task* ResourceFolderModel::createUpdateTask()
{
    auto* task = new BasicFolderLoadTask(
        m_dir, m_is_indexed ? indexDir() : QDir(), m_is_indexed,
        m_first_folder_load, m_resource_creator);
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
    // copy from outside, move from within and other resource lists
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
    if (m_can_interact && index.isValid())
    {
        flags |= Qt::ItemIsUserCheckable;
    }
    return flags;
}

QStringList ResourceFolderModel::mimeTypes() const
{
    QStringList types;
    types << u"text/uri-list"_s;
    return types;
}

bool ResourceFolderModel::dropMimeData(const QMimeData* data,
                                       Qt::DropAction action, int, int,
                                       const QModelIndex&)
{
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
            installResource(url.toLocalFile());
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
    return row >= 0 && static_cast<size_t>(row) < m_resources.size();
}

QVariant ResourceFolderModel::data(const QModelIndex& index, int role) const
{
    if (!validateIndex(index))
    {
        return {};
    }

    const int row = index.row();
    const int column = index.column();

    switch (role)
    {
        case Qt::DisplayRole:
            switch (column)
            {
                case NAME_COLUMN:
                    return m_resources[static_cast<size_t>(row)]->name();
                case DATE_COLUMN:
                    return m_resources[static_cast<size_t>(row)]
                        ->dateTimeChanged();
                default:
                    return {};
            }
        case Qt::ToolTipRole:
            return m_resources[static_cast<size_t>(row)]->internal_id();
        case Qt::CheckStateRole:
            switch (column)
            {
                case ACTIVE_COLUMN:
                    return m_resources[static_cast<size_t>(row)]->enabled()
                               ? Qt::Checked
                               : Qt::Unchecked;
                default:
                    return {};
            }
        default:
            return {};
    }
}

bool ResourceFolderModel::setData(const QModelIndex& index,
                                  const QVariant& /*value*/, int role)
{
    const int row = index.row();
    if (row < 0 || row >= rowCount(index) || !index.isValid())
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
    switch (role)
    {
        case Qt::DisplayRole:
            switch (section)
            {
                case NAME_COLUMN:
                    return tr("Name");
                case DATE_COLUMN:
                    return tr("Last modified");
                default:
                    return {};
            }
        case Qt::ToolTipRole:
        {
            switch (section)
            {
                case ACTIVE_COLUMN:
                    //: Here, resource is a generic term for external resources,
                    //: like Mods, Resource Packs, Shader Packs, etc.
                    return tr("Is the resource enabled?");
                case NAME_COLUMN:
                    //: Here, resource is a generic term for external resources,
                    //: like Mods, Resource Packs, Shader Packs, etc.
                    return tr("The name of the resource.");
                case DATE_COLUMN:
                    //: Here, resource is a generic term for external resources,
                    //: like Mods, Resource Packs, Shader Packs, etc.
                    return tr(
                        "The date and time this resource was last changed (or "
                        "added).");
                default:
                    return {};
            }
        }
        default:
            break;
    }

    return {};
}

QSortFilterProxyModel* ResourceFolderModel::createFilterProxyModel(
    QObject* parent)
{
    return new ResourceProxyModel(parent);
}

SortType ResourceFolderModel::columnToSortKey(size_t column) const
{
    Q_ASSERT(m_column_sort_keys.size() == columnCount());
    return m_column_sort_keys.at(static_cast<qsizetype>(column));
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
