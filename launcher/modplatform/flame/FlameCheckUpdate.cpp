#include "FlameCheckUpdate.h"
#include "Logging.h"
#include "FlameAPI.h"
#include "FlameModIndex.h"

#include "LauncherServices.h"
#include "Json.h"
#include "minecraft/mod/ModDetails.h"
#include "modplatform/ModIndex.h"
#include "net/Request.h"

#include "ModDownloadTask.h"

#include <QByteArray>
#include <QDebug>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonParseError>
#include <QString>

#include <utility>

using namespace Qt::StringLiterals;

namespace
{

QByteArray succeededData(const Net::Request* download)
{
    return download && download->getState() == Task::State::Succeeded
               ? download->response()
               : QByteArray();
}

[[nodiscard]] Result<QJsonObject> parseDataObject(const QByteArray& response)
{
    if (response.isEmpty())
    {
        return Unexpected(u"Empty response from CurseForge."_s);
    }

    auto doc_res = Json::requireDocument(response, u"FlameCheckUpdate"_s);
    if (!doc_res)
    {
        qCWarning(lcModPlatform)
            << "Error while parsing JSON response from FlameCheckUpdate:"
            << doc_res.error();
        qCWarning(lcModPlatform) << response;
        return doc_res.takeError();
    }

    auto doc_object_res = Json::requireObject(doc_res.value());
    if (!doc_object_res)
    {
        qCWarning(lcModPlatform) << doc_object_res.error();
        qCDebug(lcModPlatform) << doc_res.value();
        return doc_object_res.takeError();
    }
    auto data_res = Json::requireObject(doc_object_res.value(), "data");
    if (!data_res)
    {
        qCWarning(lcModPlatform) << data_res.error();
        qCDebug(lcModPlatform) << doc_res.value();
        return data_res.takeError();
    }
    return std::move(data_res).value();
}

QString getFileInfoURL(int addon, int file)
{
    return u"https://api.curseforge.com/v1/mods/%1/files/%2"_s
        .arg(QString::number(addon), QString::number(file));
}

}  // namespace

FlameCheckUpdate::~FlameCheckUpdate()
{
    if (m_net_job)
    {
        disconnect(m_net_job.get(), nullptr, this, nullptr);
        m_net_job->abort();
    }
}

void FlameCheckUpdate::clearState()
{
    m_checks.clear();
    m_blocked.clear();
    m_updates.clear();
}

bool FlameCheckUpdate::abort()
{
    if (!isRunning())
    {
        return true;
    }

    bool aborted = true;
    if (m_net_job)
    {
        auto job = std::move(m_net_job);
        disconnect(job.get(), nullptr, this, nullptr);
        aborted = job->abort();
        job.reset();
    }

    clearState();

    if (aborted)
    {
        emitAborted();
    }
    else
    {
        emitFailed(tr("Failed to abort task."));
    }
    return aborted;
}

void FlameCheckUpdate::startJob(NetJob::Ptr job,
                                void (FlameCheckUpdate::*callback)())
{
    m_net_job = std::move(job);
    connect(m_net_job.get(), &Task::finished, this, callback);
    connect(m_net_job.get(), &Task::progress, this,
            &FlameCheckUpdate::setProgress);
    connect(m_net_job.get(), &Task::progressFormat, this,
            &FlameCheckUpdate::setProgressFormat);
    connect(m_net_job.get(), &Task::details, this, &Task::details);
    m_net_job->start();
}

/* Check for update:
 * - Get latest version available
 * - Compare hash of the latest version with the current hash
 * - If equal, no updates, else, there's updates, so add to the list
 * */
void FlameCheckUpdate::executeTask()
{
    m_net_job.reset();
    clearState();

    setStatus(tr("Preparing mods for CurseForge"));
    setProgressFormat(QString());

    auto versions_job = makeUniqueQObjectPtr<NetJob>(u"Flame::CheckUpdate"_s,
                                                     LAUNCHER_SERVICES->network());
    for (auto* mod : std::as_const(m_mods))
    {
        if (!mod->enabled())
        {
            Q_EMIT checkFailed(mod, tr("Disabled mods won't be updated, to "
                                     "prevent mod duplication issues!"));
            continue;
        }

        ModAPI::VersionSearchArgs args{mod->metadata()->project_id.toString(),
                                       m_game_versions, m_loaders,
                                       m_resource_type};
        const FlameAPI flame_api;
        auto download = Net::Request::makeByteArray(
            QUrl(flame_api.getLatestVersionURL(args)));
        m_checks.push_back({mod, download.get()});
        versions_job->addNetAction(std::move(download));
    }

    if (m_checks.empty())
    {
        emitSucceeded();
        return;
    }

    setStatus(tr("Checking for updates on CurseForge"));
    startJob(std::move(versions_job), &FlameCheckUpdate::onVersionsFinished);
}

