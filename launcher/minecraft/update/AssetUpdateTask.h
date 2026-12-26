#pragma once
#include <QString>
#include "tasks/Task.h"
#include "net/NetJob.h"
class MinecraftInstance;

class AssetUpdateTask : public Task
{
    Q_OBJECT
public:
    AssetUpdateTask(MinecraftInstance* instance);
    virtual ~AssetUpdateTask();

    void executeTask() override;

    bool canAbort() const override;

private Q_SLOTS:
    void assetIndexFinished();
    void assetIndexFailed(QString reason);
    void assetsFailed(QString reason);

public Q_SLOTS:
    bool abort() override;

private:
    void downloadAborted();

    MinecraftInstance* m_inst;
    NetJob::Ptr downloadJob;
};
