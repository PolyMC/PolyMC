#include "FlameCheckUpdate.h"
#include "Logging.h"
#include "FlameAPI.h"
#include "FlameModIndex.h"

#include "Application.h"
#include "Json.h"
#include "minecraft/mod/ModDetails.h"
#include "modplatform/ModIndex.h"
#include "net/Download.h"

#include "ModDownloadTask.h"

#include <QByteArray>
#include <QDebug>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonParseError>
#include <QString>

#include <memory>
#include <utility>

using namespace Qt::StringLiterals;

namespace
{

const FlameAPI g_flame_update_api{};

QByteArray succeededData(const Net::Download* download,
                         const std::shared_ptr<QByteArray>& data)
{
    return download && download->getState() == Task::State::Succeeded
               ? *data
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
        return Unexpected(std::move(doc_res).error());
    }

    auto doc_object_res = Json::requireObject(doc_res.value());
    if (!doc_object_res)
    {
        qCWarning(lcModPlatform) << doc_object_res.error();
        qCDebug(lcModPlatform) << doc_res.value();
        return Unexpected(std::move(doc_object_res).error());
    }
    auto data_res = Json::requireObject(doc_object_res.value(), "data");
    if (!data_res)
    {
        qCWarning(lcModPlatform) << data_res.error();
        qCDebug(lcModPlatform) << doc_res.value();
        return Unexpected(std::move(data_res).error());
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
                                                     APPLICATION->network());
    for (auto* mod : std::as_const(m_mods))
    {
        if (!mod->enabled())
        {
            Q_EMIT checkFailed(mod, tr("Disabled mods won't be updated, to "
                                     "prevent mod duplication issues!"));
            continue;
        }

        VersionCheck check{mod, std::make_shared<QByteArray>(), nullptr};
        ModAPI::VersionSearchArgs args{mod->metadata()->project_id.toString(),
                                       m_game_versions, m_loaders,
                                       m_resource_type};
        auto download = Net::Download::makeByteArray(
            QUrl(g_flame_update_api.getLatestVersionURL(args)), check.response);
        check.download = download.get();
        versions_job->addNetAction(std::move(download));
        m_checks.push_back(std::move(check));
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
        clearState();
        emitAborted();
        return;
    }

    setStatus(tr("Parsing update responses from CurseForge"));
    setProgressFormat(QString());

    auto details_job = makeUniqueQObjectPtr<NetJob>(
        u"Flame::CheckUpdateDetails"_s, APPLICATION->network());
    for (const auto& check : m_checks)
    {
        auto* mod = check.mod;
        if (!check.download ||
            check.download->getState() != Task::State::Succeeded)
        {
            const QString reason = check.download ? check.download->failReason()
                                                  : QString();
            Q_EMIT checkFailed(
                mod, reason.isEmpty()
                         ? tr("Failed to fetch latest version from CurseForge.")
                         : reason);
            continue;
        }

        const auto& response = check.response;
        auto latest_res =
            FlameAPI::parseLatestVersion(*response, m_game_versions);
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
            BlockedMod blocked{mod, latest_version,
                               std::make_shared<QByteArray>(), nullptr};
            const QString url = u"https://api.curseforge.com/v1/mods/%1"_s
                                    .arg(latest_version.addonId.toString());
            auto download =
                Net::Download::makeByteArray(QUrl(url), blocked.response);
            blocked.download = download.get();
            details_job->addNetAction(std::move(download));
            m_blocked.push_back(std::move(blocked));
            continue;
        }

        if (!latest_version.hash.isEmpty() &&
            (mod->metadata()->hash != latest_version.hash ||
             mod->status() == ModStatus::NotInstalled))
        {
            Update update{mod,
                          latest_version,
                          mod->version(),
                          std::make_shared<QByteArray>(),
                          std::make_shared<QByteArray>(),
                          nullptr,
                          nullptr};
            auto changelog_download = Net::Download::makeByteArray(
                QUrl(g_flame_update_api.getModFileChangelogURL(
                    latest_version.addonId.toInt(),
                    latest_version.fileId.toInt())),
                update.changelog);
            update.changelog_download = changelog_download.get();
            details_job->addNetAction(std::move(changelog_download));
            if (update.old_version.isEmpty() &&
                mod->status() != ModStatus::NotInstalled)
            {
                auto file_info_download = Net::Download::makeByteArray(
                    QUrl(getFileInfoURL(latest_version.addonId.toInt(),
                                        mod->metadata()->file_id.toInt())),
                    update.file_info);
                update.file_info_download = file_info_download.get();
                details_job->addNetAction(std::move(file_info_download));
            }
            m_updates.push_back(std::move(update));
        }
    }
    m_checks.clear();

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
        const auto data = succeededData(blocked.download, blocked.response);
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
        const QString recover_url =
            u"%1/download/%2"_s
                .arg(pack.websiteUrl, blocked.version.fileId.toString());
        Q_EMIT checkFailed(blocked.mod,
                           tr("Mod has a new update available, but is not "
                              "downloadable using CurseForge."),
                           QUrl(recover_url));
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

        const auto file_info_data =
            succeededData(update.file_info_download, update.file_info);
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

        const auto changelog =
            succeededData(update.changelog_download, update.changelog);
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
