#pragma once

#include "Version.h"
#include "minecraft/mod/Mod.h"
#include "minecraft/mod/ModFolderModel.h"
#include "modplatform/CheckUpdateTask.h"
#include "modplatform/ModAPI.h"
#include "modplatform/modrinth/ModrinthSource.h"
#include "tasks/Task.h"

#include <QByteArray>
#include <QHash>
#include <QList>
#include <QString>

#include <list>
#include <memory>

class ModrinthCheckUpdate : public CheckUpdateTask
{
    Q_OBJECT

public:
    ModrinthCheckUpdate(const QList<Mod*>& mods,
                        const std::list<Version>& mcVersions,
                        ModAPI::ModLoaderTypes loaders,
                        std::shared_ptr<ModFolderModel> mods_folder)
        : CheckUpdateTask(mods, mcVersions, loaders, std::move(mods_folder))
    {
    }

    ~ModrinthCheckUpdate() override;

public slots:
    bool abort() override;

protected slots:
    void executeTask() override;

private:
    QString checkSource(const QString& url,
                        const QHash<QString, Mod*>& mappings,
                        const QString& format);
    QString parseLatestVersions(const QByteArray& response,
                                const QHash<QString, Mod*>& mappings,
                                const QString& format,
                                const Modrinth::Source& source);

    Task* m_current_task = nullptr;
    bool m_was_aborted = false;
};
