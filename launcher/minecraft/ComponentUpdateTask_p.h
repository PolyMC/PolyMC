#pragma once

#include <cstddef>
#include <QHash>
#include <QString>
#include <QList>
#include "net/Mode.h"
#include "ComponentUpdateTask.h"

class QObject;
class PackProfile;

struct RemoteLoadStatus
{
    enum class Type
    {
        Index,
        List,
        Version
    } type = Type::Version;
    QString uid;
    bool finished = false;
    bool succeeded = false;
    QString error;
};

struct ComponentUpdateTaskData
{
    PackProfile* m_list = nullptr;
    QList<RemoteLoadStatus> remoteLoadStatusList;
    QHash<const QObject*, size_t> remoteLoadTaskIndices;
    bool remoteLoadSuccessful = true;
    size_t remoteTasksInProgress = 0;
    // How many times dependency resolution had to start over, to stop it from
    // going on forever
    int resolutionRounds = 0;
    // Online, the index is downloaded again once per update, and the
    // components wait for it: the cached files are checked against the hashes
    // it lists
    bool indexRefreshed = false;
    bool waitingForIndex = false;
    ComponentUpdateTask::Mode mode;
    Net::Mode netmode;
};
