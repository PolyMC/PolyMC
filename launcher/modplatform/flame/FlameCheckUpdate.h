#pragma once

#include <QByteArray>
#include <QList>
#include <QString>

#include <list>
#include <memory>
#include <vector>

#include "Version.h"
#include "minecraft/mod/Mod.h"
#include "minecraft/mod/ModFolderModel.h"
#include "modplatform/CheckUpdateTask.h"
#include "modplatform/ModAPI.h"
#include "modplatform/ModIndex.h"
#include "net/Download.h"
#include "net/NetJob.h"

class FlameCheckUpdate : public CheckUpdateTask
{
    Q_OBJECT

public:
    FlameCheckUpdate(const QList<Mod*>& mods,
                     const std::list<Version>& mcVersions,
                     ModAPI::ModLoaderTypes loaders,
                     std::shared_ptr<ModFolderModel> mods_folder)
        : CheckUpdateTask(mods, mcVersions, loaders, std::move(mods_folder))
    {
    }

    ~FlameCheckUpdate() override;

public slots:
    bool abort() override;

protected slots:
    void executeTask() override;

private:
    struct VersionCheck
    {
        Mod* mod;
        std::shared_ptr<QByteArray> response;
        Net::Download::Ptr download;
    };

    struct BlockedMod
    {
        Mod* mod;
        ModPlatform::IndexedVersion version;
        std::shared_ptr<QByteArray> response;
        Net::Download::Ptr download;
    };

    struct Update
    {
        Mod* mod;
        ModPlatform::IndexedVersion version;
        QString old_version;
        std::shared_ptr<QByteArray> changelog;
        std::shared_ptr<QByteArray> file_info;
        Net::Download::Ptr changelog_download;
        Net::Download::Ptr file_info_download;
    };

    void clearState();
    void startJob(NetJob::Ptr job, void (FlameCheckUpdate::*onFinished)());
    void onVersionsFinished();
    void onDetailsFinished();
    void finishUpdates();

    NetJob::Ptr m_net_job;
    std::vector<VersionCheck> m_checks;
    std::vector<BlockedMod> m_blocked;
    std::vector<Update> m_updates;
};
