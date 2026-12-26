#pragma once

#include <QAbstractListModel>
#include <QDir>
#include <QFileSystemWatcher>
#include <QHash>
#include <QList>
#include <QMap>
#include <QMutex>
#include <QSet>
#include <QSortFilterProxyModel>
#include <QString>
#include <QStringList>
#include <QThreadPool>
#include <QTimer>
#include <QVariant>

#include <algorithm>
#include <atomic>
#include <map>
#include <utility>
#include <vector>

#include "Resource.h"

#include "tasks/Task.h"

class QSortFilterProxyModel;

/** A basic model for external resources.
 *
 *  This model manages a list of resources. As such, external users of such
 * resources do not own them, and the resource's lifetime is contingent on the
 * model's lifetime.
 *
 *  TODO: Make the resources unique pointers accessible through weak pointers.
 */
class ResourceFolderModel : public QAbstractListModel
{
    Q_OBJECT
public:
    ResourceFolderModel(QDir dir, QObject* parent = nullptr);
    ~ResourceFolderModel() override;

    /** Starts watching the paths for changes.
     *
     *  Returns whether starting to watch all the paths was successful.
     *  If one or more fails, it returns false.
     */
    bool startWatching(const QStringList& paths);

    /** Stops watching the paths for changes.
     *
     *  Returns whether stopping to watch all the paths was successful.
     *  If one or more fails, it returns false.
     */
    bool stopWatching(const QStringList& paths);

    /* Helper methods for subclasses, using a predetermined list of paths. */
    virtual bool startWatching()
    {
        return startWatching({m_dir.absolutePath()});
    }
    virtual bool stopWatching()
    {
        return stopWatching({m_dir.absolutePath()});
    }

    /** Given a path in the system, install that resource, moving it to its
     * place in the instance file hierarchy.
     *
     *  Returns whether the installation was succcessful.
     */
    virtual bool installResource(QString path);

    /** Uninstall (i.e. remove all data about it) a resource, given its file
     * name.
     *
     *  Returns whether the removal was successful.
     */
    virtual bool uninstallResource(QString filename);
    virtual bool deleteResources(const QModelIndexList& indexes);

    /** Applies the given 'action' to the resources in 'indexes'.
     *
     *  Returns whether the action was successfully applied to all resources.
     */
    virtual bool setResourceEnabled(const QModelIndexList& indexes,
                                    EnableAction action);

    /** Creates a new update task and start it. Returns false if no update was
     * done, like when an update is already underway. */
    virtual bool update();

    /** Creates a new parse task, if needed, for 'resource' and start it.*/
    virtual void resolveResource(Resource* resource);

    [[nodiscard]] size_t size() const
    {
        return m_resources.size();
    }
    [[nodiscard]] bool empty() const
    {
        return size() == 0;
    }
    [[nodiscard]] Resource& at(int index)
    {
        return *m_resources.at(static_cast<size_t>(index));
    }
    [[nodiscard]] Resource const& at(int index) const
    {
        return *m_resources.at(static_cast<size_t>(index));
    }
    [[nodiscard]] std::vector<Resource::Ptr> const& all() const
    {
        return m_resources;
    }

    [[nodiscard]] QDir const& dir() const
    {
        return m_dir;
    }

    /** Checks whether there's any parse tasks being done.
     *
     *  Since they can be quite expensive, and are usually done in a separate
     * thread, if we were to destroy the model while having such tasks would
     * introduce an undefined behavior, most likely resulting in a crash.
     */
    [[nodiscard]] bool hasPendingParseTasks() const;

    /* Qt behavior */

    /* Basic columns */
    enum Columns
    {
        ACTIVE_COLUMN = 0,
        NAME_COLUMN,
        DATE_COLUMN,
        NUM_COLUMNS
    };

    [[nodiscard]] int rowCount(const QModelIndex& = {}) const override
    {
        return static_cast<int>(this->size());
    }
    [[nodiscard]] int columnCount(const QModelIndex& = {}) const override
    {
        return NUM_COLUMNS;
    }

    [[nodiscard]] Qt::DropActions supportedDropActions() const override;

    /// flags, mostly to support drag&drop
    [[nodiscard]] Qt::ItemFlags flags(const QModelIndex& index) const override;
    [[nodiscard]] QStringList mimeTypes() const override;
    bool dropMimeData(const QMimeData* data, Qt::DropAction action, int row,
                      int column, const QModelIndex& parent) override;

    [[nodiscard]] bool validateIndex(const QModelIndex& index) const;

