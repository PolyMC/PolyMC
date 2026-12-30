#include "EnsureMetadataTask.h"
#include "Logging.h"

#include <QDebug>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonParseError>
#include <QPointer>
#include <utility>

#include "Json.h"

#include "minecraft/mod/MetadataHandler.h"
#include "minecraft/mod/Resource.h"
#include "minecraft/mod/tasks/LocalModUpdateTask.h"

#include "modplatform/flame/FlameAPI.h"
#include "modplatform/flame/FlameModIndex.h"
#include "modplatform/modrinth/ModrinthAPI.h"
#include "modplatform/modrinth/ModrinthPackIndex.h"

#include "net/NetJob.h"

using namespace Qt::StringLiterals;

namespace
{
// Hashing failures are already reported for each mod, so they shouldn't make
// the whole hashing step fail
class HashingTask : public ConcurrentTask
{
public:
    using ConcurrentTask::ConcurrentTask;

protected:
    void startNext() override
    {
        if (!m_aborted && m_queue.isEmpty() && m_doing.isEmpty() && isRunning())
        {
            emitSucceeded();
            return;
        }
        ConcurrentTask::startNext();
    }
};
}  // namespace

EnsureMetadataTask::EnsureMetadataTask(Resource* resource, QDir dir,
                                       ModPlatform::Provider provider,
                                       Modrinth::Source source,
                                       ModPlatform::ResourceType type)
    : Task(nullptr),
      m_index_dir(std::move(dir)),
      m_provider(provider),
      m_source(std::move(source)),
      m_resource_type(type),
      m_hashing_task(nullptr)
{
    const auto hash_task = createNewHash(resource);
    if (!hash_task)
    {
        return;
    }
    auto hash_res = hash_task->computeHash();
    if (!hash_res)
    {
        qCWarning(lcModPlatform) << hash_res.error();
        m_failed_initial_mods.append(resource);
    }
    else
    {
        m_mods.insert(std::move(hash_res).value(), resource);
    }
}

EnsureMetadataTask::EnsureMetadataTask(QList<Resource*>& resources, QDir dir,
                                       ModPlatform::Provider provider,
                                       Modrinth::Source source,
                                       ModPlatform::ResourceType type)
    : Task(nullptr),
      m_index_dir(std::move(dir)),
      m_provider(provider),
      m_source(std::move(source)),
      m_resource_type(type)
{
    m_hashing_task.reset(new HashingTask(nullptr, u"MakeHashesTask"_s, 10));
    m_hashing_task->setStatusSubject(
        tr("Hashing"),
        m_resource_type == ModPlatform::Mod ? tr("mod") : tr("pack"),
        m_resource_type == ModPlatform::Mod ? tr("mods") : tr("packs"));
    for (auto* resource : std::as_const(resources))
    {
        auto hash_task = createNewHash(resource);
        if (!hash_task)
        {
            continue;
        }
        m_hash_mods.insert(hash_task.get(), resource);
        connect(hash_task.get(), &Task::succeeded, this,
                &EnsureMetadataTask::onHashSucceeded);
        connect(hash_task.get(), &Task::failed, this,
                &EnsureMetadataTask::onHashFailed);
        m_hashing_task->addTask(std::move(hash_task));
    }
}

EnsureMetadataTask::~EnsureMetadataTask()
{
    if (m_current_task && m_current_task->isRunning())
    {
        disconnect(m_current_task.get(), nullptr, this, nullptr);
        m_current_task->abort();
    }
}

void EnsureMetadataTask::onHashSucceeded()
{
    auto* sender_object = sender();
    auto it = m_hash_mods.find(sender_object);
    if (it == m_hash_mods.end())
    {
        return;
    }
    auto* mod = it.value();
    m_hash_mods.erase(it);
    const auto* hasher = static_cast<const Hashing::Hasher*>(sender_object);
    m_mods.insert(hasher->getResult(), mod);
}

void EnsureMetadataTask::onHashFailed()
{
    auto it = m_hash_mods.find(sender());
    if (it == m_hash_mods.end())
    {
        return;
    }
    auto* mod = it.value();
    m_hash_mods.erase(it);
    finishResource(mod, false, {}, RemoveFromList::No);
}

Hashing::Hasher::Ptr EnsureMetadataTask::createNewHash(
    Resource* resource) const
{
    if (!resource || resource->type() == ResourceType::UNKNOWN ||
        resource->type() == ResourceType::FOLDER)
    {
        return nullptr;
    }

    return Hashing::createHasher(resource->fileinfo().absoluteFilePath(),
                                 m_provider);
}

