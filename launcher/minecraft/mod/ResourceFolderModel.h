#pragma once

#include <QAbstractListModel>
#include <QDir>
#include <QHash>
#include <QList>
#include <QPointer>
#include <QString>
#include <QStringList>
#include <QStringView>
#include <QVariant>

#include <map>
#include <vector>

#include "Resource.h"
#include "tasks/Task.h"

class QFileSystemWatcher;
class QSortFilterProxyModel;
class QThreadPool;
class QTimer;

/** A basic model for external resources.
 *
 *  This model manages a list of resources. As such, external users of such
 *  resources do not own them, and the resource's lifetime is contingent on the
 *  model's lifetime.
 */
class ResourceFolderModel : public QAbstractListModel
{
    Q_OBJECT
public:
    ResourceFolderModel(QDir dir, bool indexed = false,
                        QObject* parent = nullptr);
    ~ResourceFolderModel() override;

    bool startWatching(const QStringList& paths);
    bool stopWatching(const QStringList& paths);

    virtual bool startWatching();
    virtual bool stopWatching();

    [[nodiscard]] bool isIndexed() const noexcept
    {
        return m_is_indexed;
    }
    [[nodiscard]] QDir indexDir() const
    {
        return {QStringLiteral("%1/.index").arg(m_dir.absolutePath())};
    }

    [[nodiscard]] bool hasResourceFile(QStringView file_name) const;
    virtual bool installResource(QString path);
    virtual bool uninstallResource(QString filename, bool preserve = false);
    virtual bool deleteResources(const QModelIndexList& indexes);
    virtual bool setResourceEnabled(const QModelIndexList& indexes,
                                    EnableAction action);

    [[nodiscard]] QList<Resource*> selectedResources(
        const QModelIndexList& indexes);
    [[nodiscard]] QList<Resource*> allResources();

    /** Creates a new update task and starts it. Returns false if an update is
     *  already underway (scheduling a follow-up update). */
    virtual bool update();

    /** Creates a new parse task, if needed, for 'resource' and starts it. */
    virtual void resolveResource(Resource* resource);

    [[nodiscard]] size_t size() const noexcept
    {
        return m_resources.size();
    }
    [[nodiscard]] bool empty() const noexcept
    {
        return m_resources.empty();
    }
    [[nodiscard]] Resource& at(int index)
    {
        return *m_resources.at(static_cast<size_t>(index));
    }
    [[nodiscard]] const Resource& at(int index) const
    {
        return *m_resources.at(static_cast<size_t>(index));
    }
    [[nodiscard]] const std::vector<Resource::Ptr>& all() const noexcept
    {
        return m_resources;
    }

    [[nodiscard]] const QDir& dir() const noexcept
    {
        return m_dir;
    }

    enum Columns
    {
        ACTIVE_COLUMN = 0,
        NAME_COLUMN,
        DATE_COLUMN,
        NUM_COLUMNS
    };

    [[nodiscard]] int rowCount(const QModelIndex& = {}) const override
    {
        return static_cast<int>(m_resources.size());
    }
    [[nodiscard]] int columnCount(const QModelIndex& = {}) const override
    {
        return NUM_COLUMNS;
    }

    [[nodiscard]] Qt::DropActions supportedDropActions() const override;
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

    QSortFilterProxyModel* createFilterProxyModel(QObject* parent = nullptr);
    [[nodiscard]] SortType columnToSortKey(size_t column) const;
    [[nodiscard]] bool canInteract() const noexcept
    {
        return m_can_interact;
    }
    [[nodiscard]] bool canAdd() const noexcept
    {
        return m_can_interact || m_can_add;
    }

public Q_SLOTS:
    void enableInteraction(bool enabled);
    void disableInteraction(bool disabled)
    {
        enableInteraction(!disabled);
    }
    void enableAdding(bool enabled);

Q_SIGNALS:
    void updateFinished();

protected:
    using ResourceCreateFunc = Resource* (*)(const QFileInfo&);

    template <typename T>
    [[nodiscard]] static Resource* createResource(const QFileInfo& entry)
    {
        return new T(entry);
    }

    [[nodiscard]] Task* createUpdateTask();
    [[nodiscard]] virtual Task* createParseTask(Resource& /*resource*/,
                                                int /*ticket*/)
    {
        return nullptr;
    }
    virtual void applyParseResult(Resource& /*resource*/, Task& /*task*/)
    {
    }
    virtual bool updateUnchangedResource(Resource* current, Resource* updated);

    [[nodiscard]] bool isUpdateLocked(int row) const;
    [[nodiscard]] QVariant sourceIcon(int row) const;
    [[nodiscard]] QString sourceToolTip(int row) const;
    [[nodiscard]] QString updateCheckText(int row) const;
    [[nodiscard]] QString updateCheckToolTip(int row) const;

    template <typename T>
    [[nodiscard]] T& resourceAt(int index)
    {
        return static_cast<T&>(*m_resources.at(static_cast<size_t>(index)));
    }
    template <typename T>
    [[nodiscard]] const T& resourceAt(int index) const
    {
        return static_cast<const T&>(
            *m_resources.at(static_cast<size_t>(index)));
    }

private Q_SLOTS:
    void directoryChanged(const QString& path);
    void onUpdateSucceeded();
    void updateTaskFinished();
    void parseTaskFinished();

private:
    struct ActiveParseTask
    {
        Task::Ptr m_task;
        QPointer<Resource> m_resource;
    };

    void applyUpdates(std::map<QString, Resource::Ptr>& resources);
    void abortParseTaskFor(const Resource& resource);
    void watchIndexDirIfPresent();

protected:
    QList<SortType> m_column_sort_keys = {SortType::ENABLED, SortType::NAME,
                                          SortType::DATE};

    bool m_can_interact = true;
    bool m_can_add = false;
    bool m_is_indexed = false;
    bool m_first_folder_load = true;
    ResourceCreateFunc m_resource_creator = &createResource<Resource>;
    QDir m_dir;
    std::vector<Resource::Ptr> m_resources;

private:
    QFileSystemWatcher* m_watcher = nullptr;
    QTimer* m_watcher_update_timer = nullptr;
    QThreadPool* m_thread_pool = nullptr;
    bool m_is_watching = false;

    Task::Ptr m_current_update_task;
    bool m_scheduled_update = false;

    QHash<QString, int> m_resources_index;
    std::map<int, ActiveParseTask> m_active_parse_tasks;
    QHash<Task*, int> m_parse_task_tickets;
    int m_next_resolution_ticket = 0;
};
