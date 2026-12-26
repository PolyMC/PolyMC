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
#include "minecraft/mod/Resource.h"
#include "minecraft/mod/ResourceFolderModel.h"
#include "modplatform/ModIndex.h"
#include "modplatform/ModTypes.h"
#include "tasks/Task.h"

class CheckUpdateTask : public Task
{
    Q_OBJECT

public:
    CheckUpdateTask(const QList<Resource*>& resources,
                    const std::list<Version>& versions,
                    ModPlatform::ModLoaderTypes loaders,
                    ResourceFolderModel* folder,
                    ModPlatform::ResourceType type = ModPlatform::Mod)
        : Task(nullptr),
          m_mods(resources),
          m_game_versions(versions),
          m_loaders(loaders),
          m_mods_folder(folder),
          m_resource_type(type)
    {
    }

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
        UpdatableMod(QString name, QString hash, QString previous,
                     QString latest, QString changelog,
                     ModPlatform::Provider provider,
                     unique_qobject_ptr<ModDownloadTask> download)
            : name(std::move(name)),
              old_hash(std::move(hash)),
              old_version(std::move(previous)),
              new_version(std::move(latest)),
              changelog(std::move(changelog)),
              provider(provider),
              download(std::move(download))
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
    void checkFailed(Resource* failed, QString reason, QUrl url = {});

protected:
    QList<Resource*> m_mods;
    std::list<Version> m_game_versions;
    ModPlatform::ModLoaderTypes m_loaders;
    ResourceFolderModel* m_mods_folder = nullptr;
    ModPlatform::ResourceType m_resource_type = ModPlatform::Mod;

    std::vector<UpdatableMod> m_updatable;
};
