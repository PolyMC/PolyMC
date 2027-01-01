#pragma once

#include "InstanceCreationTask.h"
#include "modplatform/helpers/ModpackMetadata.h"

#include <QHash>
#include <QList>
#include <QString>
#include <QStringList>
#include <QPointer>
#include <QUrl>
#include <QWidget>

#include <optional>
#include <utility>
#include <vector>

#include "minecraft/MinecraftInstance.h"
#include "modplatform/modrinth/ModrinthPackManifest.h"
#include "modplatform/modrinth/ModrinthSource.h"

#include "net/Request.h"
#include "net/NetJob.h"

#include "settings/SettingsObject.h"

class ModrinthCreationTask final : public InstanceCreationTask
{
    Q_OBJECT

public:
    ModrinthCreationTask(const QString& staging, SettingsObjectPtr settings,
                         QWidget* parent, QString url = {},
                         Modrinth::Source source = {}, QString project = {},
                         bool trusted = false, QString version_id = {})
        : InstanceCreationTask(),
          m_parent(parent),
          m_trusted_source(trusted),
          m_source_url(std::move(url)),
          m_pack_source(std::move(source)),
          m_project_id(std::move(project)),
          m_version_id(std::move(version_id))
    {
        setStagingPath(staging);
        setParentSettings(std::move(settings));
    }

    ~ModrinthCreationTask() override;

    bool abort() override;
    void applyPostCommitChanges(MinecraftInstance* target) override;

    void startUpdate() override;
    void startCreation() override;

private:
    [[nodiscard]] Result<> parseManifest(const QString& path,
                                         std::vector<Modrinth::File>& files,
                                         bool managed = true,
                                         bool prompt = true,
                                         bool checkdownloads = true);
    QString getManagedPackID() const;
    QString effectiveManagedPackID() const;
    QString effectiveManagedPackSource() const;
    QString effectiveManagedVersionID() const;
    QString effectiveManagedVersionName() const;
    // Warns about files not served by cdn.modrinth.com. Returns false if the
    // user declined.
    bool confirmNonModrinthDownloads();
    // Warns about untrusted external URLs or bundled mods for third-party
    // packs. Returns false if the user declined.
    bool promptForUntrustedMods(const QString& root);
    // The Modrinth-compatible sources the files of the pack may come from:
    // the pack's own source, or for a pack file of unknown origin, every
    // configured one
    QList<Modrinth::Source> fileSources() const;
    // Hosts the pack may also download from: those of its file sources, and
    // wherever a source served the pack from
    QStringList sourceHosts() const;
    bool isSourceDownloadUrl(const QUrl& url) const;
    bool isSourceDownloadUrl(const QUrl& url, const QStringList& hosts) const;
    // The source a mod of the pack is looked up on, by where it is
    // downloaded from. None for files that aren't on a Modrinth source.
    std::optional<Modrinth::Source> metadataSource(const QUrl& url) const;
    void stopSubtasks();
    void onFileDownloadFailed();
    void onFilesJobFinished();
    void onMetadataFinished();
    void finalizeCreation();

private:
    struct FallbackDownload
    {
        Modrinth::File* file;
        QString path;
        QPointer<Net::Request> m_action;
    };

    QPointer<QWidget> m_parent;
    bool m_trusted_source = false;
    bool m_explicit_target = false;
    bool m_pending_rename = false;
    bool m_pending_metadata_update = false;

    QString minecraftVersion, fabricVersion, quiltVersion, forgeVersion,
        neoforgeVersion;
    QString m_managed_id, m_managed_version_id, m_managed_name;
    QString m_source_url;
    Modrinth::Source m_pack_source;
    QString m_project_id;
    QString m_version_id;

    std::vector<Modrinth::File> m_files;
    bool m_manifest_parsed = false;
    NetJob::Ptr m_files_job;
    Task::Ptr m_metadata_task;
    QList<ModpackMetadata::Entry> m_metadata_entries;
    QHash<QObject*, FallbackDownload> m_fallback_downloads;

    InstancePtr m_instance;
};