void FlameCheckUpdate::onVersionsFinished()
{
    auto job = std::move(m_net_job);
    if (!isRunning())
    {
        return;
    }
    if (job && job->getState() == Task::State::AbortedByUser)
    {
        job.reset();
        clearState();
        emitAborted();
        return;
    }

    setStatus(tr("Parsing update responses from CurseForge"));
    setProgressFormat(QString());

    auto details_job = makeUniqueQObjectPtr<NetJob>(
        u"Flame::CheckUpdateDetails"_s, LAUNCHER_SERVICES->network());
    for (const auto& check : m_checks)
    {
        auto* mod = check.mod;
        if (!check.m_download ||
            check.m_download->getState() != Task::State::Succeeded)
        {
            const QString reason =
                check.m_download ? check.m_download->failReason() : QString();
            Q_EMIT checkFailed(
                mod, reason.isEmpty()
                         ? tr("Failed to fetch latest version from CurseForge.")
                         : reason);
            continue;
        }

        auto latest_res = FlameAPI::parseLatestVersion(
            check.m_download->response(), m_game_versions,
            m_resource_type == ModAPI::Mod ? m_loaders : ModAPI::Unspecified);
        if (!latest_res)
        {
            Q_EMIT checkFailed(mod,
                               tr("Failed to parse CurseForge response: %1")
                                   .arg(latest_res.error()));
            continue;
        }
        const auto latest_version = std::move(latest_res).value();

        if (!latest_version.addonId.isValid())
        {
            Q_EMIT checkFailed(mod,
                               tr("No valid version found for this mod. It's "
                                  "probably unavailable for the current game "
                                  "version / mod loader."));
            continue;
        }

        if (latest_version.downloadUrl.isEmpty() &&
            latest_version.fileId != mod->metadata()->file_id)
        {
            const QString url = u"https://api.curseforge.com/v1/mods/%1"_s
                                    .arg(latest_version.addonId.toString());
            auto download = Net::Request::makeByteArray(QUrl(url));
            m_blocked.push_back({mod, latest_version, download.get()});
            details_job->addNetAction(std::move(download));
            continue;
        }

        if (!latest_version.hash.isEmpty() &&
            (mod->metadata()->hash != latest_version.hash ||
             mod->status() == ModStatus::NotInstalled))
        {
            Update update{mod, latest_version, mod->version(), nullptr,
                          nullptr};
            const FlameAPI flame_api;
            auto changelog_download = Net::Request::makeByteArray(
                QUrl(flame_api.getModFileChangelogURL(
                    latest_version.addonId.toInt(),
                    latest_version.fileId.toInt())));
            update.m_changelog_download = changelog_download.get();
            details_job->addNetAction(std::move(changelog_download));
            if (update.old_version.isEmpty() &&
                mod->status() != ModStatus::NotInstalled)
            {
                auto file_info_download = Net::Request::makeByteArray(
                    QUrl(getFileInfoURL(latest_version.addonId.toInt(),
                                        mod->metadata()->file_id.toInt())));
                update.m_file_info_download = file_info_download.get();
                details_job->addNetAction(std::move(file_info_download));
            }
            m_updates.push_back(std::move(update));
        }
    }
    m_checks.clear();
    job.reset();

    if (details_job->size() == 0)
    {
        finishUpdates();
        return;
    }

    setStatus(tr("Fetching changelogs from CurseForge"));
    startJob(std::move(details_job), &FlameCheckUpdate::onDetailsFinished);
}

void FlameCheckUpdate::onDetailsFinished()
{
    auto job = std::move(m_net_job);
    if (!isRunning())
    {
        return;
    }
    if (job && job->getState() == Task::State::AbortedByUser)
    {
        job.reset();
        clearState();
        emitAborted();
        return;
    }

    finishUpdates();
}

void FlameCheckUpdate::finishUpdates()
{
    for (const auto& blocked : m_blocked)
    {
        ModPlatform::IndexedPack pack;
        const auto data = succeededData(blocked.m_download);
        if (!data.isEmpty())
        {
            if (auto data_res = parseDataObject(data); data_res)
            {
                if (const auto res =
                        FlameMod::loadIndexedPack(pack, data_res.value());
                    !res)
                {
                    qCWarning(lcModPlatform) << res.error();
                }
            }
        }
        const QUrl recover_url =
            pack.websiteUrl.isEmpty()
                ? QUrl()
                : QUrl(u"%1/download/%2"_s.arg(
                      pack.websiteUrl, blocked.version.fileId.toString()));
        Q_EMIT checkFailed(blocked.mod,
                           tr("Mod has a new update available, but is not "
                              "downloadable using CurseForge."),
                           recover_url);
    }

    for (auto& update : m_updates)
    {
        const auto* mod = update.mod;

        // Fake pack with the necessary info to pass to the download task :)
        ModPlatform::IndexedPack pack;
        pack.name = mod->name();
        pack.slug = mod->metadata()->slug;
        pack.addonId = mod->metadata()->project_id;
        pack.websiteUrl = mod->homeurl();
        const auto authors = mod->authors();
        for (const auto& author : authors)
        {
            pack.authors.append({author, u""_s});
        }
        pack.description = mod->description();
        pack.provider = ModPlatform::Provider::FLAME;

        const auto file_info_data = succeededData(update.m_file_info_download);
        if (!file_info_data.isEmpty())
        {
            if (auto data_res = parseDataObject(file_info_data); data_res)
            {
                if (auto version_res =
                        FlameMod::loadIndexedPackVersion(data_res.value());
                    version_res)
                {
                    update.old_version = std::move(version_res.value().version);
                }
                else
                {
                    qCWarning(lcModPlatform) << version_res.error();
                }
            }
        }

        const auto changelog = succeededData(update.m_changelog_download);
        QString changelog_text;
        if (!changelog.isEmpty())
        {
            if (auto changelog_res = FlameAPI::parseModFileChangelog(changelog);
                changelog_res)
            {
                changelog_text = std::move(changelog_res).value();
            }
            else
            {
                qCWarning(lcModPlatform)
                    << "Failed to parse changelog:" << changelog_res.error();
            }
        }
        auto download_task = makeUniqueQObjectPtr<ModDownloadTask>(
            pack, update.version, m_mods_folder);
        m_updatable.emplace_back(pack.name, mod->metadata()->hash,
                                 update.old_version, update.version.version,
                                 std::move(changelog_text),
                                 ModPlatform::Provider::FLAME,
                                 std::move(download_task));
    }

    clearState();
    emitSucceeded();
}

#include "moc_FlameCheckUpdate.cpp"
