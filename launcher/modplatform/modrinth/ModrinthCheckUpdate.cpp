#include "ModrinthCheckUpdate.h"
#include "Logging.h"
#include "ModrinthAPI.h"
#include "ModrinthPackIndex.h"

#include <QDebug>
#include <QJsonDocument>
#include <QJsonObject>
#include <QMap>

#include <utility>

#include "Json.h"
#include "QObjectPtr.h"
#include "modplatform/ModIndex.h"

#include "ModDownloadTask.h"

#include "modplatform/helpers/HashUtils.h"

#include "tasks/ConcurrentTask.h"

using namespace Qt::StringLiterals;

ModrinthCheckUpdate::~ModrinthCheckUpdate()
{
    if (m_current_task)
    {
        disconnect(m_current_task.get(), nullptr, this, nullptr);
        m_current_task->abort();
    }
}

void ModrinthCheckUpdate::clearState()
{
    m_hashers.clear();
    m_mappings.clear();
    m_pending_sources.clear();
    m_errors.clear();
    m_had_hashing = false;
    m_total_sources = 0;
    m_done_sources = 0;
}

bool ModrinthCheckUpdate::abort()
{
    if (!isRunning())
    {
        return true;
    }

    bool aborted = true;
    if (m_current_task)
    {
        auto task = std::move(m_current_task);
        disconnect(task.get(), nullptr, this, nullptr);
        aborted = task->abort();
        task.reset();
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

/* Check for update:
 * - Get latest version available
 * - Compare hash of the latest version with the current hash
 * - If equal, no updates, else, there's updates, so add to the list
 * */
void ModrinthCheckUpdate::executeTask()
{
    m_current_task.reset();
    clearState();

    setStatus(tr("Preparing mods for Modrinth"));
    setProgressFormat(QString());
    setProgress(0, 0);

    m_hash_format = ModPlatform::ProviderCapabilities::hashType(
                        ModPlatform::Provider::MODRINTH)
                        .first();

    auto hashing_task = makeUniqueQObjectPtr<ConcurrentTask>(
        nullptr, u"MakeModrinthHashesTask"_s, 10);
    for (auto* mod : std::as_const(m_mods))
    {
        if (!mod->enabled())
        {
            Q_EMIT checkFailed(mod, tr("Disabled mods won't be updated, to "
                                     "prevent mod duplication issues!"));
            continue;
        }

        // Sadly the API can only handle one hash type per call, so we
        // need to generate a new hash if the current one is inadequate
        // (though it will rarely happen, if at all)
        if (mod->metadata()->hash_format != m_hash_format)
        {
            auto hash_task = Hashing::createModrinthHasher(
                mod->fileinfo().absoluteFilePath());
            m_hashers.append({mod, hash_task.get()});
            hashing_task->addTask(std::move(hash_task));
        }
        else
        {
            m_mappings.insert(mod->metadata()->hash, mod);
        }
    }

    if (!m_hashers.isEmpty())
    {
        m_had_hashing = true;
        hashing_task->setStatusSubject(
            tr("Hashing"),
            m_resource_type == ModPlatform::Mod ? tr("mod") : tr("pack"),
            m_resource_type == ModPlatform::Mod ? tr("mods") : tr("packs"));
        m_current_task = std::move(hashing_task);
        connect(m_current_task.get(), &Task::finished, this,
                &ModrinthCheckUpdate::onHashingFinished);
        connect(m_current_task.get(), &Task::status, this,
                &ModrinthCheckUpdate::setStatus);
        connect(m_current_task.get(), &Task::progress, this,
                &ModrinthCheckUpdate::onHashingProgress);
        connect(m_current_task.get(), &Task::details, this, &Task::details);
        m_current_task->start();
        return;
    }

    startSourceChecks();
}

void ModrinthCheckUpdate::onHashingProgress(qint64 current, qint64 total)
{
    if (total <= 0)
    {
        setProgress(0, 0);
        return;
    }
    const qint64 clamped =
        current < 0 ? 0 : (current > total ? total : current);
    setProgress((clamped * 333) / total, 1000);
}

void ModrinthCheckUpdate::onHashingFinished()
{
    auto task = std::move(m_current_task);
    if (!isRunning())
    {
        return;
    }
    if (task && task->getState() == Task::State::AbortedByUser)
    {
        emitAborted();
        return;
    }

    for (const auto& [mod, hasher] : std::as_const(m_hashers))
    {
        if (hasher->wasSuccessful())
        {
            m_mappings.insert(hasher->getResult(), mod);
        }
        else if (hasher->getState() == Task::State::Failed)
        {
            Q_EMIT checkFailed(mod, hasher->failReason().isEmpty()
                                        ? tr("Failed to generate hash")
                                        : hasher->failReason());
        }
    }
    m_hashers.clear();

    startSourceChecks();
}

void ModrinthCheckUpdate::startSourceChecks()
{
    // A project ID only means something on the source it came from, so ask
    // every source about its own resources
    QMap<QString, QHash<QString, Resource*>> mappings_by_source;
    for (auto it = m_mappings.cbegin(); it != m_mappings.cend(); ++it)
    {
        mappings_by_source[it.value()->metadata()->api_url].insert(it.key(),
                                                                   it.value());
    }
    m_mappings.clear();

    for (auto it = mappings_by_source.cbegin(); it != mappings_by_source.cend();
         ++it)
    {
        const auto source = Modrinth::findSource(it.key());
        if (!source)
        {
            for (auto* mod : it.value())
            {
                Q_EMIT checkFailed(
                    mod, tr("The source %1 is no longer in your Modrinth "
                            "sources.")
                             .arg(it.key()));
            }
            continue;
        }
        m_pending_sources.append({*source, it.value()});
    }

    m_total_sources = m_pending_sources.size();
    m_done_sources = 0;
    setProgress(m_had_hashing ? 333 : 0, 1000);
    checkNextSource();
}

void ModrinthCheckUpdate::onSourceJobProgress(qint64 current, qint64 total)
{
    if (m_total_sources <= 0)
    {
        return;
    }
    const qint64 base = m_had_hashing ? 333 : 0;
    const qint64 span = 1000 - base;
    const qint64 slice = span / m_total_sources;
    const qint64 start = base + m_done_sources * slice;
    if (total <= 0)
    {
        setProgress(start, 1000);
        return;
    }
    const qint64 clamped =
        current < 0 ? 0 : (current > total ? total : current);
    setProgress(start + (clamped * slice) / total, 1000);
}

void ModrinthCheckUpdate::checkNextSource()
{
    if (m_pending_sources.isEmpty())
    {
        if (!m_errors.isEmpty())
        {
            emitFailed(m_errors.join(u'\n'));
            return;
        }
        setProgress(1000, 1000);
        emitSucceeded();
        return;
    }

    const auto& batch = m_pending_sources.first();
    auto job = ModrinthAPI(batch.source)
                   .latestVersions(batch.mappings.keys(), m_hash_format,
                                   m_game_versions, m_loaders,
                                   m_resource_type);

    setStatus(
        tr("Waiting for API response from %1").arg(batch.source.displayName()));

    m_current_task = std::move(job);
    connect(m_current_task.get(), &Task::finished, this,
            &ModrinthCheckUpdate::onSourceJobFinished);
    connect(m_current_task.get(), &Task::progress, this,
            &ModrinthCheckUpdate::onSourceJobProgress);
    connect(m_current_task.get(), &Task::details, this, &Task::details);
    m_current_task->start();
}

void ModrinthCheckUpdate::onSourceJobFinished()
{
    auto job = std::move(m_current_task);
    if (!isRunning() || m_pending_sources.isEmpty())
    {
        return;
    }
    const auto batch = m_pending_sources.takeFirst();
    if (job && job->getState() == Task::State::AbortedByUser)
    {
        emitAborted();
        return;
    }

    if (job && job->getState() == Task::State::Failed)
    {
        m_errors.append(job->failReason());
    }
    else if (job && job->wasSuccessful())
    {
        const QByteArray response =
            static_cast<NetJob*>(job.get())->takeResponse();
        if (const auto res = parseLatestVersions(response, batch.mappings,
                                                 m_hash_format, batch.source);
            !res)
        {
            m_errors.append(res.error());
        }
    }

    ++m_done_sources;
    if (m_total_sources > 0)
    {
        const qint64 base = m_had_hashing ? 333 : 0;
        const qint64 span = 1000 - base;
        setProgress(base + (m_done_sources * span) / m_total_sources, 1000);
    }

    checkNextSource();
}

Result<> ModrinthCheckUpdate::parseLatestVersions(
    const QByteArray& response, const QHash<QString, Resource*>& mappings,
    const QString& format, const Modrinth::Source& source)
{
    auto doc_res = Json::requireDocument(response, u"ModrinthCheckUpdate"_s);
    if (!doc_res)
    {
        qCWarning(lcModPlatform)
            << "Error while parsing JSON response from ModrinthCheckUpdate:"
            << doc_res.error();
        qCWarning(lcModPlatform) << response;

        return doc_res.takeError();
    }
    PTRY_VAR(const QJsonObject root,
             Json::requireObject(doc_res.value(), u"ModrinthCheckUpdate"_s));

    setStatus(tr("Parsing API response from %1").arg(source.displayName()));

    // Sometimes a version may have multiple files, one with
    // "forge" and one with "fabric", so we may want to filter
    // it
    QString loader_filter;
    for (const auto flag : ModAPI::allModLoaders())
    {
        if (m_loaders.testFlag(flag))
        {
            loader_filter = ModAPI::getModLoaderString(flag);
            break;
        }
    }

    for (auto it = mappings.cbegin(); it != mappings.cend(); ++it)
    {
        const auto& hash = it.key();
        auto* mod = it.value();
        const auto project_obj = root.value(hash).toObject();

        // If the returned project is empty, but we have Modrinth
        // metadata, it means this specific version is not available
        if (project_obj.isEmpty())
        {
            qCDebug(lcModPlatform)
                << "Mod " << mod->name() << " got an empty response.";
            qCDebug(lcModPlatform) << "Hash: " << hash;

            Q_EMIT checkFailed(mod,
                               tr("No valid version found for this mod. It's "
                                  "probably unavailable for the current game "
                                  "version / mod loader."));

            continue;
        }

        // Currently, we rely on a couple heuristics to determine
        // whether an update is actually available or not:
        // - The file needs to be preferred: It is either the
        // primary file, or the one found via (explicit) usage of
        // the loader_filter
        // - The version reported by the JAR is different from the
        // version reported by the indexed version (it's usually the
        // case) Such is the pain of having arbitrary files for a
        // given version .-.

        auto project_ver_res = Modrinth::loadIndexedPackVersion(
            project_obj, format, loader_filter);
        if (!project_ver_res)
        {
            qCWarning(lcModPlatform)
                << "Failed to parse Modrinth version for" << mod->name() << ":"
                << project_ver_res.error();
            Q_EMIT checkFailed(mod,
                               tr("Failed to parse Modrinth response: %1")
                                   .arg(project_ver_res.error()));
            continue;
        }
        const auto project_ver = std::move(project_ver_res).value();
        if (project_ver.downloadUrl.isEmpty())
        {
            qCCritical(lcModPlatform) << "Modrinth mod without download url!";
            qCCritical(lcModPlatform) << project_ver.fileName;

            Q_EMIT checkFailed(mod, tr("Mod has an empty download URL"));

            continue;
        }

        const auto& latest_hash = project_ver.hash;
        if ((latest_hash != hash && project_ver.is_preferred) ||
            (mod->status() == ModStatus::NotInstalled))
        {
            if (mod->version() == project_ver.version_number)
            {
                continue;
            }

            // Fake pack with the necessary info to pass to the
            // download task :)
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
            pack.provider = ModPlatform::Provider::MODRINTH;
            pack.apiUrl = source.api_url;

            auto download_task = makeUniqueQObjectPtr<ModDownloadTask>(
                pack, project_ver, m_mods_folder);

            m_updatable.emplace_back(
                pack.name, hash, mod->version(), project_ver.version_number,
                project_ver.changelog, ModPlatform::Provider::MODRINTH,
                std::move(download_task));
            if (!source.isOfficial())
            {
                m_updatable.back().source_name = source.displayName();
            }
        }
    }

    return {};
}

#include "moc_ModrinthCheckUpdate.cpp"
