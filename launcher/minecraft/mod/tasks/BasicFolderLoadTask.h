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

#include "minecraft/mod/Resource.h"

#include "tasks/Task.h"

/** Very simple task that just loads a folder's contents directly.
 */
class BasicFolderLoadTask : public Task
{
    Q_OBJECT
public:
    struct Result
    {
        std::map<QString, Resource::Ptr> resources;
    };
    using ResultPtr = std::shared_ptr<Result>;

    [[nodiscard]] ResultPtr result() const
    {
        return m_result;
    }

public:
    using CreateFunc = Resource* (*)(const QFileInfo&);

    BasicFolderLoadTask(QDir dir) : BasicFolderLoadTask(dir, createResource)
    {
    }
    BasicFolderLoadTask(QDir dir, CreateFunc create_function)
        : Task(nullptr),
          m_dir(dir),
          m_result(new Result),
          m_create_func(create_function ? create_function : createResource),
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
        m_dir.refresh();
        for (const auto& entry : m_dir.entryInfoList())
        {
            if (m_aborted)
            {
                emitAborted();
                return;
            }
            Resource::Ptr resource(m_create_func(entry));
            resource->moveToThread(m_thread_to_spawn_into);
            const QString id = resource->internal_id();
            m_result->resources[id] = std::move(resource);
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
    static Resource* createResource(QFileInfo const& entry)
    {
        return new Resource(entry);
    }

    QDir m_dir;
    ResultPtr m_result;

    std::atomic<bool> m_aborted = false;

    CreateFunc m_create_func;

    /** This is the thread in which we should put new mod objects */
    QThread* m_thread_to_spawn_into;
};
