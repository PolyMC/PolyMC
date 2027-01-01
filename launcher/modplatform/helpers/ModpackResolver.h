// SPDX-License-Identifier: GPL-3.0-only
/*
 *  PolyMC - Minecraft Launcher
 *
 *  This program is free software: you can redistribute it and/or modify
 *  it under the terms of the GNU General Public License as published by
 *  the Free Software Foundation, version 3.
 *
 *  This program is distributed in the hope that it will be useful,
 *  but WITHOUT ANY WARRANTY; without even the implied warranty of
 *  MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 *  GNU General Public License for more details.
 *
 *  You should have received a copy of the GNU General Public License
 *  along with this program.  If not, see <https://www.gnu.org/licenses/>.
 */

#pragma once

#include "Result.h"
#include "meta/Version.h"
#include "modplatform/atlauncher/ATLPackIndex.h"
#include "modplatform/atlauncher/ATLPackInstallTask.h"
#include "modplatform/atlauncher/ATLPackManifest.h"
#include "modplatform/flame/FlamePackIndex.h"
#include "modplatform/ftb/FTBPackManifest.h"
#include "modplatform/gtnh/GtnhPack.h"
#include "modplatform/helpers/ModpackInstallPolicy.h"
#include "modplatform/modrinth/ModrinthPackManifest.h"
#include "modplatform/technic/SolderPackManifest.h"
#include "net/NetAction.h"
#include "net/NetJob.h"
#include "tasks/Task.h"

#include <QByteArray>
#include <QJsonArray>
#include <QJsonObject>
#include <QList>
#include <QPointer>
#include <QString>
#include <QStringList>
#include <QUrl>
#include <QVector>

#include <memory>

class Application;
class InstanceTask;

namespace ModPlatform
{

enum class PackPlatform
{
    CurseForge,
    Modrinth,
    FTB,
    ATLauncher,
    Technic,
    GTNH,
};

[[nodiscard]] QString packPlatformKey(PackPlatform platform);

struct ModpackSpec
{
    PackPlatform platform = PackPlatform::Modrinth;
    QString pack;
    QString version;
};

[[nodiscard]] Result<ModpackSpec> parseModpackSpec(const QString& raw);
[[nodiscard]] bool isAllAsciiDigits(QStringView value) noexcept;
[[nodiscard]] bool parsePositiveInt32(QStringView value, int& out) noexcept;
[[nodiscard]] bool parsePositiveInt64(QStringView value, int64_t& out) noexcept;
[[nodiscard]] Result<> validateRemoteModpackUrl(const QUrl& url,
                                                bool allow_http = false);
[[nodiscard]] Result<QUrl> validateSolderBaseUrl(const QString& raw);
[[nodiscard]] QUrl appendEncodedUrlPath(const QUrl& base,
                                        const QStringList& encoded_segments);
[[nodiscard]] QString sanitizeRemoteDisplayUrl(const QString& raw);

struct FlameFilesPageInfo
{
    int next_index = 0;
    bool has_more = false;
};

[[nodiscard]] FlameFilesPageInfo parseFlameFilesPagination(
    const QJsonObject& root, int current_index, int fetched_count,
    int pages_fetched) noexcept;

enum class ResolveFailureKind
{
    None,
    GeneralFailure,
    UsageError,
    NotFound,
    NetworkFailure,
    AuthFailure,
    ActionRequired,
};

struct ResolvedModpack
{
    PackPlatform platform = PackPlatform::Modrinth;
    QString pack_id;
    QString pack_name;
    QString pack_safe_name;
    QString version_id;
    QString version_name;
    QString download_url;
    QString minecraft_version;
    QString website_url;
    QString solder_url;
    QString technic_slug;
    QString gtnh_java;
    FTB::Modpack ftb_pack;
    ATLauncher::PackVersion atl_manifest;
    bool is_solder = false;
};

// Pure selection and parsing helpers shared by ModpackResolveTask and unit
// tests.
[[nodiscard]] Result<Modrinth::ModpackVersion> selectModrinthVersion(
    const QVector<Modrinth::ModpackVersion>& versions,
    const QString& requested, ResolveFailureKind* failure_kind = nullptr);

[[nodiscard]] Result<QVector<Flame::IndexedVersion>> parseFlameFileList(
    const QJsonArray& array, int addon_id) noexcept;

[[nodiscard]] Result<Flame::IndexedVersion> selectFlameVersion(
    const QVector<Flame::IndexedVersion>& all_versions,
    const QString& requested, bool allow_mod_distribution,
    ResolveFailureKind* failure_kind = nullptr);

[[nodiscard]] Result<FTB::Modpack> selectFtbPack(
    const QVector<FTB::Modpack>& packs, const QString& query,
    ResolveFailureKind* failure_kind = nullptr);

[[nodiscard]] Result<FTB::VersionInfo> selectFtbVersion(
    const FTB::Modpack& pack, const QString& requested,
    ResolveFailureKind* failure_kind = nullptr);

[[nodiscard]] Result<ATLauncher::IndexedPack> selectAtlPack(
    const QVector<ATLauncher::IndexedPack>& packs, const QString& query,
    ResolveFailureKind* failure_kind = nullptr);

[[nodiscard]] Result<ATLauncher::IndexedVersion> selectAtlVersion(
    const ATLauncher::IndexedPack& pack, const QString& requested,
    ResolveFailureKind* failure_kind = nullptr);

[[nodiscard]] Result<QString> selectTechnicSolderVersion(
    const TechnicSolder::Pack& pack, const QString& requested,
    const QString& fallback_current,
    ResolveFailureKind* failure_kind = nullptr);

[[nodiscard]] Result<Meta::VersionPtr> selectGtnhVersion(
    const QVector<Meta::VersionPtr>& sorted_versions, const QString& pack_part,
    const QString& requested_version,
    ResolveFailureKind* failure_kind = nullptr);

[[nodiscard]] Result<Gtnh::Download> selectGtnhDownload(
    const QVector<Gtnh::Download>& downloads, int preferred_java,
    ResolveFailureKind* failure_kind = nullptr);

class ModpackResolveTask : public Task
{
    Q_OBJECT

public:
    ModpackResolveTask(Application* app, ModpackSpec spec,
                       int preferred_java = 0, bool load_atl_manifest = false,
                       bool allow_fetch_flame_key = false,
                       QObject* parent = nullptr);
    ~ModpackResolveTask() override;

