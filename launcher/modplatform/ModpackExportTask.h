// SPDX-License-Identifier: GPL-3.0-only

#pragma once

#include <QByteArray>
#include <QFutureWatcher>
#include <QHash>
#include <QList>
#include <QString>
#include <QStringList>

#include <atomic>
#include <utility>

#include "Result.h"
#include "net/NetJob.h"
#include "tasks/Task.h"

class MinecraftInstance;
class QWidget;

namespace ModpackExport
{

enum class Format
{
    // https://support.modrinth.com/en/articles/8802351-modrinth-modpack-format-mrpack
    Modrinth,
    CurseForge
};

struct Options
{
    Format format = Format::Modrinth;

    QString name;
    QString version;
    // Only used with Modrinth
    QString summary;
    // Only used with CurseForge
    QString author;

    QString instanceRoot;
    QString gameRoot;
    // Relative to the instance root
    QStringList blockedPaths;
    QString outputPath;
    // Disabled mods and packs, which are optional in the modpack then
    bool includeDisabled = true;

    QString minecraftVersion;
    QString forgeVersion;
    QString neoforgeVersion;
    QString fabricVersion;
    QString quiltVersion;
};

struct LocalFile
{
    QString absolutePath;
    // In the game folder, always with '/'
    QString path;
    // Set if the platform may host the file: SHA-512 for Modrinth, the
    // fingerprint for CurseForge
    QString hash;

    // Where the modpack this file was installed by got it from. Only set if
    // Modrinth modpacks may link there.
    QString recordedUrl{};
    QString sha1{};
    qint64 size = 0;
};

// A file on the platform, which the pack only has to link to
struct RemoteFile
{
    // For showing it to the user
    QString title;

    // Modrinth
    QString projectId;
    QString sha1;
    QString sha512;
    QString url;
    qint64 size = 0;
    bool serverSupported = true;

    // CurseForge
    qint64 flameProjectId = 0;
    qint64 flameFileId = 0;
    QString fileName;
};

// By LocalFile::hash
using RemoteFiles = QHash<QString, RemoteFile>;

// A mod or pack that was looked up, and what happens with it
struct ReviewEntry
{
    enum class Source
    {
        // Linked to on the platform
        Platform,
        // Linked to where it was downloaded from
        Recorded,
        // Put into the overrides
        Bundled
    };

    // Without .disabled
    QString path;
    bool disabled = false;
    qint64 size = 0;
    Source source = Source::Bundled;
    QString title;
    // Empty if there is none
    QString pageUrl;
};

// Paths in the game folder that don't belong into a modpack unless the user
// wants them to: worlds, backups, logs, caches and other personal data
QStringList defaultBlockedPaths();
// The same paths relative to the instance root, for Options::blockedPaths.
// Doesn't block the worlds with these folder names.
QStringList defaultBlockedPaths(const MinecraftInstance& instance,
                                const QStringList& included_worlds = {});

// Whether the platform's manifest can link to a file at this path
bool canLink(Format format, const QString& path);

// The files that go into the pack. Hashes the ones that can be linked to.
QList<LocalFile> collectFiles(const Options& options,
                              const std::atomic_bool& aborted);

// These fail if the response can't be understood
Result<RemoteFiles> parseModrinthVersions(const QByteArray& response);
Result<> parseModrinthProjects(const QByteArray& response,
                               RemoteFiles& remote);
// Links the files Modrinth doesn't host to where they were downloaded from
void addRecordedFiles(const QList<LocalFile>& files, RemoteFiles& remote);
Result<RemoteFiles> parseFingerprintMatches(const QByteArray& response);

QByteArray createManifest(const Options& options, const QList<LocalFile>& files,
                          const RemoteFiles& remote);

// The files which aren't linked to, so the pack has to contain them
QList<LocalFile> overrides(const QList<LocalFile>& files,
                           const RemoteFiles& remote);

QList<ReviewEntry> reviewEntries(const QList<LocalFile>& files,
                                 const RemoteFiles& remote);

bool writePack(const Options& options, const QByteArray& manifest,
               const QList<LocalFile>& overrides,
               const std::atomic_bool& aborted);

}  // namespace ModpackExport

// Exports an instance as a modpack for Modrinth or CurseForge. Files the
// platform hosts are linked to, everything else is put into the overrides.
class ModpackExportTask : public Task
{
    Q_OBJECT

public:
    explicit ModpackExportTask(ModpackExport::Options options,
                               QObject* parent = nullptr);
    ~ModpackExportTask() override;

    bool abort() override;

    // Called with the result of the lookup before the pack is written. The
    // export is aborted if it returns false.
    using ReviewFunction =
        bool (*)(ModpackExport::Format format,
                 const QList<ModpackExport::ReviewEntry>& entries,
                 QWidget* parent);
    void setReviewFunction(ReviewFunction review, QWidget* parent) noexcept
    {
        m_review = review;
        m_review_parent = parent;
    }

protected:
    void executeTask() override;

private:
    void onFilesCollected();
    void onLookupFinished();
    void onProjectsFinished();
    void writePack();
    void onPackWritten();

private:
    const ModpackExport::Options m_options;
    std::atomic_bool m_aborted = false;

    QList<ModpackExport::LocalFile> m_files;
    ModpackExport::RemoteFiles m_remote;
    ReviewFunction m_review = nullptr;
    QWidget* m_review_parent = nullptr;

    QByteArray m_response;
    NetJob::Ptr m_net_job;

    QFutureWatcher<QList<ModpackExport::LocalFile>> m_collect_watcher;
    QFutureWatcher<bool> m_write_watcher;
};
