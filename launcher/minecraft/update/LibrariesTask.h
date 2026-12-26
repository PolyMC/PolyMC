#pragma once
#include <QList>
#include <QString>
#include <QStringList>
#include "tasks/Task.h"
#include "net/HttpMetaCache.h"
#include "net/NetJob.h"
#include "minecraft/Library.h"
class MinecraftInstance;

class LibrariesTask : public Task
{
    Q_OBJECT
public:
    LibrariesTask(MinecraftInstance* instance);
    virtual ~LibrariesTask() {};

    void executeTask() override;

    bool canAbort() const override;

private Q_SLOTS:
    void jarlibFailed(QString reason);

public Q_SLOTS:
    bool abort() override;

private:
    bool processArtifactPool(const MinecraftInstance* instance,
                             HttpMetaCache* cache,
                             const QList<LibraryPtr>& pool, QStringList& errors,
                             const QString& path);
    void downloadAborted();

    MinecraftInstance* m_inst;
    NetJob::Ptr downloadJob;
};