bool EnsureMetadataTask::abort()
{
    if (!isRunning())
    {
        return true;
    }

    if (m_current_task)
    {
        disconnect(m_current_task.get(), nullptr, this, nullptr);
        m_current_task->abort();
        m_current_task.reset();
    }

    m_mods.clear();
    m_temp_versions.clear();
    m_addon_ids.clear();

    emitAborted();
    return true;
}

void EnsureMetadataTask::executeTask()
{
    setStatus(tr("Checking mod metadata"));
    setProgress(0, 0);

    for (auto* mod : std::as_const(m_failed_initial_mods))
    {
        finishResource(mod, false, {}, RemoveFromList::No);
    }
    m_failed_initial_mods.clear();

    // Remove the handled mods through the iterator, removing them from the list
    // while looping over it isn't safe
    for (auto it = m_mods.begin(); it != m_mods.end();)
    {
        auto* mod = it.value();
        if (mod->type() == ResourceType::UNKNOWN)
        {
            qCDebug(lcModPlatform)
                << "Resource" << mod->name() << "is invalid!";
            finishResource(mod, false, it.key(), RemoveFromList::No);
            it = m_mods.erase(it);
            continue;
        }

        // They already have the right metadata :o
        if (mod->status() != ModStatus::NoMetadata && mod->metadata() &&
            mod->metadata()->provider == m_provider)
        {
            qCDebug(lcModPlatform) << "Mod" << mod->name() << "already has metadata!";
            finishResource(mod, true, it.key(), RemoveFromList::No);
            it = m_mods.erase(it);
            continue;
        }

        // Folders don't have metadata
        if (mod->type() == ResourceType::FOLDER)
        {
            finishResource(mod, true, it.key(), RemoveFromList::No);
            it = m_mods.erase(it);
            continue;
        }

        ++it;
    }

    if (m_mods.isEmpty())
    {
        emitSucceeded();
        return;
    }

    NetJob::Ptr version_task;

    switch (m_provider)
    {
        case (ModPlatform::Provider::MODRINTH):
            version_task = modrinthVersionsTask();
            break;
        case (ModPlatform::Provider::FLAME):
            version_task = flameVersionsTask();
            break;
    }

    if (!version_task)
    {
        invalidateLeftover();
        return;
    }

    connect(version_task.get(), &Task::finished, this,
            &EnsureMetadataTask::onVersionTaskFinished);
    connect(version_task.get(), &Task::progress, this,
            &EnsureMetadataTask::onVersionTaskProgress);
    connect(version_task.get(), &Task::details, this, &Task::details);

    setStatus(
        tr("Requesting metadata from %1")
            .arg(ModPlatform::ProviderCapabilities::readableName(m_provider)));

    m_current_task = std::move(version_task);
    m_current_task->start();
}

void EnsureMetadataTask::invalidateLeftover()
{
    for (auto it = m_mods.constBegin(); it != m_mods.constEnd(); ++it)
    {
        finishResource(it.value(), false, it.key(), RemoveFromList::No);
    }
    m_mods.clear();

    setProgress(1000, 1000);
    emitSucceeded();
}

void EnsureMetadataTask::setHalfProgress(qint64 current, qint64 total,
                                         qint64 offset)
{
    if (total <= 0)
    {
        setProgress(offset, offset == 0 ? 0 : 1000);
        return;
    }
    const qint64 clamped =
        current < 0 ? 0 : (current > total ? total : current);
    setProgress(offset + (clamped * 500) / total, 1000);
}

void EnsureMetadataTask::onVersionTaskProgress(qint64 current, qint64 total)
{
    setHalfProgress(current, total, 0);
}

void EnsureMetadataTask::onProjectTaskProgress(qint64 current, qint64 total)
{
    setHalfProgress(current, total, 500);
}

void EnsureMetadataTask::onVersionTaskFinished()
{
    setProgress(500, 1000);
    NetJob::Ptr project_task = projectsTask();
    if (!project_task)
    {
        m_current_task.reset();
        invalidateLeftover();
        return;
    }

    connect(project_task.get(), &Task::finished, this,
            &EnsureMetadataTask::onProjectTaskFinished);
    connect(project_task.get(), &Task::progress, this,
            &EnsureMetadataTask::onProjectTaskProgress);
    connect(project_task.get(), &Task::details, this, &Task::details);

    m_current_task = std::move(project_task);
    m_current_task->start();
}

