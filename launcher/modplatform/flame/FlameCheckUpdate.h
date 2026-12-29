#pragma once

#include <QByteArray>
#include <QList>
#include <QString>

#include <deque>
#include <list>

#include "Version.h"
#include "minecraft/mod/Resource.h"
#include "minecraft/mod/ResourceFolderModel.h"
#include "modplatform/CheckUpdateTask.h"
#include "modplatform/ModIndex.h"
#include "modplatform/ModTypes.h"
#include "net/Download.h"
#include "net/NetJob.h"

class FlameCheckUpdate : public CheckUpdateTask
{
    Q_OBJECT

public:
    FlameCheckUpdate(const QList<Resource*>& resources,
                     const std::list<Version>& versions,
                     ModPlatform::ModLoaderTypes loaders,
                     ResourceFolderModel* folder,
                     ModPlatform::ResourceType type = ModPlatform::Mod)
        : CheckUpdateTask(resources, versions, loaders, folder, type)
    {
    }

    ~FlameCheckUpdate() override;

public Q_SLOTS:
    bool abort() override;

protected Q_SLOTS:
    void executeTask() override;

private:
    struct VersionCheck
    {
        Resource* mod;
        QByteArray m_response;
        Net::Download* download;
    };

    struct BlockedMod
    {
        Resource* mod;
        ModPlatform::IndexedVersion version;
        QByteArray m_response;
        Net::Download* download;
    };

    struct Update
    {
        Resource* mod;
        ModPlatform::IndexedVersion version;
        QString old_version;
        QByteArray m_changelog;
        QByteArray m_file_info;
        Net::Download* changelog_download;
        Net::Download* file_info_download;
    };

    void clearState();
    void startJob(NetJob::Ptr job, void (FlameCheckUpdate::*callback)());
    void onVersionsFinished();
    void onDetailsFinished();
    void finishUpdates();

    std::deque<VersionCheck> m_checks;
    std::deque<BlockedMod> m_blocked;
    std::deque<Update> m_updates;
    NetJob::Ptr m_net_job;
};