    [[nodiscard]] QVariant data(const QModelIndex& index,
                                int role = Qt::DisplayRole) const override;
    bool setData(const QModelIndex& index, const QVariant& value,
                 int role = Qt::EditRole) override;

    [[nodiscard]] QVariant headerData(
        int section, Qt::Orientation orientation,
        int role = Qt::DisplayRole) const override;

    /** This creates a proxy model to filter / sort the model for a UI.
     *
     *  The actual comparisons and filtering are done directly by the Resource,
     * so to modify behavior go there instead!
     */
    QSortFilterProxyModel* createFilterProxyModel(QObject* parent = nullptr);

    [[nodiscard]] SortType columnToSortKey(size_t column) const;

    class ProxyModel : public QSortFilterProxyModel
    {
    public:
        explicit ProxyModel(QObject* parent = nullptr)
            : QSortFilterProxyModel(parent)
        {
        }

    protected:
        [[nodiscard]] bool filterAcceptsRow(
            int row, const QModelIndex& parent) const override;
        [[nodiscard]] bool lessThan(
            const QModelIndex& left,
            const QModelIndex& right) const override;
    };

public Q_SLOTS:
    void enableInteraction(bool enabled);
    void disableInteraction(bool disabled)
    {
        enableInteraction(!disabled);
    }

Q_SIGNALS:
    void updateFinished();

protected:
    /** This creates a new update task to be executed by update().
     *
     *  The task should load and parse all resources necessary, and provide a
     * way of accessing such results.
     *
     *  This Task is normally executed when opening a page, so it shouldn't
     * contain much heavy work. If such work is needed, try using it in the Task
     * create by createParseTask() instead!
     */
    [[nodiscard]] virtual Task* createUpdateTask();

    /** This creates a new parse task to be executed by onUpdateSucceeded().
     *
     *  This task should load and parse all heavy info needed by a resource,
     * such as parsing a manifest. It gets executed in the background, so it
     * slowly updates the UI as tasks get done.
     */
    [[nodiscard]] virtual Task* createParseTask(Resource&)
    {
        return nullptr;
    }

    /** Standard implementation of the model update logic.
     *
     *  It uses set operations to find differences between the current state and
     * the updated state, to act only on those disparities.
     *
     *  The implementation is at the end of this header.
     */
    template <typename T>
    void applyUpdates(const QSet<QString>& current,
                      const QSet<QString>& updated,
                      std::map<QString, T>& resources);

protected Q_SLOTS:
    void directoryChanged(QString);

    /** Called when the update task is successful.
     *
     *  This usually calls static_cast on the specific Task type returned by
     * createUpdateTask, so care must be taken in such cases.
     *  TODO: Figure out a way to express this relationship better without
     * templated classes (Q_OBJECT macro disallows that).
     */
    virtual void onUpdateSucceeded();
    virtual void onUpdateFailed()
    {
    }

    /** Called when the parse task with the given ticket is successful.
     *
     *  This is just a simple reference implementation. You probably want to
     * override it with your own logic in a subclass if the resource is complex
     * and has more stuff to parse.
     */
    virtual void onParseSucceeded(int ticket, QString id);
    virtual void onParseFailed(int /*ticket*/, QString /*id*/)
    {
    }

private Q_SLOTS:
    void parseTaskFinished();

private:
    struct PendingParseTask
    {
        int ticket = 0;
        QPointer<Resource> resource;
        QString resource_id;
    };

    void updateTaskFinished();

protected:
    virtual bool updateUnchangedResource(Resource* /*current*/,
                                         Resource* /*updated*/)
    {
        return false;
    }

    // Represents the relationship between a column's index (represented by the
    // list index), and it's sorting key. As such, the order in with they appear
    // is very important!
    QList<SortType> m_column_sort_keys = {SortType::ENABLED, SortType::NAME,
                                          SortType::DATE};

    bool m_can_interact = true;

    QDir m_dir;
    QFileSystemWatcher m_watcher;
    QTimer m_watcher_update_timer;
    bool m_is_watching = false;

    QMutex m_update_task_mutex;
    Task::Ptr m_current_update_task = nullptr;
    bool m_scheduled_update = false;

    std::vector<Resource::Ptr> m_resources;

    // Represents the relationship between a resource's internal ID and it's row
    // position on the model.
    QMap<QString, int> m_resources_index;

    std::map<int, Task::Ptr> m_active_parse_tasks;
    QHash<Task*, PendingParseTask> m_parse_task_info;
    std::atomic<int> m_next_resolution_ticket = 0;

