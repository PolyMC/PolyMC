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

static FlameAPI flameUpdateApi;

namespace
{

QByteArray succeededData(const Net::Download* download,
                         const std::shared_ptr<QByteArray>& data)
{
    return download && download->getState() == Task::State::Succeeded
               ? *data
               : QByteArray();
}

QJsonObject parseDataObject(const QByteArray& response)
{
    if (response.isEmpty())
    {
        return {};
    }

    QJsonParseError parse_error{};
    QJsonDocument doc = QJsonDocument::fromJson(response, &parse_error);
    if (parse_error.error != QJsonParseError::NoError)
    {
        qCWarning(lcModPlatform)
            << "Error while parsing JSON response from FlameCheckUpdate at "
            << parse_error.offset << " reason: " << parse_error.errorString();
        qCWarning(lcModPlatform) << response;
        return {};
    }

    try
    {
        auto doc_obj = Json::requireObject(doc);
        return Json::requireObject(doc_obj, "data");
    }
    catch (Json::JsonException& e)
    {
        qCWarning(lcModPlatform) << e.cause();
        qCDebug(lcModPlatform) << doc;
        return {};
    }
}

QString getFileInfoURL(int addonId, int fileId)
{
    return QString("https://api.curseforge.com/v1/mods/%1/files/%2")
        .arg(QString::number(addonId), QString::number(fileId));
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
                                void (FlameCheckUpdate::*onFinished)())
{
    m_net_job = std::move(job);
    connect(m_net_job.get(), &Task::finished, this, onFinished);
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

    auto versions_job = makeUniqueQObjectPtr<NetJob>("Flame::CheckUpdate",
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
                                       m_game_versions, m_loaders};
        auto dl = Net::Download::makeByteArray(
            QUrl(flameUpdateApi.getLatestVersionURL(args)), check.response);
        check.download = dl.get();
        versions_job->addNetAction(std::move(dl));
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

    auto details_job = makeUniqueQObjectPtr<NetJob>("Flame::CheckUpdateDetails",
                                                    APPLICATION->network());
    for (auto& check : m_checks)
    {
        auto* mod = check.mod;
        auto latest_ver = FlameAPI::parseLatestVersion(
            succeededData(check.download, check.response), m_game_versions);

        if (!latest_ver.addonId.isValid())
        {
            Q_EMIT checkFailed(mod,
                             tr("No valid version found for this mod. It's "
                                "probably unavailable for the current game "
                                "version / mod loader."));
            continue;
        }

        if (latest_ver.downloadUrl.isEmpty() &&
            latest_ver.fileId != mod->metadata()->file_id)
        {
            BlockedMod blocked{mod, latest_ver, std::make_shared<QByteArray>(),
                               nullptr};
            auto url = QString("https://api.curseforge.com/v1/mods/%1")
                           .arg(latest_ver.addonId.toString());
            auto dl =
                Net::Download::makeByteArray(QUrl(url), blocked.response);
            blocked.download = dl.get();
            details_job->addNetAction(std::move(dl));
            m_blocked.push_back(std::move(blocked));
            continue;
        }

        if (!latest_ver.hash.isEmpty() &&
            (mod->metadata()->hash != latest_ver.hash ||
             mod->status() == ModStatus::NotInstalled))
        {
            Update update{mod,
                          latest_ver,
                          mod->version(),
                          std::make_shared<QByteArray>(),
                          std::make_shared<QByteArray>(),
                          nullptr,
                          nullptr};
            auto changelog_dl = Net::Download::makeByteArray(
                QUrl(flameUpdateApi.getModFileChangelogURL(
                    latest_ver.addonId.toInt(), latest_ver.fileId.toInt())),
                update.changelog);
            update.changelog_download = changelog_dl.get();
            details_job->addNetAction(std::move(changelog_dl));
            if (update.old_version.isEmpty() &&
                mod->status() != ModStatus::NotInstalled)
            {
                auto file_info_dl = Net::Download::makeByteArray(
                    QUrl(getFileInfoURL(latest_ver.addonId.toInt(),
                                        mod->metadata()->file_id.toInt())),
                    update.file_info);
                update.file_info_download = file_info_dl.get();
                details_job->addNetAction(std::move(file_info_dl));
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
        auto data_obj =
            parseDataObject(succeededData(blocked.download, blocked.response));
        if (!data_obj.isEmpty())
        {
            try
            {
                FlameMod::loadIndexedPack(pack, data_obj);
            }
            catch (Json::JsonException& e)
            {
                qCWarning(lcModPlatform) << e.cause();
            }
        }
        auto recover_url =
            QString("%1/download/%2")
                .arg(pack.websiteUrl, blocked.version.fileId.toString());
        Q_EMIT checkFailed(blocked.mod,
                         tr("Mod has a new update available, but is not "
                            "downloadable using CurseForge."),
                         QUrl(recover_url));
    }

    for (auto& update : m_updates)
    {
        auto* mod = update.mod;

        // Fake pack with the necessary info to pass to the download task :)
        ModPlatform::IndexedPack pack;
        pack.name = mod->name();
        pack.slug = mod->metadata()->slug;
        pack.addonId = mod->metadata()->project_id;
        pack.websiteUrl = mod->homeurl();
        for (auto& author : mod->authors())
        {
            pack.authors.append({author, ""});
        }
        pack.description = mod->description();
        pack.provider = ModPlatform::Provider::FLAME;

        auto data_obj = parseDataObject(
            succeededData(update.file_info_download, update.file_info));
        if (!data_obj.isEmpty())
        {
            try
            {
                update.old_version =
                    FlameMod::loadIndexedPackVersion(data_obj).version;
            }
            catch (Json::JsonException& e)
            {
                qCWarning(lcModPlatform) << e.cause();
            }
        }

        auto changelog =
            succeededData(update.changelog_download, update.changelog);
        auto download_task = makeUniqueQObjectPtr<ModDownloadTask>(
            pack, update.version, m_mods_folder);
        m_updatable.emplace_back(
            pack.name, mod->metadata()->hash, update.old_version,
            update.version.version,
            changelog.isEmpty() ? QString()
                                : FlameAPI::parseModFileChangelog(changelog),
            ModPlatform::Provider::FLAME, std::move(download_task));
    }

    clearState();
    emitSucceeded();
}

#include "moc_FlameCheckUpdate.cpp"