void EnsureMetadataTask::onProjectTaskFinished()
{
    m_current_task.reset();
    invalidateLeftover();
}

void EnsureMetadataTask::finishResource(Resource* resource, bool ready,
                                        const QString& key,
                                        RemoveFromList remove)
{
    Q_ASSERT(resource != nullptr);

    if (ready)
    {
        qCDebug(lcModPlatform)
            << u"Generated metadata for %1"_s.arg(resource->name());
        Q_EMIT metadataReady(resource);
    }
    else
    {
        qCDebug(lcModPlatform)
            << u"Failed to generate metadata for %1"_s.arg(resource->name());
        Q_EMIT metadataFailed(resource);
    }

    if (remove == RemoveFromList::Yes && !key.isEmpty())
    {
        m_mods.remove(key);
    }
}

// Modrinth

NetJob::Ptr EnsureMetadataTask::modrinthVersionsTask()
{
    const auto hash_type = ModPlatform::ProviderCapabilities::hashType(
                               ModPlatform::Provider::MODRINTH)
                               .first();

    auto version_task =
        ModrinthAPI(m_source).currentVersions(m_mods.keys(), hash_type);

    connect(version_task.get(), &NetJob::succeeded, this,
            &EnsureMetadataTask::onModrinthVersionsReceived);

    return version_task;
}

void EnsureMetadataTask::onModrinthVersionsReceived()
{
    if (!m_current_task)
    {
        return;
    }
    const QByteArray& response = m_current_task->response();
    QJsonParseError parse_error{};
    const QJsonDocument doc = QJsonDocument::fromJson(response, &parse_error);
    if (parse_error.error != QJsonParseError::NoError)
    {
        qCWarning(lcModPlatform) << "Error while parsing JSON response from "
                      "Modrinth::CurrentVersions at "
                   << parse_error.offset
                   << " reason: " << parse_error.errorString();
        qCWarning(lcModPlatform) << response;

        // The mods we couldn't get information about are marked as
        // failed when the task finishes, emitting failed() here would
        // be followed by emitSucceeded() then
        return;
    }

    auto entries_res = Json::requireObject(doc);
    if (!entries_res)
    {
        qCDebug(lcModPlatform) << entries_res.error();
        qCDebug(lcModPlatform) << doc;
        return;
    }
    const auto entries = std::move(entries_res).value();
    const auto hashes = m_mods.keys();
    for (const auto& hash : hashes)
    {
        auto* mod = m_mods.find(hash).value();
        auto entry_res = Json::requireObject(entries, hash);
        if (!entry_res)
        {
            qCDebug(lcModPlatform) << entry_res.error();
            qCDebug(lcModPlatform) << entries;

            finishResource(mod, false, hash);
            continue;
        }

        setStatus(tr("Parsing metadata from %1").arg(m_source.displayName()));
        qCDebug(lcModPlatform) << "Getting version for" << mod->name()
                               << "from" << m_source.displayName();

        auto version_res = Modrinth::loadIndexedPackVersion(entry_res.value());
        if (!version_res)
        {
            qCDebug(lcModPlatform) << version_res.error();
            qCDebug(lcModPlatform) << entries;

            finishResource(mod, false, hash);
            continue;
        }

        m_temp_versions.insert(hash, std::move(version_res).value());
    }
}

// Flame
NetJob::Ptr EnsureMetadataTask::flameVersionsTask()
{
    QList<uint> fingerprints;
    const auto hashes = m_mods.keys();
    for (const auto& murmur : hashes)
    {
        fingerprints.push_back(murmur.toUInt());
    }

    auto version_task = FlameAPI{}.matchFingerprints(fingerprints);

    connect(version_task.get(), &Task::succeeded, this,
            &EnsureMetadataTask::onFlameVersionsReceived);

    return version_task;
}

