#pragma once

#include <QFuture>
#include <QFutureWatcher>
#include "InstanceTask.h"
#include "PathMatcher.h"
#include "minecraft/MinecraftInstance.h"
#include "tasks/TransferProgress.h"

class InstanceCopyTask : public InstanceTask
{
    Q_OBJECT
public:
    explicit InstanceCopyTask(InstancePtr source, bool saves, bool playtime);
    ~InstanceCopyTask() override;

protected:
    //! Entry point for tasks.
    virtual void executeTask() override;
    void copyFinished();
    void copyAborted();

private: /* data */
    InstancePtr m_origInstance;
    QFuture<bool> m_copyFuture;
    QFutureWatcher<bool> m_copyFutureWatcher;
    TransferProgressReporter m_progress_reporter;
    PathMatcher m_matcher;
    bool m_keepPlaytime;
};
