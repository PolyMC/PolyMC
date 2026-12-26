#pragma once

#include <QDir>
#include <QFileInfo>
#include <QMap>
#include <QObject>
#include <QString>
#include <QThread>

#include <atomic>
#include <map>
#include <memory>

#include "minecraft/mod/MetadataHandler.h"
#include "minecraft/mod/Resource.h"

#include "tasks/Task.h"

/** Folder load task for external resources, with optional .index metadata
 *  reconciliation (matching ModFolderLoadTask).
 */
class BasicFolderLoadTask : public Task
{
    Q_OBJECT
public:
    struct Result
    {
        std::map<QString, Resource::Ptr> resources;
    };

    [[nodiscard]] Result& result() noexcept
    {
        return m_result;
    }
    [[nodiscard]] const Result& result() const noexcept
    {
        return m_result;
    }

public:
    using CreateFunc = Resource* (*)(const QFileInfo&);
    using CreateFromMetadataFunc = Resource* (*)(const QDir&,
                                                 const Metadata::ModStruct&);

    BasicFolderLoadTask(QDir dir) : BasicFolderLoadTask(dir, createResource)
    {
    }
    BasicFolderLoadTask(QDir dir, CreateFunc creator)
        : BasicFolderLoadTask(std::move(dir), {}, false, false, creator,
                              nullptr)
    {
    }
    BasicFolderLoadTask(QDir dir, QDir index, bool indexed, bool clean,
                        CreateFunc creator, CreateFromMetadataFunc metacreator)
        : Task(nullptr),
          m_dir(std::move(dir)),
          m_index_dir(std::move(index)),
          m_is_indexed(indexed),
          m_clean_orphan(clean),
          m_create_func(creator ? creator : createResource),
          m_create_meta_func(metacreator ? metacreator
                                         : createResourceFromMetadata),
          m_thread_to_spawn_into(thread())
    {
    }

    const QLoggingCategory& logCategory() const override
    {
        return lcModParse();
    }

    [[nodiscard]] bool canAbort() const override
    {
        return true;
    }
    bool abort() override
    {
        m_aborted.store(true);
        return true;
    }

    void executeTask() override
    {
        std::map<QString, Resource::Ptr> loaded;

        if (m_is_indexed)
        {
            loadMetadataEntries(loaded);
        }

        m_dir.refresh();
        for (const auto& entry : m_dir.entryInfoList())
        {
            if (m_aborted)
            {
                emitAborted();
                return;
            }
            if (entry.fileName() == QLatin1StringView(".index"))
            {
                continue;
            }

            Resource::Ptr resource(m_create_func(entry));
            const QString id = resource->internal_id();

            if (!m_is_indexed)
            {
                resource->moveToThread(m_thread_to_spawn_into);
                loaded[id] = std::move(resource);
                continue;
            }

            if (resource->enabled())
            {
                auto it = loaded.find(id);
                if (it != loaded.end())
                {
                    it->second->setStatus(ModStatus::Installed);
                }
                else
                {
                    resource->setStatus(ModStatus::NoMetadata);
                    loaded[id] = std::move(resource);
                }
            }
            else
            {
                const QString chopped_id = id.chopped(9);
                auto it = loaded.find(chopped_id);
                if (it != loaded.end())
                {
                    const auto metadata = it->second->metadata();
                    if (metadata)
                    {
                        resource->setMetadata(*metadata);
                        resource->setStatus(ModStatus::Installed);
                        loaded.erase(it);
                    }
                    else
                    {
                        resource->setStatus(ModStatus::NoMetadata);
                    }
                }
                else
                {
                    resource->setStatus(ModStatus::NoMetadata);
                }
                loaded[id] = std::move(resource);
            }
        }

        if (m_is_indexed && m_clean_orphan)
        {
            for (auto it = loaded.begin(); it != loaded.end();)
            {
                if (it->second->status() == ModStatus::NotInstalled)
                {
                    if (it->second->metadata())
                    {
                        Metadata::remove(m_index_dir,
                                         it->second->metadata()->slug);
                    }
                    it = loaded.erase(it);
                }
                else
                {
                    ++it;
                }
            }
        }

        for (auto& [id, resource] : loaded)
        {
            if (resource->thread() != m_thread_to_spawn_into)
            {
                resource->moveToThread(m_thread_to_spawn_into);
            }
            m_result.resources[id] = std::move(resource);
        }

        if (m_aborted)
        {
            emitAborted();
        }
        else
        {
            emitSucceeded();
        }
    }

private:
    void loadMetadataEntries(std::map<QString, Resource::Ptr>& loaded)
    {
        m_index_dir.refresh();
        for (const auto& entry : m_index_dir.entryList(QDir::Files))
        {
            if (m_aborted)
            {
                return;
            }
            const auto metadata = Metadata::get(m_index_dir, entry);
            if (!metadata.isValid())
            {
                continue;
            }
            Resource::Ptr resource(m_create_meta_func(m_dir, metadata));
            resource->setStatus(ModStatus::NotInstalled);
            const QString id = resource->internal_id();
            loaded[id] = std::move(resource);
        }
    }

    static Resource* createResource(const QFileInfo& entry)
    {
        return new Resource(entry);
    }
    static Resource* createResourceFromMetadata(
        const QDir& dir, const Metadata::ModStruct& metadata)
    {
        return new Resource(dir, metadata);
    }

    QDir m_dir;
    QDir m_index_dir;
    bool m_is_indexed = false;
    bool m_clean_orphan = false;
    Result m_result;

    std::atomic<bool> m_aborted = false;

    CreateFunc m_create_func;
    CreateFromMetadataFunc m_create_meta_func;

    /** This is the thread in which we should put new resource objects */
    QThread* m_thread_to_spawn_into;
};
