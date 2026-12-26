#pragma once

#include "tasks/Task.h"
#include "net/Mode.h"

#include <QString>
#include <cstddef>
#include <memory>
class PackProfile;
struct ComponentUpdateTaskData;
struct RemoteLoadStatus;

class ComponentUpdateTask : public Task
{
    Q_OBJECT
public:
    enum class Mode
    {
        Launch,
        Resolution
    };

public:
    explicit ComponentUpdateTask(Mode mode, Net::Mode netmode,
                                 PackProfile* list, QObject* parent = nullptr);
    virtual ~ComponentUpdateTask();

protected:
    void executeTask();

private Q_SLOTS:
    void onRemoteLoadSucceeded();
    void onRemoteLoadFailed(const QString& msg);
    void onRemoteLoadAborted();
    void onRemoteLoadProgress(qint64 current, qint64 total);

private:
    void loadComponents();
    void resolveDependencies(bool checkOnly);
    void watchRemoteLoad(Task* task, const RemoteLoadStatus& status);
    void clearWatchedRemoteLoads();
    void updateRemoteProgress();

    void remoteLoadSucceeded(size_t index);
    void remoteLoadFailed(size_t index, const QString& msg,
                          bool canUseLocal = false);
    void remoteLoadAborted(size_t index);
    void checkIfAllFinished();

private:
    std::unique_ptr<ComponentUpdateTaskData> d;
};
