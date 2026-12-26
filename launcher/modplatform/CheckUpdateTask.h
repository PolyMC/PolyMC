#pragma once

#include <QList>
#include <QString>
#include <QUrl>
#include <list>
#include <memory>
#include <utility>
#include <vector>

#include "ModDownloadTask.h"
#include "Version.h"
#include "minecraft/mod/Mod.h"
#include "minecraft/mod/ResourceFolderModel.h"
#include "modplatform/ModAPI.h"
#include "modplatform/ModIndex.h"
#include "tasks/Task.h"

class ModFolderModel;

class CheckUpdateTask : public Task
{
    Q_OBJECT

public:
    CheckUpdateTask(const QList<Mod*>& mods, const std::list<Version>& mcVersions,
                    ModAPI::ModLoaderTypes loaders,
                    ResourceFolderModel* mods_folder)
        : Task(nullptr),
          m_mods(mods),
          m_game_versions(mcVersions),
          m_loaders(loaders),
          m_mods_folder(mods_folder) {};

    ~CheckUpdateTask() override = default;

    struct UpdatableMod
    {
        QString name;
        QString old_hash;
        QString old_version;
        QString new_version;
        QString changelog;
        ModPlatform::Provider provider;
        unique_qobject_ptr<ModDownloadTask> download;
        // Set for Modrinth-compatible sources other than official Modrinth
        QString source_name;
        // Set for new dependencies of updates, the mod needing it
        QString required_by;

    public:
        UpdatableMod(QString name, QString old_h, QString old_v, QString new_v,
                     QString changelog, ModPlatform::Provider p,
                     unique_qobject_ptr<ModDownloadTask> t)
            : name(std::move(name)),
              old_hash(std::move(old_h)),
              old_version(std::move(old_v)),
              new_version(std::move(new_v)),
              changelog(std::move(changelog)),
              provider(p),
              download(std::move(t))
        {
        }
    };

    std::vector<UpdatableMod> getUpdatable()
    {
        return std::move(m_updatable);
    }

public Q_SLOTS:
    bool abort() override = 0;

protected Q_SLOTS:
    void executeTask() override = 0;

Q_SIGNALS:
    void checkFailed(Mod* failed, QString reason, QUrl recover_url = {});

protected:
    QList<Mod*> m_mods;
    std::list<Version> m_game_versions;
    ModAPI::ModLoaderTypes m_loaders;
    ResourceFolderModel* m_mods_folder = nullptr;

    std::vector<UpdatableMod> m_updatable;
};
