#pragma once

#include <QList>

#include <list>
#include <memory>

#include "Version.h"
#include "minecraft/mod/Mod.h"
#include "minecraft/mod/ModFolderModel.h"
#include "modplatform/CheckUpdateTask.h"
#include "modplatform/ModAPI.h"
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
    bool runJob(NetJob::Ptr job, bool report_progress = true);
    ModPlatform::IndexedPack getProjectInfo(
        const ModPlatform::IndexedVersion& ver_info);

    NetJob* m_net_job = nullptr;

    bool m_was_aborted = false;
};