void EnsureMetadataTask::onFlameVersionsReceived()
{
    if (!m_current_task)
    {
        return;
    }
    const QByteArray& response = m_current_task->response();
    QJsonParseError parse_error{};
    const QJsonDocument doc = QJsonDocument::fromJson(response, &parse_error);
    if (parse_error.error != QJsonParseError::NoError)
    {
        qCWarning(lcModPlatform) << "Error while parsing JSON response from "
                      "Flame::MatchFingerprints at "
                   << parse_error.offset
                   << " reason: " << parse_error.errorString();
        qCWarning(lcModPlatform) << response;

        // The mods we couldn't get information about are marked as
        // failed when the task finishes, emitting failed() here would
        // be followed by emitSucceeded() then
        return;
    }

    auto doc_object_res = Json::requireObject(doc);
    if (!doc_object_res)
    {
        qCDebug(lcModPlatform) << doc_object_res.error();
        qCDebug(lcModPlatform) << doc;
        return;
    }
    auto data_object_res = Json::requireObject(doc_object_res.value(), "data");
    if (!data_object_res)
    {
        qCDebug(lcModPlatform) << data_object_res.error();
        qCDebug(lcModPlatform) << doc;
        return;
    }
    auto exact_matches_res =
        Json::requireArray(data_object_res.value(), "exactMatches");
    if (!exact_matches_res)
    {
        qCDebug(lcModPlatform) << exact_matches_res.error();
        qCDebug(lcModPlatform) << doc;
        return;
    }
    const auto exact_matches = std::move(exact_matches_res).value();

    if (exact_matches.isEmpty())
    {
        qCWarning(lcModPlatform) << "No matches found for fingerprint search!";

        return;
    }

    for (const auto match : exact_matches)
    {
        const auto match_object = Json::ensureObject(match, {});
        auto file_object = Json::ensureObject(match_object, "file", {});

        if (match_object.isEmpty() || file_object.isEmpty())
        {
            qCWarning(lcModPlatform) << "Fingerprint match is empty!";

            continue;
        }

        const auto fingerprint = QString::number(
            Json::ensureVariant(file_object, "fileFingerprint").toUInt());
        const auto mod_it = m_mods.constFind(fingerprint);
        if (mod_it == m_mods.cend())
        {
            qCWarning(lcModPlatform) << "Invalid fingerprint from the API response.";
            continue;
        }

        setStatus(tr("Parsing metadata from CurseForge"));

        auto version_res = FlameMod::loadIndexedPackVersion(file_object);
        if (!version_res)
        {
            qCDebug(lcModPlatform) << version_res.error();
            qCDebug(lcModPlatform) << doc;
            continue;
        }

        m_temp_versions.insert(fingerprint, std::move(version_res).value());
    }
}

NetJob::Ptr EnsureMetadataTask::projectsTask()
{
    m_addon_ids.clear();
    for (auto it = m_temp_versions.cbegin(); it != m_temp_versions.cend(); ++it)
    {
        if (!m_mods.contains(it.key()))
        {
            continue;
        }
        const auto addon_id = it.value().addonId.toString();
        if (!addon_id.isEmpty())
        {
            m_addon_ids.insert(addon_id, it.key());
        }
    }

    const auto unique_ids = m_addon_ids.uniqueKeys();
    if (unique_ids.isEmpty())
    {
        qCWarning(lcModPlatform) << "No addonId found!";
        return {};
    }

    NetJob::Ptr project_task;
    if (m_provider == ModPlatform::Provider::MODRINTH)
    {
        const ModrinthAPI api(m_source);
        project_task = unique_ids.size() == 1 ? api.getProject(unique_ids.first())
                                              : api.getProjects(unique_ids);
    }
    else
    {
        const FlameAPI api;
        project_task = unique_ids.size() == 1 ? api.getProject(unique_ids.first())
                                              : api.getProjects(unique_ids);
    }

    if (!project_task)
    {
        return {};
    }

    connect(project_task.get(), &NetJob::succeeded, this,
            &EnsureMetadataTask::onProjectsReceived);
    return project_task;
}

bool EnsureMetadataTask::applyResolvedPack(ModPlatform::IndexedPack& pack,
                                           const QStringList& hashes)
{
    const QPointer<EnsureMetadataTask> self(this);
    for (const auto& hash : hashes)
    {
        if (!self || !isRunning())
        {
            return false;
        }

        const auto mod_it = m_mods.constFind(hash);
        if (mod_it == m_mods.cend())
        {
            qCWarning(lcModPlatform)
                << "Invalid project id from the API response.";
            continue;
        }

        auto version_it = m_temp_versions.find(hash);
        if (version_it == m_temp_versions.end())
        {
            qCWarning(lcModPlatform) << "Missing version data for mod hash.";
            continue;
        }

        updateMetadata(pack, version_it.value(), mod_it.value(), hash);
        if (!self)
        {
            return false;
        }
    }
    return true;
}

