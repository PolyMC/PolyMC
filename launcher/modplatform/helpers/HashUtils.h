#pragma once

#include <QFutureWatcher>
#include <QString>

#include "QObjectPtr.h"
#include <pmc/Result.h>
#include "modplatform/ModIndex.h"
#include "tasks/Task.h"

namespace Hashing
{

class Hasher : public Task
{
public:
    using Ptr = unique_qobject_ptr<Hasher>;
    using HashFunction = Result<QString> (*)(const QString&);

    Hasher(const QString& path, HashFunction function);

    /* We can't really abort this task, but we can say we aborted and finish our
     * thing quickly :) */
    bool abort() override
    {
        if (isRunning())
        {
            emitAborted();
        }
        return true;
    }

    void executeTask() override;

    [[nodiscard]] Result<QString> computeHash() const
    {
        return m_hash_function(m_path);
    }

    QString getResult() const
    {
        return m_hash;
    }
    QString getPath() const
    {
        return m_path;
    }

protected:
    QString m_hash;
    QString m_path;

private:
    void onHashFinished();

    HashFunction m_hash_function;
    QFutureWatcher<Result<QString>> m_watcher;
};

class FlameHasher : public Hasher
{
public:
    FlameHasher(const QString& path);
};

class ModrinthHasher : public Hasher
{
public:
    ModrinthHasher(const QString& path);
};

Hasher::Ptr createHasher(const QString& path, ModPlatform::Provider provider);
Hasher::Ptr createFlameHasher(const QString& path);
Hasher::Ptr createModrinthHasher(const QString& path);

}  // namespace Hashing