    QThreadPool m_thread_pool;
};

/* A macro to define useful functions to handle Resource* -> T* more easily on
 * derived classes */
#define RESOURCE_HELPERS(T)                                              \
    [[nodiscard]] T* operator[](size_t index)                            \
    {                                                                    \
        return static_cast<T*>(m_resources[index].get());                \
    }                                                                    \
    [[nodiscard]] T* at(size_t index)                                    \
    {                                                                    \
        return static_cast<T*>(m_resources[index].get());                \
    }                                                                    \
    [[nodiscard]] const T* at(size_t index) const                        \
    {                                                                    \
        return static_cast<const T*>(m_resources.at(index).get());       \
    }                                                                    \
    [[nodiscard]] T* first()                                             \
    {                                                                    \
        return static_cast<T*>(m_resources.front().get());               \
    }                                                                    \
    [[nodiscard]] T* last()                                              \
    {                                                                    \
        return static_cast<T*>(m_resources.back().get());                \
    }                                                                    \
    [[nodiscard]] T* find(const QString& id)                             \
    {                                                                    \
        for (const Resource::Ptr& resource : std::as_const(m_resources)) \
        {                                                                \
            if (resource->internal_id() == id)                           \
            {                                                            \
                return static_cast<T*>(resource.get());                  \
            }                                                            \
        }                                                                \
        return nullptr;                                                  \
    }

/* Template definition to avoid some code duplication */
template <typename T>
void ResourceFolderModel::applyUpdates(const QSet<QString>& current,
                                       const QSet<QString>& updated,
                                       std::map<QString, T>& resources)
{
    // see if the kept resources changed in some way
    {
        QSet<QString> kept_set = current;
        kept_set.intersect(updated);

        for (const auto& kept : kept_set)
        {
            const auto row_it = m_resources_index.constFind(kept);
            Q_ASSERT(row_it != m_resources_index.constEnd());
            const int row = row_it.value();

            auto& new_resource = resources[kept];
            const auto& current_resource =
                m_resources.at(static_cast<size_t>(row));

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
                // no significant change, ignore...
                continue;
            }

            // If the resource is resolving, but something about it changed, we
            // don't want to continue the resolving.
            if (current_resource->isResolving())
            {
                const int ticket = current_resource->resolutionTicket();
                if (const auto task_it = m_active_parse_tasks.find(ticket);
                    task_it != m_active_parse_tasks.end())
                {
                    task_it->second->abort();
                }
            }

            m_resources[static_cast<size_t>(row)] = std::move(new_resource);
            resolveResource(m_resources.at(static_cast<size_t>(row)).get());
            Q_EMIT dataChanged(index(row, 0),
                               index(row, columnCount(QModelIndex()) - 1));
        }
    }

    // remove resources no longer present
    {
        QSet<QString> removed_set = current;
        removed_set.subtract(updated);

        QList<int> removed_rows;
        for (const auto& removed : removed_set)
        {
            removed_rows.append(m_resources_index[removed]);
        }

        std::sort(removed_rows.rbegin(), removed_rows.rend());

        for (const int removed_index : removed_rows)
        {
            const auto removed_it = m_resources.begin() + removed_index;

            Q_ASSERT(removed_it != m_resources.end());
            Q_ASSERT(removed_set.contains((*removed_it)->internal_id()));

            if ((*removed_it)->isResolving())
            {
                const int ticket = (*removed_it)->resolutionTicket();
                if (const auto task_it = m_active_parse_tasks.find(ticket);
                    task_it != m_active_parse_tasks.end())
                {
                    task_it->second->abort();
                }
            }

            beginRemoveRows(QModelIndex(), removed_index, removed_index);
            m_resources.erase(removed_it);
            endRemoveRows();
        }
    }

    // add new resources to the end
    {
        QSet<QString> added_set = updated;
        added_set.subtract(current);

        // When you have a Qt build with assertions turned on, proceeding here
        // will abort the application
        if (added_set.size() > 0)
        {
            const int first_row = static_cast<int>(m_resources.size());
            beginInsertRows(QModelIndex(), first_row,
                            first_row + static_cast<int>(added_set.size()) - 1);

            for (const auto& added : added_set)
            {
                m_resources.push_back(std::move(resources[added]));
                resolveResource(m_resources.back().get());
            }

            endInsertRows();
        }
    }

    // update index
    {
        m_resources_index.clear();
        int row = 0;
        for (const auto& resource : std::as_const(m_resources))
        {
            m_resources_index[resource->internal_id()] = row;
            row++;
        }
    }
}