void EnsureMetadataTask::onProjectsReceived()
{
    if (!m_current_task)
    {
        return;
    }
    const QByteArray& response = m_current_task->response();
    QJsonParseError parse_error{};
    const auto doc = QJsonDocument::fromJson(response, &parse_error);
    if (parse_error.error != QJsonParseError::NoError)
    {
        qCWarning(lcModPlatform)
            << "Error while parsing JSON response from projects task at"
            << parse_error.offset << "reason:" << parse_error.errorString();
        qCWarning(lcModPlatform) << response;
        return;
    }

    const bool single = m_addon_ids.uniqueKeys().size() == 1;
    QJsonArray entries;
    if (m_provider == ModPlatform::Provider::MODRINTH)
    {
        if (single)
        {
            entries = {doc.object()};
        }
        else
        {
            auto entries_res = Json::requireArray(doc);
            if (!entries_res)
            {
                qCDebug(lcModPlatform) << entries_res.error();
                qCDebug(lcModPlatform) << doc;
                return;
            }
            entries = std::move(entries_res).value();
        }
    }
    else
    {
        auto doc_obj = Json::requireObject(doc);
        if (!doc_obj)
        {
            qCDebug(lcModPlatform) << doc_obj.error();
            return;
        }
        if (single)
        {
            auto data_res = Json::requireObject(doc_obj.value(), "data");
            if (!data_res)
            {
                qCDebug(lcModPlatform) << data_res.error();
                return;
            }
            entries = {std::move(data_res).value()};
        }
        else
        {
            auto data_res = Json::requireArray(doc_obj.value(), "data");
            if (!data_res)
            {
                qCDebug(lcModPlatform) << data_res.error();
                return;
            }
            entries = std::move(data_res).value();
        }
    }

    const ModrinthAPI modrinth_api(m_source);
    const QString status_text =
        tr("Parsing metadata from %1")
            .arg(ModPlatform::ProviderCapabilities::readableName(m_provider));

    for (const auto entry : std::as_const(entries))
    {
        if (!isRunning())
        {
            return;
        }
        auto entry_obj = Json::requireObject(entry);
        if (!entry_obj)
        {
            qCDebug(lcModPlatform) << entry_obj.error();
            continue;
        }

        ModPlatform::IndexedPack pack;
        QString addon_id;
        Result<> pack_res;
        if (m_provider == ModPlatform::Provider::MODRINTH)
        {
            pack_res = Modrinth::loadIndexedPack(pack, entry_obj.value(),
                                                 m_resource_type, &modrinth_api);
            addon_id = pack.addonId.toString();
        }
        else
        {
            auto id_res = Json::requireInteger(entry_obj.value(), "id");
            if (!id_res)
            {
                qCDebug(lcModPlatform) << id_res.error();
                continue;
            }
            addon_id = QString::number(id_res.value());
            pack_res = FlameMod::loadIndexedPack(pack, entry_obj.value());
        }

        const auto hashes = m_addon_ids.values(addon_id);
        if (!pack_res)
        {
            qCDebug(lcModPlatform) << pack_res.error();
            if (m_provider == ModPlatform::Provider::FLAME)
            {
                const QPointer<EnsureMetadataTask> self(this);
                for (const auto& hash : hashes)
                {
                    if (!self || !isRunning())
                    {
                        return;
                    }
                    const auto mod_it = m_mods.constFind(hash);
                    if (mod_it != m_mods.cend())
                    {
                        finishResource(mod_it.value(), false, hash);
                    }
                }
            }
            continue;
        }

        if (hashes.isEmpty())
        {
            qCWarning(lcModPlatform)
                << "Invalid project id from the API response.";
            continue;
        }

        setStatus(status_text);
        if (!applyResolvedPack(pack, hashes))
        {
            return;
        }
    }
}

void EnsureMetadataTask::updateMetadata(ModPlatform::IndexedPack& pack,
                                        ModPlatform::IndexedVersion& version,
                                        Resource* resource, const QString& hash)
{
    // Prevent file name mismatch
    version.fileName =
        Resource::stripDisabledSuffix(resource->fileinfo().fileName());

    LocalModUpdateTask update_task(m_index_dir, pack, version);
    update_task.start();
    if (!update_task.wasSuccessful())
    {
        qCCritical(lcModPlatform)
            << "Failed to generate metadata at last step:"
            << update_task.failReason();
        finishResource(resource, false, hash);
        return;
    }

    const auto metadata_res = Metadata::get(m_index_dir, pack.slug);
    if (!metadata_res)
    {
        qCCritical(lcModPlatform)
            << "Failed to read generated metadata:" << metadata_res.error();
        finishResource(resource, false, hash);
        return;
    }

    resource->setMetadata(metadata_res.value());

    finishResource(resource, true, hash);
}

#include "moc_EnsureMetadataTask.cpp"
