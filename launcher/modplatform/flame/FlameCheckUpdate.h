#pragma once

#include <QByteArray>
#include <QList>
#include <QString>

#include <list>
#include <memory>
#include <vector>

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
        std::shared_ptr<QByteArray> response;
        Net::Download* download;
    };

    struct BlockedMod
    {
        Resource* mod;
        ModPlatform::IndexedVersion version;
        std::shared_ptr<QByteArray> response;
        Net::Download* download;
    };

    struct Update
    {
        Resource* mod;
        ModPlatform::IndexedVersion version;
        QString old_version;
        std::shared_ptr<QByteArray> changelog;
        std::shared_ptr<QByteArray> file_info;
        Net::Download* changelog_download;
        Net::Download* file_info_download;
    };

    void clearState();
    void startJob(NetJob::Ptr job, void (FlameCheckUpdate::*callback)());
    void onVersionsFinished();
    void onDetailsFinished();
    void finishUpdates();

    NetJob::Ptr m_net_job;
    std::vector<VersionCheck> m_checks;
    std::vector<BlockedMod> m_blocked;
    std::vector<Update> m_updates;
};
