#pragma once
#include <QList>
#include <QString>
#include "tasks/Task.h"
#include "net/NetJob.h"
#include "minecraft/VersionFilterData.h"

class MinecraftInstance;

class FMLLibrariesTask : public Task
{
    Q_OBJECT
public:
    FMLLibrariesTask(MinecraftInstance* instance);
    virtual ~FMLLibrariesTask() {}

    void executeTask() override;

    bool canAbort() const override;

private Q_SLOTS:
    void fmllibsFinished();
    void fmllibsFailed(QString reason);

public Q_SLOTS:
    bool abort() override;

private:
    void downloadAborted();

    MinecraftInstance* m_inst;
    NetJob::Ptr downloadJob;
    QList<FMLlib> fmlLibsToProcess;
};
