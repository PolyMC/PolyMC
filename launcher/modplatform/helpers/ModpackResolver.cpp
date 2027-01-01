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

#include "ModpackResolver.h"

#include "Application.h"
#include "BuildConfig.h"
#include "InstanceImportTask.h"
#include "Json.h"
#include "Logging.h"
#include "meta/Index.h"
#include "meta/VersionList.h"
#include "minecraft/VersionFile.h"
#include "modplatform/ftb/FTBPackInstallTask.h"
#include "modplatform/modrinth/ModrinthAPI.h"
#include "modplatform/technic/SolderPackInstallTask.h"
#include "net/Request.h"

#include <QJsonDocument>
#include <QJsonParseError>
#include <QUrl>

#include <algorithm>
#include <utility>

using namespace Qt::StringLiterals;

namespace ModPlatform
{

namespace
{

constexpr int k_curseforge_modpack_class_id = 4471;
constexpr int k_curseforge_files_page_size = 50;

bool flameFilesContainDownloadableRelease(const QJsonArray& files) noexcept
{
    for (const auto& entry : files)
    {
        const QJsonObject obj = entry.toObject();
        const QString url_str = Json::ensureString(obj, "downloadUrl");
        if (Json::ensureInteger(obj, "releaseType", 0) == 1 &&
            !url_str.isEmpty() &&
            validateRemoteModpackUrl(QUrl(url_str, QUrl::TolerantMode), false))
        {
            return true;
        }
    }
    return false;
}

}  // namespace

ModpackResolveTask::ModpackResolveTask(Application* app, ModpackSpec spec,
                                       int preferred_java,
                                       bool load_atl_manifest,
                                       bool allow_fetch_flame_key,
                                       QObject* parent)
    : Task(parent),
      m_app(app),
      m_spec(std::move(spec)),
      m_preferred_java(preferred_java),
      m_load_atl_manifest(load_atl_manifest),
      m_allow_fetch_flame_key(allow_fetch_flame_key)
{
}

ModpackResolveTask::~ModpackResolveTask()
{
    if (m_flame_key_task && m_flame_key_task->isRunning())
    {
        m_flame_key_task->disconnect(this);
        m_flame_key_task->abort();
    }
    if (m_job && m_job->isRunning())
    {
        m_job->disconnect(this);
        m_job->abort();
    }
    if (m_meta_task)
    {
        disconnect(m_meta_task.data(), nullptr, this, nullptr);
    }
}

bool ModpackResolveTask::abort()
{
    if (!isRunning())
    {
        return true;
    }
    if (m_flame_key_task && m_flame_key_task->isRunning())
    {
        return m_flame_key_task->abort();
    }
    if (m_job && m_job->isRunning())
    {
        return m_job->abort();
    }
    if (m_meta_task)
    {
        disconnect(m_meta_task.data(), nullptr, this, nullptr);
        m_meta_task.clear();
    }
    if (isRunning())
    {
        emitAborted();
    }
    return true;
}

InstanceTask* ModpackResolveTask::createInstallTask(
    const ATLauncher::HeadlessOptions& atl_options) const
{
    if (!wasSuccessful())
    {
        return nullptr;
    }

    switch (m_resolved.platform)
    {
        case PackPlatform::Modrinth:
        {
            const QUrl url(m_resolved.download_url, QUrl::TolerantMode);
            if (!validateRemoteModpackUrl(url, false))
            {
                return nullptr;
            }
            auto* task = new InstanceImportTask(url, nullptr, true);
            task->setModrinthSource(Modrinth::Source{}, m_resolved.pack_id,
                                    m_resolved.version_id);
            task->setName(
                InstanceName(m_resolved.pack_name, m_resolved.version_name));
            return task;
        }
        case PackPlatform::CurseForge:
        {
            const QUrl url(m_resolved.download_url, QUrl::TolerantMode);
            if (!validateRemoteModpackUrl(url, false))
            {
                return nullptr;
            }
            auto* task = new InstanceImportTask(url, nullptr, true);
            task->setFlamePack(m_resolved.pack_id, m_resolved.version_id);
            task->setName(
                InstanceName(m_resolved.pack_name, m_resolved.version_name));
            return task;
        }
        case PackPlatform::FTB:
        {
            bool id_ok = false;
            const qint64 version_id = m_resolved.version_id.toLongLong(&id_ok);
            const std::optional<int64_t> parsed_id =
                id_ok ? std::optional<int64_t>(version_id) : std::nullopt;
            auto* task = new FTB::PackInstallTask(
                m_resolved.ftb_pack, m_resolved.version_name, nullptr,
                parsed_id);
            task->setName(
                InstanceName(m_resolved.pack_name, m_resolved.version_name));
            return task;
        }
        case PackPlatform::ATLauncher:
        {
            auto* task = new ATLauncher::PackInstallTask(
                nullptr, m_resolved.pack_name, m_resolved.version_name);
            task->setHeadlessOptions(atl_options);
            task->setName(
                InstanceName(m_resolved.pack_name, m_resolved.version_name));
            return task;
        }
        case PackPlatform::Technic:
        {
            if (m_resolved.is_solder)
            {
                const auto solder_res =
                    validateSolderBaseUrl(m_resolved.solder_url);
                if (!solder_res)
                {
                    return nullptr;
                }
                auto* task = new Technic::SolderPackInstallTask(
                    m_app->network(), solder_res.value(),
                    m_resolved.technic_slug, m_resolved.version_name,
                    m_resolved.minecraft_version);
                task->setName(InstanceName(m_resolved.pack_name,
                                           m_resolved.version_name));
                return task;
            }
            const QUrl url(m_resolved.download_url, QUrl::TolerantMode);
            if (!validateRemoteModpackUrl(url, true))
            {
                return nullptr;
            }
            auto* task = new InstanceImportTask(url, nullptr, false);
            task->setTechnicSingleZip(m_resolved.minecraft_version);
            task->setName(
                InstanceName(m_resolved.pack_name, m_resolved.version_name));
            return task;
        }
        case PackPlatform::GTNH:
        {
            const QUrl url(m_resolved.download_url, QUrl::TolerantMode);
            if (!validateRemoteModpackUrl(url, false))
            {
                return nullptr;
            }
            auto* task = new InstanceImportTask(url, nullptr, true);
            task->setManagedMultiMCPack(u"gtnh"_s, QString(Gtnh::k_meta_uid),
                                        u"GT New Horizons"_s,
                                        m_resolved.version_name,
                                        m_resolved.gtnh_java);
            QString name =
                u"GT New Horizons %1"_s.arg(m_resolved.version_name);
            if (m_resolved.gtnh_java == "8"_L1)
            {
                name += u" (Java 8)"_s;
            }
            task->setName(name);
            return task;
        }
    }
    return nullptr;
}

void ModpackResolveTask::executeTask()
{
    m_resolved = {};
    m_resolved.platform = m_spec.platform;
    m_failure_kind = ResolveFailureKind::None;
    m_action_required = {};

    if (!m_app)
    {
        failWith(ResolveFailureKind::GeneralFailure,
                 tr("Application instance is unavailable."));
        return;
    }

    if (m_spec.platform == PackPlatform::CurseForge)
    {
        ensureFlameKeyThenStart();
        return;
    }

    startPlatformResolution();
}

void ModpackResolveTask::ensureFlameKeyThenStart()
{
    m_flame_key_task.reset(
        new EnsureFlameKeyTask(m_app, m_allow_fetch_flame_key));
    connect(m_flame_key_task.get(), &Task::status, this,
            &ModpackResolveTask::setStatus);
    connect(m_flame_key_task.get(), &Task::finished, this,
            &ModpackResolveTask::onFlameKeyFinished);
    m_flame_key_task->start();
}

void ModpackResolveTask::onFlameKeyFinished()
{
    auto* task = m_flame_key_task.release();
    if (task)
    {
        task->disconnect(this);
        task->deleteLater();
    }
    if (!isRunning())
    {
        return;
    }
    if (task && task->getState() == Task::State::AbortedByUser)
    {
        emitAborted();
        return;
    }
    if (!task || !task->wasSuccessful())
    {
        if (task && task->actionRequired().active())
        {
            failActionRequired(task->actionRequired().kind,
                               task->actionRequired().message);
            return;
        }
        const ResolveFailureKind kind =
            (task && task->wasAuthError()) ? ResolveFailureKind::AuthFailure
                                           : ResolveFailureKind::NetworkFailure;
        failWith(kind, task ? task->failReason()
                            : tr("No CurseForge API key is available."));
        return;
    }

    startPlatformResolution();
}

void ModpackResolveTask::startPlatformResolution()
{
    switch (m_spec.platform)
    {
        case PackPlatform::Modrinth:
            startModrinth();
            break;
        case PackPlatform::CurseForge:
            startFlame();
            break;
        case PackPlatform::FTB:
            startFtb();
            break;
        case PackPlatform::ATLauncher:
            startAtl();
            break;
        case PackPlatform::Technic:
            startTechnic();
            break;
        case PackPlatform::GTNH:
            startGtnh();
            break;
    }
}

void ModpackResolveTask::failWith(ResolveFailureKind kind,
                                  const QString& reason)
{
    m_failure_kind = kind;
    emitFailed(reason);
}

void ModpackResolveTask::failActionRequired(ActionRequiredKind kind,
                                            const QString& reason)
{
    m_action_required = {};
    m_action_required.kind = kind;
    m_action_required.message = reason;
    failWith(ResolveFailureKind::ActionRequired, reason);
}

void ModpackResolveTask::startNetRequest(
    const QString& name, const QUrl& url,
    void (ModpackResolveTask::*on_success)())
{
    m_job.reset(new NetJob(name, m_app->network()));
    m_primary_action = m_job->addNetAction(Net::Request::makeByteArray(url));

    connect(m_job.get(), &NetJob::succeeded, this, on_success);
    connect(m_job.get(), &NetJob::failed, this,
            &ModpackResolveTask::onNetJobFailed);
    connect(m_job.get(), &NetJob::aborted, this,
            &ModpackResolveTask::onNetJobAborted);
    m_job->start();
}

bool ModpackResolveTask::takeJsonResponse(QStringView source_label,
                                          QJsonDocument& out)
{
    m_primary_action.clear();
    auto job = std::move(m_job);
    const QByteArray response = job ? job->takeResponse() : QByteArray();
    job.reset();
    if (!isRunning())
    {
        return false;
    }

    QJsonParseError err{};
    out = QJsonDocument::fromJson(response, &err);
    if (err.error != QJsonParseError::NoError)
    {
        failWith(ResolveFailureKind::GeneralFailure,
                 tr("Invalid JSON response from %1: %2")
                     .arg(source_label, err.errorString()));
        return false;
    }
    return true;
}

bool ModpackResolveTask::takeJsonObjectResponse(QStringView source_label,
                                                QJsonObject& out)
{
    QJsonDocument doc;
    if (!takeJsonResponse(source_label, doc))
    {
        return false;
    }
    if (!doc.isObject())
    {
        failWith(
            ResolveFailureKind::GeneralFailure,
            tr("Unexpected JSON response from %1 (expected object).")
                .arg(source_label));
        return false;
    }
    out = doc.object();
    return true;
}

bool ModpackResolveTask::takeJsonArrayResponse(QStringView source_label,
                                               QJsonArray& out)
{
    QJsonDocument doc;
    if (!takeJsonResponse(source_label, doc))
    {
        return false;
    }
    if (!doc.isArray())
    {
        failWith(
            ResolveFailureKind::GeneralFailure,
            tr("Unexpected JSON response from %1 (expected array).")
                .arg(source_label));
        return false;
    }
    out = doc.array();
    return true;
}

void ModpackResolveTask::onNetJobFailed(QString reason)
{
    const int status = m_primary_action ? m_primary_action->httpStatusCode() : 0;
    m_primary_action.clear();
    m_job.reset();
    if (!isRunning())
    {
        return;
    }

    if (status == 404 || status == 410)
    {
        failWith(ResolveFailureKind::NotFound,
                 tr("Modpack or version not found (%1).").arg(reason));
        return;
    }
    if (status == 401 || status == 403)
    {
        failWith(ResolveFailureKind::AuthFailure,
                 tr("API authentication failed (%1).").arg(reason));
        return;
    }
    failWith(ResolveFailureKind::NetworkFailure, reason);
}

void ModpackResolveTask::onNetJobAborted()
{
    m_primary_action.clear();
    m_job.reset();
    if (isRunning())
    {
        emitAborted();
    }
}

void ModpackResolveTask::startModrinth()
{
    setStatus(tr("Looking up Modrinth modpack '%1'").arg(m_spec.pack));
    const ModrinthAPI api;
    const QString encoded =
        QString::fromUtf8(QUrl::toPercentEncoding(m_spec.pack));
    const QUrl url(u"%1/project/%2"_s.arg(api.apiRoot(), encoded));
    startNetRequest(u"Modrinth::ResolveProject"_s, url,
                    &ModpackResolveTask::onModrinthProjectSucceeded);
}

void ModpackResolveTask::onModrinthProjectSucceeded()
{
    QJsonObject obj;
    if (!takeJsonObjectResponse(u"Modrinth", obj))
    {
        return;
    }

    const QString project_type = Json::ensureString(obj, "project_type");
    if (!project_type.isEmpty() && project_type != "modpack"_L1)
    {
        failWith(ResolveFailureKind::UsageError,
                 tr("Modrinth project '%1' has type '%2', not 'modpack'.")
                     .arg(m_spec.pack, project_type));
        return;
    }

    Modrinth::Modpack pack;
    const auto load_res = Modrinth::loadIndexedPack(pack, obj);
    if (pack.id.isEmpty())
    {
        failWith(ResolveFailureKind::NotFound,
                 tr("Modrinth modpack '%1' not found.").arg(m_spec.pack));
        return;
    }
    if (!load_res)
    {
        failWith(ResolveFailureKind::GeneralFailure, load_res.error());
        return;
    }

    m_resolved.pack_id = pack.id;
    m_resolved.pack_name = !pack.name.isEmpty() ? pack.name : m_spec.pack;
    const QString slug = Json::ensureString(obj, "slug");
    const ModrinthAPI api;
    if (!slug.isEmpty())
    {
        const QString encoded_slug =
            QString::fromUtf8(QUrl::toPercentEncoding(slug));
        m_resolved.website_url = sanitizeRemoteDisplayUrl(
            u"%1/modpack/%2"_s.arg(api.websiteRoot(), encoded_slug));
    }

    setStatus(tr("Fetching Modrinth versions for '%1'").arg(m_resolved.pack_name));
    const QString encoded_id =
        QString::fromUtf8(QUrl::toPercentEncoding(pack.id));
    const QUrl url(u"%1/project/%2/version"_s.arg(api.apiRoot(), encoded_id));
    startNetRequest(u"Modrinth::ResolveVersions"_s, url,
                    &ModpackResolveTask::onModrinthVersionsSucceeded);
}

void ModpackResolveTask::onModrinthVersionsSucceeded()
{
    QJsonDocument doc;
    if (!takeJsonResponse(u"Modrinth", doc))
    {
        return;
    }

    Modrinth::Modpack pack;
    if (const auto load_res = Modrinth::loadIndexedVersions(pack, doc);
        !load_res)
    {
        failWith(ResolveFailureKind::GeneralFailure, load_res.error());
        return;
    }

    ResolveFailureKind kind = ResolveFailureKind::GeneralFailure;
    const auto chosen_res =
        selectModrinthVersion(pack.versions, m_spec.version, &kind);
    if (!chosen_res)
    {
        failWith(kind, chosen_res.error());
        return;
    }

    const auto& ver = chosen_res.value();
    if (ver.download_url.isEmpty())
    {
        failWith(ResolveFailureKind::NotFound,
                 tr("Modrinth version '%1' has no downloadable file.")
                     .arg(ver.version));
        return;
    }
    if (const auto url_res = validateRemoteModpackUrl(
            QUrl(ver.download_url, QUrl::TolerantMode), false);
        !url_res)
    {
        failWith(ResolveFailureKind::GeneralFailure, url_res.error());
        return;
    }

    m_resolved.version_id = ver.id;
    m_resolved.version_name = ver.version;
    m_resolved.download_url = ver.download_url;
    emitSucceeded();
}

void ModpackResolveTask::startFlame()
{
    setStatus(tr("Looking up CurseForge modpack '%1'").arg(m_spec.pack));
    int pack_id = 0;
    if (parsePositiveInt32(m_spec.pack, pack_id))
    {
        const QUrl url(
            u"https://api.curseforge.com/v1/mods/%1"_s.arg(pack_id));
        startNetRequest(u"Flame::ResolvePack"_s, url,
                        &ModpackResolveTask::onFlamePackSucceeded);
        return;
    }

    const QString encoded =
        QString::fromUtf8(QUrl::toPercentEncoding(m_spec.pack));
    const QUrl url(
        u"https://api.curseforge.com/v1/mods/search?gameId=432&classId=%1&slug=%2"_s
            .arg(k_curseforge_modpack_class_id)
            .arg(encoded));
    startNetRequest(u"Flame::ResolvePackBySlug"_s, url,
                    &ModpackResolveTask::onFlamePackSucceeded);
}

void ModpackResolveTask::onFlamePackSucceeded()
{
    QJsonObject root;
    if (!takeJsonObjectResponse(u"CurseForge", root))
    {
        return;
    }

    const QJsonValue data_val = root.value("data"_L1);
    if (data_val.isObject())
    {
        processFlamePackObject(data_val.toObject());
        return;
    }
    if (data_val.isArray())
    {
        const QJsonArray arr = data_val.toArray();
        QVector<QJsonObject> exact;
        for (const auto& entry : arr)
        {
            const QJsonObject obj = entry.toObject();
            if (Json::ensureString(obj, "slug")
                    .compare(m_spec.pack, Qt::CaseInsensitive) == 0)
            {
                exact.append(obj);
            }
        }
        if (exact.size() == 1)
        {
            processFlamePackObject(exact.first());
            return;
        }
        if (exact.size() > 1)
        {
            failWith(ResolveFailureKind::UsageError,
                     tr("Ambiguous CurseForge slug '%1'; specify the numeric "
                        "project ID instead.")
                         .arg(m_spec.pack));
            return;
        }
        if (arr.size() == 1)
        {
            processFlamePackObject(arr.first().toObject());
            return;
        }
    }

    failWith(ResolveFailureKind::NotFound,
             tr("CurseForge modpack '%1' not found.").arg(m_spec.pack));
}

void ModpackResolveTask::processFlamePackObject(const QJsonObject& obj)
{
    const auto id_res = Json::requireInteger(obj, "id");
    if (!id_res)
    {
        failWith(ResolveFailureKind::GeneralFailure, id_res.error());
        return;
    }
    const int class_id = Json::ensureInteger(obj, "classId", 0);
    if (class_id != 0 && class_id != k_curseforge_modpack_class_id)
    {
        failWith(ResolveFailureKind::UsageError,
                 tr("CurseForge project %1 is not a modpack.")
                     .arg(id_res.value()));
        return;
    }

    m_flame_addon_id = id_res.value();
    m_flame_allow_distribution =
        Json::ensureBoolean(obj, "allowModDistribution", true);
    m_resolved.pack_id = QString::number(m_flame_addon_id);
    m_resolved.pack_name = Json::ensureString(obj, "name", m_resolved.pack_id);
    const QJsonObject links = Json::ensureObject(obj, "links");
    m_resolved.website_url =
        sanitizeRemoteDisplayUrl(Json::ensureString(links, "websiteUrl"));

    if (!m_flame_allow_distribution)
    {
        failActionRequired(
            ActionRequiredKind::ThirdPartyDownloadsDisabled,
            tr("This CurseForge modpack has third-party distribution disabled. "
               "Download it manually from CurseForge and import the archive."));
        return;
    }

    int requested_file_id = 0;
    if (parsePositiveInt32(m_spec.version, requested_file_id))
    {
        setStatus(tr("Fetching CurseForge file %1 for '%2'")
                      .arg(requested_file_id)
                      .arg(m_resolved.pack_name));
        const QUrl url(u"https://api.curseforge.com/v1/mods/%1/files/%2"_s
                           .arg(m_flame_addon_id)
                           .arg(requested_file_id));
        m_job.reset(new NetJob(u"Flame::ResolveFile"_s, m_app->network()));
        m_primary_action =
            m_job->addNetAction(Net::Request::makeByteArray(url));
        connect(m_job.get(), &NetJob::succeeded, this,
                &ModpackResolveTask::onFlameSingleFileSucceeded);
        connect(m_job.get(), &NetJob::failed, this,
                &ModpackResolveTask::onFlameSingleFileFailed);
        connect(m_job.get(), &NetJob::aborted, this,
                &ModpackResolveTask::onNetJobAborted);
        m_job->start();
        return;
    }

    startFlameFilesPagination();
}

void ModpackResolveTask::startFlameFilesPagination()
{
    setStatus(tr("Fetching CurseForge files for '%1'").arg(m_resolved.pack_name));
    m_flame_files = {};
    m_flame_files_index = 0;
    m_flame_files_pages_fetched = 0;
    requestFlameFilesPage(0);
}

void ModpackResolveTask::requestFlameFilesPage(int index)
{
    m_flame_files_index = index;
    const QUrl url(
        u"https://api.curseforge.com/v1/mods/%1/files?pageSize=%2&index=%3"_s
            .arg(m_flame_addon_id)
            .arg(k_curseforge_files_page_size)
            .arg(index));
    startNetRequest(u"Flame::ResolveFiles"_s, url,
                    &ModpackResolveTask::onFlameFilesSucceeded);
}

void ModpackResolveTask::finishFlameVersionSelection(
    const QJsonArray& files_array)
{
    const auto files_res = parseFlameFileList(files_array, m_flame_addon_id);
    if (!files_res)
    {
        failWith(ResolveFailureKind::GeneralFailure, files_res.error());
        return;
    }

    ResolveFailureKind kind = ResolveFailureKind::GeneralFailure;
    const auto chosen_res = selectFlameVersion(
        files_res.value(), m_spec.version, m_flame_allow_distribution, &kind);
    if (!chosen_res)
    {
        if (kind == ResolveFailureKind::ActionRequired)
        {
            failActionRequired(ActionRequiredKind::ThirdPartyDownloadsDisabled,
                               chosen_res.error());
            return;
        }
        failWith(kind, chosen_res.error());
        return;
    }

    const auto& ver = chosen_res.value();
    if (const auto url_res = validateRemoteModpackUrl(
            QUrl(ver.downloadUrl, QUrl::TolerantMode), false);
        !url_res)
    {
        failWith(ResolveFailureKind::GeneralFailure, url_res.error());
        return;
    }

    m_resolved.version_id = QString::number(ver.fileId);
    m_resolved.version_name = ver.version;
    m_resolved.download_url = ver.downloadUrl;
    m_resolved.minecraft_version = ver.mcVersion;
    emitSucceeded();
}

void ModpackResolveTask::onFlameFilesSucceeded()
{
    QJsonObject root;
    if (!takeJsonObjectResponse(u"CurseForge", root))
    {
        return;
    }

    const QJsonArray page_data = Json::ensureArray(root, "data");
    for (const auto& entry : page_data)
    {
        m_flame_files.append(entry);
    }
    ++m_flame_files_pages_fetched;

    const FlameFilesPageInfo page_info = parseFlameFilesPagination(
        root, m_flame_files_index, static_cast<int>(page_data.size()),
        m_flame_files_pages_fetched);

    bool need_more_pages = page_info.has_more;
    if (need_more_pages && m_spec.version.isEmpty() &&
        flameFilesContainDownloadableRelease(page_data))
    {
        need_more_pages = false;
    }

    if (need_more_pages)
    {
        requestFlameFilesPage(page_info.next_index);
        return;
    }

    finishFlameVersionSelection(m_flame_files);
}

void ModpackResolveTask::onFlameSingleFileSucceeded()
{
    QJsonObject root;
    if (!takeJsonObjectResponse(u"CurseForge", root))
    {
        return;
    }

    const QJsonObject data_obj = Json::ensureObject(root, "data");
    if (data_obj.isEmpty())
    {
        startFlameFilesPagination();
        return;
    }

    QJsonArray single;
    single.append(data_obj);
    finishFlameVersionSelection(single);
}

void ModpackResolveTask::onFlameSingleFileFailed(QString reason)
{
    const int status = m_primary_action ? m_primary_action->httpStatusCode() : 0;
    m_primary_action.clear();
    m_job.reset();
    if (!isRunning())
    {
        return;
    }
    if (status == 404 || status == 410)
    {
        // Numeric specifier may be a displayName rather than a fileId; fall
        // back to paginated file-list matching.
        startFlameFilesPagination();
        return;
    }
    if (status == 401 || status == 403)
    {
        failWith(ResolveFailureKind::AuthFailure,
                 tr("API authentication failed (%1).").arg(reason));
        return;
    }
    failWith(ResolveFailureKind::NetworkFailure, reason);
}

void ModpackResolveTask::startFtb()
{
    setStatus(tr("Looking up FTB modpack '%1'").arg(m_spec.pack));
    int64_t pack_id = 0;
    if (parsePositiveInt64(m_spec.pack, pack_id))
    {
        const QUrl url(u"%1/modpack/%2"_s.arg(BuildConfig.FTB_API_BASE_URL)
                           .arg(pack_id));
        startNetRequest(u"FTB::ResolvePack"_s, url,
                        &ModpackResolveTask::onFtbPackSucceeded);
        return;
    }

    const QString encoded =
        QString::fromUtf8(QUrl::toPercentEncoding(m_spec.pack));
    const QUrl url(u"%1/modpack/search/20?term=%2"_s.arg(
        BuildConfig.FTB_API_BASE_URL, encoded));
    startNetRequest(u"FTB::SearchPacks"_s, url,
                    &ModpackResolveTask::onFtbSearchSucceeded);
}

void ModpackResolveTask::finishFtbResolution(FTB::Modpack pack)
{
    ResolveFailureKind kind = ResolveFailureKind::GeneralFailure;
    const auto ver_res = selectFtbVersion(pack, m_spec.version, &kind);
    if (!ver_res)
    {
        failWith(kind, ver_res.error());
        return;
    }

    m_resolved.ftb_pack = std::move(pack);
    m_resolved.pack_id = QString::number(m_resolved.ftb_pack.id);
    m_resolved.pack_name = m_resolved.ftb_pack.name;
    m_resolved.version_id = QString::number(ver_res.value().id);
    m_resolved.version_name = ver_res.value().name;
    emitSucceeded();
}

void ModpackResolveTask::onFtbPackSucceeded()
{
    QJsonObject obj;
    if (!takeJsonObjectResponse(u"FTB", obj))
    {
        return;
    }

    if (Json::ensureString(obj, "status") == "error"_L1)
    {
        failWith(ResolveFailureKind::NotFound,
                 tr("FTB modpack '%1' not found.").arg(m_spec.pack));
        return;
    }

    FTB::Modpack pack;
    if (const auto load_res = FTB::loadModpack(pack, obj); !load_res)
    {
        failWith(ResolveFailureKind::GeneralFailure, load_res.error());
        return;
    }

    finishFtbResolution(std::move(pack));
}

void ModpackResolveTask::onFtbSearchSucceeded()
{
    QJsonObject obj;
    if (!takeJsonObjectResponse(u"FTB", obj))
    {
        return;
    }

    if (Json::ensureString(obj, "status") == "error"_L1)
    {
        failWith(ResolveFailureKind::NotFound,
                 tr("FTB modpack '%1' not found.").arg(m_spec.pack));
        return;
    }

    const QJsonArray pack_ids = Json::ensureArray(obj, "packs");
    m_job.reset(new NetJob(u"FTB::FetchCandidates"_s, m_app->network()));
    for (const auto& id_val : pack_ids)
    {
        const qint64 pack_id = id_val.toInteger(-1);
        if (pack_id <= 0)
        {
            continue;
        }
        const QUrl url(u"%1/modpack/%2"_s.arg(BuildConfig.FTB_API_BASE_URL)
                           .arg(pack_id));
        m_job->addNetAction(Net::Request::makeByteArray(url));
    }
    if (m_job->size() == 0)
    {
        m_job.reset();
        failWith(ResolveFailureKind::NotFound,
                 tr("FTB modpack '%1' not found.").arg(m_spec.pack));
        return;
    }

    connect(m_job.get(), &NetJob::aborted, this,
            &ModpackResolveTask::onNetJobAborted);
    connect(m_job.get(), &NetJob::finished, this,
            &ModpackResolveTask::onFtbCandidatesFinished);
    m_job->start();
}

void ModpackResolveTask::onFtbCandidatesFinished()
{
    if (!isRunning())
    {
        return;
    }
    auto job = std::move(m_job);
    const bool any_failed = job && !job->wasSuccessful();
    const QString fail_reason = job ? job->failReason() : QString();

    int received_responses = 0;
    QVector<FTB::Modpack> packs;
    if (job)
    {
        for (NetAction* action : job->actions())
        {
            if (!action)
            {
                continue;
            }
            const QByteArray body = action->takeResponse();
            if (body.isEmpty())
            {
                continue;
            }
            ++received_responses;
            const QJsonDocument doc = QJsonDocument::fromJson(body);
            if (!doc.isObject())
            {
                continue;
            }
            FTB::Modpack pack;
            if (FTB::loadModpack(pack, doc.object()) && !pack.versions.isEmpty())
            {
                packs.append(std::move(pack));
            }
        }
    }
    job.reset();

    if (received_responses == 0 && any_failed)
    {
        failWith(ResolveFailureKind::NetworkFailure,
                 !fail_reason.isEmpty()
                     ? fail_reason
                     : tr("Failed to fetch FTB modpack details."));
        return;
    }

    ResolveFailureKind kind = ResolveFailureKind::GeneralFailure;
    const auto pack_res = selectFtbPack(packs, m_spec.pack, &kind);
    if (!pack_res)
    {
        if (kind == ResolveFailureKind::NotFound && any_failed)
        {
            failWith(ResolveFailureKind::NetworkFailure,
                     !fail_reason.isEmpty()
                         ? fail_reason
                         : tr("Failed to fetch FTB modpack details."));
            return;
        }
        failWith(kind, pack_res.error());
        return;
    }

    finishFtbResolution(pack_res.value());
}

void ModpackResolveTask::startAtl()
{
    setStatus(tr("Fetching ATLauncher pack index"));
    const QUrl url(BuildConfig.ATL_DOWNLOAD_SERVER_URL +
                   u"launcher/json/packsnew.json"_s);
    startNetRequest(u"ATLauncher::PackIndex"_s, url,
                    &ModpackResolveTask::onAtlIndexSucceeded);
}

void ModpackResolveTask::onAtlIndexSucceeded()
{
    QJsonArray arr;
    if (!takeJsonArrayResponse(u"ATLauncher", arr))
    {
        return;
    }

    QVector<ATLauncher::IndexedPack> packs;
    packs.reserve(arr.size());
    for (const auto& entry : arr)
    {
        ATLauncher::IndexedPack pack;
        if (!ATLauncher::loadIndexedPack(pack, entry.toObject()))
        {
            continue;
        }
        if (pack.versions.isEmpty() ||
            pack.type != ATLauncher::PackType::Public || pack.system)
        {
            continue;
        }
        packs.append(std::move(pack));
    }

    ResolveFailureKind kind = ResolveFailureKind::GeneralFailure;
    const auto pack_res = selectAtlPack(packs, m_spec.pack, &kind);
    if (!pack_res)
    {
        failWith(kind, pack_res.error());
        return;
    }

    const auto& pack = pack_res.value();
    const auto ver_res = selectAtlVersion(pack, m_spec.version, &kind);
    if (!ver_res)
    {
        failWith(kind, ver_res.error());
        return;
    }

    m_resolved.pack_id = QString::number(pack.id);
    m_resolved.pack_name = pack.name;
    m_resolved.pack_safe_name = pack.safeName;
    m_resolved.version_id = ver_res.value().version;
    m_resolved.version_name = ver_res.value().version;
    m_resolved.minecraft_version = ver_res.value().minecraft;

    if (!m_load_atl_manifest)
    {
        emitSucceeded();
        return;
    }

    setStatus(tr("Fetching ATLauncher pack manifest for '%1' %2")
                  .arg(pack.name, m_resolved.version_name));
    const QString encoded_pack =
        QString::fromUtf8(QUrl::toPercentEncoding(m_resolved.pack_safe_name));
    const QString encoded_version =
        QString::fromUtf8(QUrl::toPercentEncoding(m_resolved.version_name));
    const QUrl url(u"%1packs/%2/versions/%3/Configs.json"_s.arg(
        BuildConfig.ATL_DOWNLOAD_SERVER_URL, encoded_pack, encoded_version));
    startNetRequest(u"ATLauncher::PackManifest"_s, url,
                    &ModpackResolveTask::onAtlManifestSucceeded);
}

void ModpackResolveTask::onAtlManifestSucceeded()
{
    QJsonObject obj;
    if (!takeJsonObjectResponse(u"ATLauncher manifest", obj))
    {
        return;
    }

    ATLauncher::PackVersion version;
    if (const auto load_res = ATLauncher::loadVersion(version, obj); !load_res)
    {
        failWith(ResolveFailureKind::GeneralFailure, load_res.error());
        return;
    }

    m_resolved.atl_manifest = std::move(version);
    emitSucceeded();
}

void ModpackResolveTask::startTechnic()
{
    setStatus(tr("Looking up Technic modpack '%1'").arg(m_spec.pack));
    const QString encoded =
        QString::fromUtf8(QUrl::toPercentEncoding(m_spec.pack));
    const QUrl url(u"%1modpack/%2?build=%3"_s.arg(
        BuildConfig.TECHNIC_API_BASE_URL, encoded,
        BuildConfig.TECHNIC_API_BUILD));
    startNetRequest(u"Technic::ResolvePack"_s, url,
                    &ModpackResolveTask::onTechnicPackSucceeded);
}

void ModpackResolveTask::onTechnicPackSucceeded()
{
    QJsonObject obj;
    if (!takeJsonObjectResponse(u"Technic", obj))
    {
        return;
    }

    if (obj.contains("error"_L1))
    {
        failWith(ResolveFailureKind::NotFound,
                 tr("Technic modpack '%1' not found (%2).")
                     .arg(m_spec.pack, Json::ensureString(obj, "error")));
        return;
    }

    const QString slug = Json::ensureString(obj, "name", m_spec.pack);
    const QString display_name =
        Json::ensureString(obj, "displayName", slug);
    const QString current_version = Json::ensureString(obj, "version");
    const QString mc_version = Json::ensureString(obj, "minecraft");

    m_resolved.pack_id = slug;
    m_resolved.technic_slug = slug;
    m_resolved.pack_name = display_name;
    m_resolved.minecraft_version = mc_version;
    m_resolved.website_url =
        sanitizeRemoteDisplayUrl(Json::ensureString(obj, "platformUrl"));

    const QJsonValue url_val = obj.value("url"_L1);
    if (url_val.isString() && !url_val.toString().isEmpty())
    {
        if (!m_spec.version.isEmpty() && m_spec.version != current_version)
        {
            failWith(
                ResolveFailureKind::NotFound,
                tr("Single-zip Technic pack '%1' only provides version '%2', "
                   "not '%3'.")
                    .arg(display_name, current_version, m_spec.version));
            return;
        }
        const QString download_url = url_val.toString();
        if (const auto url_res = validateRemoteModpackUrl(
                QUrl(download_url, QUrl::TolerantMode), true);
            !url_res)
        {
            failWith(ResolveFailureKind::GeneralFailure, url_res.error());
            return;
        }
        m_resolved.is_solder = false;
        m_resolved.download_url = download_url;
        m_resolved.version_id = current_version;
        m_resolved.version_name = current_version;
        emitSucceeded();
        return;
    }

    const QJsonValue solder_val = obj.value("solder"_L1);
    if (!solder_val.isString() || solder_val.toString().isEmpty())
    {
        failWith(ResolveFailureKind::GeneralFailure,
                 tr("Technic pack '%1' has neither a download URL nor a Solder "
                    "server.")
                     .arg(display_name));
        return;
    }

    const auto solder_res = validateSolderBaseUrl(solder_val.toString());
    if (!solder_res)
    {
        failWith(ResolveFailureKind::GeneralFailure, solder_res.error());
        return;
    }
    const QUrl solder_base = solder_res.value();
    m_resolved.is_solder = true;
    m_resolved.solder_url = solder_base.toString(QUrl::FullyEncoded);
    m_resolved.version_name = current_version;

    setStatus(tr("Fetching Technic Solder builds for '%1'").arg(display_name));
    m_job.reset(new NetJob(u"Technic::ResolveSolder"_s, m_app->network()));
    const QString encoded_slug =
        QString::fromUtf8(QUrl::toPercentEncoding(slug));
    const QUrl url =
        appendEncodedUrlPath(solder_base, {u"modpack"_s, encoded_slug});
    m_primary_action = m_job->addNetAction(Net::Request::makeByteArray(url));
    connect(m_job.get(), &NetJob::aborted, this,
            &ModpackResolveTask::onNetJobAborted);
    connect(m_job.get(), &NetJob::finished, this,
            &ModpackResolveTask::onTechnicSolderFinished);
    m_job->start();
}

void ModpackResolveTask::onTechnicSolderFinished()
{
    if (!isRunning())
    {
        return;
    }
    auto job = std::move(m_job);
    const bool succeeded = job && job->wasSuccessful();
    const int status = m_primary_action ? m_primary_action->httpStatusCode() : 0;
    const QString fail_reason = job ? job->failReason() : QString();
    const QByteArray response =
        (succeeded && job) ? job->takeResponse() : QByteArray();
    m_primary_action.clear();
    job.reset();

    if (!succeeded)
    {
        if (m_spec.version.isEmpty() && !m_resolved.version_name.isEmpty())
        {
            m_resolved.version_id = m_resolved.version_name;
            emitSucceeded();
            return;
        }
        const ResolveFailureKind kind =
            (status == 404 || status == 410)
                ? ResolveFailureKind::NotFound
                : ((status == 401 || status == 403)
                       ? ResolveFailureKind::AuthFailure
                       : ResolveFailureKind::NetworkFailure);
        failWith(kind,
                 !fail_reason.isEmpty()
                     ? fail_reason
                     : tr("Failed to query Technic Solder server."));
        return;
    }

    TechnicSolder::Pack solder_pack;
    QJsonParseError err{};
    const QJsonDocument doc = QJsonDocument::fromJson(response, &err);
    if (err.error == QJsonParseError::NoError && doc.isObject())
    {
        if (const auto res = TechnicSolder::loadPack(solder_pack, doc.object());
            !res)
        {
            qCWarning(lcModPlatform)
                << "Could not parse Technic Solder pack metadata:"
                << res.error();
        }
    }

    ResolveFailureKind kind = ResolveFailureKind::GeneralFailure;
    const auto ver_res = selectTechnicSolderVersion(
        solder_pack, m_spec.version, m_resolved.version_name, &kind);
    if (!ver_res)
    {
        failWith(kind, ver_res.error());
        return;
    }

    m_resolved.version_id = ver_res.value();
    m_resolved.version_name = ver_res.value();
    emitSucceeded();
}

void ModpackResolveTask::startGtnh()
{
    setStatus(tr("Loading GTNH version list"));
    auto list = m_app->metadataIndex()->get(QString(Gtnh::k_meta_uid));
    list->load(Net::Mode::Online);
    if (auto* task = list->getCurrentTask())
    {
        m_meta_task = task;
        connect(m_meta_task.data(), &Task::finished, this,
                &ModpackResolveTask::onGtnhListFinished, Qt::QueuedConnection);
        return;
    }
    onGtnhListFinished();
}

void ModpackResolveTask::onGtnhListFinished()
{
    if (!isRunning())
    {
        return;
    }
    if (m_meta_task)
    {
        disconnect(m_meta_task.data(), nullptr, this, nullptr);
        m_meta_task.clear();
    }

    const auto list = m_app->metadataIndex()->get(QString(Gtnh::k_meta_uid));
    if (!list->isLoaded())
    {
        failWith(ResolveFailureKind::NetworkFailure,
                 tr("Could not load GTNH versions from the metadata server."));
        return;
    }

    QVector<Meta::VersionPtr> versions = list->versions();
    std::stable_sort(versions.begin(), versions.end(), Gtnh::newerVersion);

    ResolveFailureKind kind = ResolveFailureKind::GeneralFailure;
    const auto chosen_res =
        selectGtnhVersion(versions, m_spec.pack, m_spec.version, &kind);
    if (!chosen_res)
    {
        failWith(kind, chosen_res.error());
        return;
    }

    m_gtnh_version = chosen_res.value();
    setStatus(tr("Loading GTNH version '%1'").arg(m_gtnh_version->version()));
    m_gtnh_version->load(Net::Mode::Offline);
    if (!m_gtnh_version->isLoaded() || !m_gtnh_version->isUpToDate())
    {
        if (!m_gtnh_version->getCurrentTask())
        {
            m_gtnh_version->load(Net::Mode::Online);
        }
        if (auto* task = m_gtnh_version->getCurrentTask())
        {
            m_meta_task = task;
            connect(m_meta_task.data(), &Task::finished, this,
                    &ModpackResolveTask::onGtnhVersionFinished,
                    Qt::QueuedConnection);
            return;
        }
    }
    onGtnhVersionFinished();
}

void ModpackResolveTask::onGtnhVersionFinished()
{
    if (!isRunning())
    {
        return;
    }
    if (m_meta_task)
    {
        disconnect(m_meta_task.data(), nullptr, this, nullptr);
        m_meta_task.clear();
    }

    if (!m_gtnh_version || !m_gtnh_version->isLoaded() ||
        !m_gtnh_version->data())
    {
        failWith(ResolveFailureKind::NetworkFailure,
                 tr("Could not load GTNH version metadata."));
        return;
    }

    const QVector<Gtnh::Download> downloads =
        Gtnh::parseDownloads(m_gtnh_version->data()->modpack);
    ResolveFailureKind kind = ResolveFailureKind::GeneralFailure;
    const auto dl_res = selectGtnhDownload(downloads, m_preferred_java, &kind);
    if (!dl_res)
    {
        failWith(kind, dl_res.error());
        return;
    }

    const auto& dl = dl_res.value();
    if (const auto url_res = validateRemoteModpackUrl(
            QUrl(dl.url, QUrl::TolerantMode), false);
        !url_res)
    {
        failWith(ResolveFailureKind::GeneralFailure, url_res.error());
        return;
    }

    m_resolved.pack_id = QString(Gtnh::k_meta_uid);
    m_resolved.pack_name = u"GT New Horizons"_s;
    m_resolved.version_id = m_gtnh_version->version();
    m_resolved.version_name = m_gtnh_version->version();
    m_resolved.download_url = dl.url;
    m_resolved.gtnh_java = QString::number(dl.min_java);
    m_resolved.website_url = sanitizeRemoteDisplayUrl(
        m_gtnh_version->data()->modpack.value("url"_L1).toString());
    emitSucceeded();
}

}  // namespace ModPlatform

#include "moc_ModpackResolver.cpp"
