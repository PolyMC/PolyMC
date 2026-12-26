#pragma once

#include "InstanceCreationTask.h"
#include "modplatform/helpers/ModpackMetadata.h"

#include <QByteArray>
#include <QDir>
#include <QMap>
#include <QString>
#include <QStringList>
#include <QWidget>

#include <memory>
#include <optional>

#include "QObjectPtr.h"
#include "minecraft/MinecraftInstance.h"
#include "settings/SettingsObject.h"

#include "modplatform/flame/FileResolvingTask.h"
#include "modplatform/flame/PackManifest.h"

#include "tasks/Task.h"

class FlameCreationTask final : public InstanceCreationTask
{
    Q_OBJECT

public:
    FlameCreationTask(const QString& staging, SettingsObjectPtr settings,
                      QWidget* parent, bool trusted = false)
        : InstanceCreationTask(), m_parent(parent), m_trusted_source(trusted)
    {
        setStagingPath(staging);
        setParentSettings(settings);
    }

    ~FlameCreationTask() override;

    bool abort() override;

    void startUpdate() override;
    void startCreation() override;

private:
    void stopSubtasks();
    bool promptForUntrustedMods();
    void onOldFilesJobFinished();
    void onOldFilesResolved(const QByteArray& response,
                            QMap<int, Flame::File>& files, const QDir& dir);
    void onModIdsResolved();
    void setupDownloadJob();
    void onFilesJobFinished();
    void onMetadataFinished();
    void finalizeCreation();

    QWidget* m_parent = nullptr;
    bool m_trusted_source = false;

    Task::Ptr m_current_task;
    unique_qobject_ptr<Flame::FileResolvingTask> m_mod_id_resolver;
    Flame::Manifest m_pack;

    std::shared_ptr<QByteArray> m_old_files_response;
    QMap<int, Flame::File> m_old_files;
    QDir m_old_minecraft_dir;

    // The mods of the pack, to look up once they're installed
    QList<ModpackMetadata::Entry> m_metadata_entries;

    std::optional<InstancePtr> m_instance;
};
