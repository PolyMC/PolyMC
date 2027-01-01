#pragma once

#include <QDir>
#include <QFileInfo>
#include <QObject>
#include <QString>
#include <QThread>

#include <atomic>
#include <map>
#include <utility>

#include "FileSystem.h"
#include "minecraft/mod/MetadataHandler.h"
#include "minecraft/mod/Resource.h"

#include "tasks/Task.h"

/** Folder load task for external resources, with optional .index metadata
 *  reconciliation.
 */
class BasicFolderLoadTask : public Task
{
    Q_OBJECT
public:
    struct Result
    {
        std::map<QString, Resource::Ptr> resources;
    };

    using CreateFunc = Resource* (*)(const QFileInfo&);

    BasicFolderLoadTask(QDir dir, QDir index, bool indexed, bool clean,
                        CreateFunc creator)
        : Task(nullptr),
          m_dir(std::move(dir)),
          m_index_dir(std::move(index)),
          m_is_indexed(indexed),
          m_clean_orphan(clean),
          m_create_func(creator ? creator : createResource),
          m_thread_to_spawn_into(thread())
    {
    }

    [[nodiscard]] Result& result() noexcept
    {
        return m_result;
    }
    [[nodiscard]] const Result& result() const noexcept
    {
        return m_result;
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
        std::map<QString, Metadata::ModStruct> indexed_metadata;
        if (m_is_indexed)
        {
            loadMetadataEntries(indexed_metadata);
            if (m_aborted)
            {
                emitAborted();
                return;
            }
        }

        std::map<QString, Resource::Ptr> loaded;
        m_dir.refresh();
        for (const auto& entry : m_dir.entryInfoList())
        {
            if (m_aborted)
            {
                emitAborted();
                return;
            }
            const QString file_name = entry.fileName();
            if (file_name.compare(QLatin1StringView(".index"),
                                  Qt::CaseInsensitive) == 0 ||
                file_name.startsWith(QLatin1StringView(".polymc-"),
                                     Qt::CaseInsensitive))
            {
                continue;
            }

            Resource::Ptr resource(m_create_func(entry));
            const QString id = resource->internal_id();

            if (m_is_indexed)
            {
                const QString base_id = Resource::stripDisabledSuffix(id);
                if (auto it = indexed_metadata.find(base_id);
                    it != indexed_metadata.end())
                {
                    resource->setMetadata(it->second);
                    resource->setStatus(ModStatus::Installed);
                    indexed_metadata.erase(it);
                }
                else
                {
                    resource->setStatus(ModStatus::NoMetadata);
                }
            }

            loaded[id] = std::move(resource);
        }

        for (const auto& [base_id, metadata] : indexed_metadata)
        {
            if (m_aborted)
            {
                emitAborted();
                return;
            }
            if (m_clean_orphan)
            {
                // Only remove the metadata: the file it points to doesn't
                // exist, and the filename comes from the metadata itself, so it
                // can't be trusted for deletion
                if (const auto res =
                        Metadata::remove(m_index_dir, metadata.slug);
                    !res)
                {
                    qCWarning(lcMinecraft) << res.error();
                }
            }
            else
            {
                if (!FS::isSafeFileName(metadata.filename))
                {
                    qCWarning(lcMinecraft)
                        << "Skipping orphan metadata with unsafe filename:"
                        << metadata.filename;
                    continue;
                }
                Resource::Ptr resource(m_create_func(
                    QFileInfo(m_dir.absoluteFilePath(metadata.filename))));
                resource->setMetadata(metadata);
                resource->setStatus(ModStatus::NotInstalled);
                const QString id = resource->internal_id();
                loaded[id] = std::move(resource);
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
    void loadMetadataEntries(
        std::map<QString, Metadata::ModStruct>& indexed_metadata)
    {
        m_index_dir.refresh();
        for (const auto& entry : m_index_dir.entryList(QDir::Files))
        {
            if (m_aborted)
            {
                return;
            }
            const auto metadata_res = Metadata::get(m_index_dir, entry);
            if (!metadata_res)
            {
                qCWarning(lcMinecraft) << metadata_res.error();
                continue;
            }
            const auto& metadata = metadata_res.value();
            indexed_metadata[Resource::stripDisabledSuffix(metadata.filename)] =
                metadata;
        }
    }

    static Resource* createResource(const QFileInfo& entry)
    {
        return new Resource(entry);
    }

    QDir m_dir;
    QDir m_index_dir;
    bool m_is_indexed = false;
    bool m_clean_orphan = false;
    Result m_result;

    std::atomic<bool> m_aborted = false;

    CreateFunc m_create_func;

    /** This is the thread in which we should put new resource objects */
    QThread* m_thread_to_spawn_into;
};
