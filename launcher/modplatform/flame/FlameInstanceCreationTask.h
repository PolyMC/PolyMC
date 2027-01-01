#pragma once

#include "InstanceCreationTask.h"
#include "modplatform/helpers/ModpackMetadata.h"

#include <QByteArray>
#include <QDir>
#include <QList>
#include <QMap>
#include <QPair>
#include <QPointer>
#include <QString>
#include <QStringList>
#include <QWidget>

#include <memory>
#include <utility>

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
                      QWidget* parent, bool trusted = false,
                      QString managed_id = {}, QString managed_version_id = {})
        : InstanceCreationTask(),
          m_parent(parent),
          m_trusted_source(trusted),
          m_managed_id(std::move(managed_id)),
          m_managed_version_id(std::move(managed_version_id))
    {
        setStagingPath(staging);
        setParentSettings(std::move(settings));
    }

    ~FlameCreationTask() override;

    bool abort() override;
    void applyPostCommitChanges(MinecraftInstance* target) override;

    void startUpdate() override;
    void startCreation() override;

private:
    void stopSubtasks();
    [[nodiscard]] QString effectiveManagedPackID() const;
    bool promptForUntrustedMods();
    void startFlameKeyCheck(bool for_update);
    void startOldFilesResolution(const Flame::Manifest& old_pack);
    void onOldFilesResolved();
    void startModIdResolution();
    void onFlameKeyFinished();
    void onModIdsResolved();
    void setupDownloadJob();
    void reclassifyUnclassifiedDownloads();
    void onFilesJobFinished();
    void onMetadataFinished();
    void finalizeCreation();

    QPointer<QWidget> m_parent;
    bool m_trusted_source = false;
    bool m_explicit_target = false;
    bool m_flame_key_for_update = false;
    bool m_pending_rename = false;
    bool m_pending_metadata_update = false;
    QString m_managed_id;
    QString m_managed_version_id;

    Task::Ptr m_current_task;
    unique_qobject_ptr<ModPlatform::EnsureFlameKeyTask> m_flame_key_task;
    unique_qobject_ptr<Flame::FileResolvingTask> m_mod_id_resolver;
    Flame::Manifest m_pack;
    Flame::Manifest m_pending_old_pack;
    QDir m_old_minecraft_dir;

    // Downloaded files whose project classId could not be resolved via API
    QList<QPair<QString, QString>> m_unclassified_downloads;

    // The mods of the pack, to look up once they're installed
    QList<ModpackMetadata::Entry> m_metadata_entries;

    InstancePtr m_instance;
};