    bool canAbort() const override
    {
        return true;
    }
    bool abort() override;

    [[nodiscard]] const ResolvedModpack& resolved() const noexcept
    {
        return m_resolved;
    }
    [[nodiscard]] ResolveFailureKind failureKind() const noexcept
    {
        return m_failure_kind;
    }
    [[nodiscard]] const ModpackActionRequired& actionRequired() const noexcept
    {
        return m_action_required;
    }

    // Builds an InstanceTask configured to install the resolved modpack.
    // Returns nullptr if resolution has not succeeded.
    [[nodiscard]] InstanceTask* createInstallTask(
        const ATLauncher::HeadlessOptions& atl_options) const;

protected:
    void executeTask() override;

private Q_SLOTS:
    void onFlameKeyFinished();

    void onModrinthProjectSucceeded();
    void onModrinthVersionsSucceeded();

    void onFlamePackSucceeded();
    void onFlameFilesSucceeded();
    void onFlameSingleFileSucceeded();
    void onFlameSingleFileFailed(QString reason);

    void onFtbPackSucceeded();
    void onFtbSearchSucceeded();
    void onFtbCandidatesFinished();

    void onAtlIndexSucceeded();
    void onAtlManifestSucceeded();

    void onTechnicPackSucceeded();
    void onTechnicSolderFinished();

    void onGtnhListFinished();
    void onGtnhVersionFinished();

    void onNetJobFailed(QString reason);
    void onNetJobAborted();

private:
    void failWith(ResolveFailureKind kind, const QString& reason);
    void failActionRequired(ActionRequiredKind kind, const QString& reason);
    void startNetRequest(const QString& name, const QUrl& url,
                         void (ModpackResolveTask::*on_success)());
    bool takeJsonResponse(QStringView source_label, QJsonDocument& out);
    bool takeJsonObjectResponse(QStringView source_label, QJsonObject& out);
    bool takeJsonArrayResponse(QStringView source_label, QJsonArray& out);
    void ensureFlameKeyThenStart();
    void startPlatformResolution();

    void startModrinth();
    void startFlame();
    void startFtb();
    void startAtl();
    void startTechnic();
    void startGtnh();

    void processFlamePackObject(const QJsonObject& obj);
    void startFlameFilesPagination();
    void requestFlameFilesPage(int index);
    void finishFlameVersionSelection(const QJsonArray& files_array);
    void finishFtbResolution(FTB::Modpack pack);

    Application* m_app = nullptr;
    ModpackSpec m_spec;
    int m_preferred_java = 0;
    bool m_load_atl_manifest = false;
    bool m_allow_fetch_flame_key = false;

    ResolvedModpack m_resolved;
    ResolveFailureKind m_failure_kind = ResolveFailureKind::None;
    ModpackActionRequired m_action_required;

    unique_qobject_ptr<EnsureFlameKeyTask> m_flame_key_task;

    NetJob::Ptr m_job;
    QPointer<NetAction> m_primary_action;

    // Flame intermediate state
    int m_flame_addon_id = 0;
    bool m_flame_allow_distribution = true;
    QJsonArray m_flame_files;
    int m_flame_files_index = 0;
    int m_flame_files_pages_fetched = 0;

    // GTNH intermediate state
    QPointer<Task> m_meta_task;
    Meta::VersionPtr m_gtnh_version;
};

}  // namespace ModPlatform
