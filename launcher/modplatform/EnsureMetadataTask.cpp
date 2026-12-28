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
    const QString hash = hash_task->computeHash();
    if (hash.isEmpty())
    {
        m_failed_initial_mods.append(resource);
    }
    else
    {
        m_mods.insert(hash, resource);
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
    emitFail(mod, u""_s, RemoveFromList::No);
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
    m_response.clear();

    emitAborted();
    return true;
}

void EnsureMetadataTask::executeTask()
{
    setStatus(tr("Checking mod metadata"));
    setProgress(0, 0);

    for (auto* mod : std::as_const(m_failed_initial_mods))
    {
        emitFail(mod, {}, RemoveFromList::No);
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
            emitFail(mod, it.key(), RemoveFromList::No);
            it = m_mods.erase(it);
            continue;
        }

        // They already have the right metadata :o
        if (mod->status() != ModStatus::NoMetadata && mod->metadata() &&
            mod->metadata()->provider == m_provider)
        {
            qCDebug(lcModPlatform) << "Mod" << mod->name() << "already has metadata!";
            emitReady(mod, it.key(), RemoveFromList::No);
            it = m_mods.erase(it);
            continue;
        }

        // Folders don't have metadata
        if (mod->type() == ResourceType::FOLDER)
        {
            emitReady(mod, it.key(), RemoveFromList::No);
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
        emitFail(it.value(), it.key(), RemoveFromList::No);
    }
    m_mods.clear();

    setProgress(1000, 1000);
    emitSucceeded();
}

void EnsureMetadataTask::onVersionTaskProgress(qint64 current, qint64 total)
{
    if (total <= 0)
    {
        setProgress(0, 0);
        return;
    }
    const qint64 clamped =
        current < 0 ? 0 : (current > total ? total : current);
    setProgress((clamped * 500) / total, 1000);
}

void EnsureMetadataTask::onProjectTaskProgress(qint64 current, qint64 total)
{
    if (total <= 0)
    {
        setProgress(500, 1000);
        return;
    }
    const qint64 clamped =
        current < 0 ? 0 : (current > total ? total : current);
    setProgress(500 + (clamped * 500) / total, 1000);
}

void EnsureMetadataTask::onVersionTaskFinished()
{
    setProgress(500, 1000);
    NetJob::Ptr project_task;

    switch (m_provider)
    {
        case (ModPlatform::Provider::MODRINTH):
            project_task = modrinthProjectsTask();
            break;
        case (ModPlatform::Provider::FLAME):
            project_task = flameProjectsTask();
            break;
    }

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

void EnsureMetadataTask::emitReady(Resource* resource, const QString& key,
                                   RemoveFromList remove)
{
    Q_ASSERT(resource != nullptr);

    qCDebug(lcModPlatform)
        << u"Generated metadata for %1"_s.arg(resource->name());
    Q_EMIT metadataReady(resource);

    if (remove == RemoveFromList::Yes && !key.isEmpty())
    {
        m_mods.remove(key);
    }
}

void EnsureMetadataTask::emitFail(Resource* resource, const QString& key,
                                  RemoveFromList remove)
{
    Q_ASSERT(resource != nullptr);

    qCDebug(lcModPlatform)
        << u"Failed to generate metadata for %1"_s.arg(resource->name());
    Q_EMIT metadataFailed(resource);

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

    auto version_task = ModrinthAPI(m_source).currentVersions(
        m_mods.keys(), hash_type, &m_response);

    connect(version_task.get(), &NetJob::succeeded, this,
            &EnsureMetadataTask::onModrinthVersionsReceived);

    return version_task;
}

void EnsureMetadataTask::onModrinthVersionsReceived()
{
    QJsonParseError parse_error{};
    const QJsonDocument doc = QJsonDocument::fromJson(m_response, &parse_error);
    if (parse_error.error != QJsonParseError::NoError)
    {
        qCWarning(lcModPlatform) << "Error while parsing JSON response from "
                      "Modrinth::CurrentVersions at "
                   << parse_error.offset
                   << " reason: " << parse_error.errorString();
        qCWarning(lcModPlatform) << m_response;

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

            emitFail(mod, hash);
            continue;
        }

        setStatus(tr("Parsing metadata from Modrinth"));
        qCDebug(lcModPlatform) << "Getting version for" << mod->name()
                 << "from Modrinth";

        auto version_res = Modrinth::loadIndexedPackVersion(entry_res.value());
        if (!version_res)
        {
            qCDebug(lcModPlatform) << version_res.error();
            qCDebug(lcModPlatform) << entries;

            emitFail(mod, hash);
            continue;
        }

        m_temp_versions.insert(hash, std::move(version_res).value());
    }
}

NetJob::Ptr EnsureMetadataTask::modrinthProjectsTask()
{
    m_addon_ids.clear();
    for (auto it = m_temp_versions.cbegin(); it != m_temp_versions.cend(); ++it)
    {
        const auto addon_id = it.value().addonId.toString();
        if (!addon_id.isEmpty())
        {
            m_addon_ids.insert(addon_id, it.key());
        }
    }

    const auto unique_ids = m_addon_ids.uniqueKeys();
    NetJob::Ptr project_task;

    if (unique_ids.isEmpty())
    {
        qCWarning(lcModPlatform) << "No addonId found!";
    }
    else if (unique_ids.size() == 1)
    {
        project_task =
            ModrinthAPI(m_source).getProject(unique_ids.first(), &m_response);
    }
    else
    {
        project_task =
            ModrinthAPI(m_source).getProjects(unique_ids, &m_response);
    }

    // Prevents unfortunate timings when aborting the task
    if (!project_task)
    {
        return {};
    }

    connect(project_task.get(), &NetJob::succeeded, this,
            &EnsureMetadataTask::onModrinthProjectsReceived);

    return project_task;
}

void EnsureMetadataTask::onModrinthProjectsReceived()
{
    QJsonParseError parse_error{};
    const auto doc = QJsonDocument::fromJson(m_response, &parse_error);
    if (parse_error.error != QJsonParseError::NoError)
    {
        qCWarning(lcModPlatform) << "Error while parsing JSON response from Modrinth "
                      "projects task at "
                   << parse_error.offset
                   << " reason: " << parse_error.errorString();
        qCWarning(lcModPlatform) << m_response;
        return;
    }

    QJsonArray entries;
    if (m_addon_ids.uniqueKeys().size() == 1)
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

    for (const auto entry : std::as_const(entries))
    {
        if (!isRunning())
        {
            return;
        }
        // A malformed project shouldn't stop the remaining projects from
        // getting their metadata
        auto entry_object_res = Json::requireObject(entry);
        if (!entry_object_res)
        {
            qCDebug(lcModPlatform) << entry_object_res.error();
            qCDebug(lcModPlatform) << entry;
            continue;
        }
        ModPlatform::IndexedPack pack;
        const ModrinthAPI api(m_source);
        auto pack_res = Modrinth::loadIndexedPack(
            pack, entry_object_res.value(), m_resource_type, &api);
        if (!pack_res)
        {
            qCDebug(lcModPlatform) << pack_res.error();
            qCDebug(lcModPlatform) << entry;
            continue;
        }

        const auto hashes = m_addon_ids.values(pack.addonId.toString());
        if (hashes.isEmpty())
        {
            qCWarning(lcModPlatform) << "Invalid project id from the API response.";
            continue;
        }

        const QPointer<EnsureMetadataTask> self(this);
        for (const auto& hash : hashes)
        {
            if (!self || !isRunning())
            {
                return;
            }

            const auto mod_it = m_mods.constFind(hash);
            if (mod_it == m_mods.cend())
            {
                qCWarning(lcModPlatform) << "Invalid project id from the API response.";
                continue;
            }

            auto version_it = m_temp_versions.find(hash);
            if (version_it == m_temp_versions.end())
            {
                qCWarning(lcModPlatform) << "Missing version data for mod hash.";
                continue;
            }

            auto* mod = mod_it.value();

            setStatus(tr("Parsing metadata from Modrinth"));

            updateMetadata(pack, version_it.value(), mod, hash);
            if (!self)
            {
                return;
            }
        }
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

    auto version_task = FlameAPI{}.matchFingerprints(fingerprints, &m_response);

    connect(version_task.get(), &Task::succeeded, this,
            &EnsureMetadataTask::onFlameVersionsReceived);

    return version_task;
}

void EnsureMetadataTask::onFlameVersionsReceived()
{
    QJsonParseError parse_error{};
    const QJsonDocument doc = QJsonDocument::fromJson(m_response, &parse_error);
    if (parse_error.error != QJsonParseError::NoError)
    {
        qCWarning(lcModPlatform) << "Error while parsing JSON response from "
                      "Flame::MatchFingerprints at "
                   << parse_error.offset
                   << " reason: " << parse_error.errorString();
        qCWarning(lcModPlatform) << m_response;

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
            return;
        }

        m_temp_versions.insert(fingerprint, std::move(version_res).value());
    }
}

NetJob::Ptr EnsureMetadataTask::flameProjectsTask()
{
    m_addon_ids.clear();
    const auto hashes = m_mods.keys();
    for (const auto& hash : hashes)
    {
        const auto version_it = m_temp_versions.constFind(hash);
        if (version_it == m_temp_versions.cend())
        {
            continue;
        }

        const auto addon_id = version_it.value().addonId.toString();
        if (!addon_id.isEmpty())
        {
            m_addon_ids.insert(addon_id, hash);
        }
    }

    const auto unique_ids = m_addon_ids.uniqueKeys();
    NetJob::Ptr project_task;

    const FlameAPI flame_api;
    if (unique_ids.isEmpty())
    {
        qCWarning(lcModPlatform) << "No addonId found!";
    }
    else if (unique_ids.size() == 1)
    {
        project_task = flame_api.getProject(unique_ids.first(), &m_response);
    }
    else
    {
        project_task = flame_api.getProjects(unique_ids, &m_response);
    }

    // Prevents unfortunate timings when aborting the task
    if (!project_task)
    {
        return {};
    }

    connect(project_task.get(), &NetJob::succeeded, this,
            &EnsureMetadataTask::onFlameProjectsReceived);

    return project_task;
}

void EnsureMetadataTask::onFlameProjectsReceived()
{
    QJsonParseError parse_error{};
    const auto doc = QJsonDocument::fromJson(m_response, &parse_error);
    if (parse_error.error != QJsonParseError::NoError)
    {
        qCWarning(lcModPlatform) << "Error while parsing JSON response from CurseForge "
                      "projects task at "
                   << parse_error.offset
                   << " reason: " << parse_error.errorString();
        qCWarning(lcModPlatform) << m_response;
        return;
    }

    auto doc_object_res = Json::requireObject(doc);
    if (!doc_object_res)
    {
        qCDebug(lcModPlatform) << doc_object_res.error();
        qCDebug(lcModPlatform) << doc;
        return;
    }

    QJsonArray entries;
    if (m_addon_ids.uniqueKeys().size() == 1)
    {
        auto data_res = Json::requireObject(doc_object_res.value(), "data");
        if (!data_res)
        {
            qCDebug(lcModPlatform) << data_res.error();
            qCDebug(lcModPlatform) << doc;
            return;
        }
        entries = {std::move(data_res).value()};
    }
    else
    {
        auto data_res = Json::requireArray(doc_object_res.value(), "data");
        if (!data_res)
        {
            qCDebug(lcModPlatform) << data_res.error();
            qCDebug(lcModPlatform) << doc;
            return;
        }
        entries = std::move(data_res).value();
    }

    for (const auto entry : std::as_const(entries))
    {
        if (!isRunning())
        {
            return;
        }
        auto entry_object_res = Json::requireObject(entry);
        if (!entry_object_res)
        {
            qCDebug(lcModPlatform) << entry_object_res.error();
            qCDebug(lcModPlatform) << doc;
            continue;
        }
        auto entry_object = std::move(entry_object_res).value();

        auto id_res = Json::requireInteger(entry_object, "id");
        if (!id_res)
        {
            qCDebug(lcModPlatform) << id_res.error();
            qCDebug(lcModPlatform) << doc;
            continue;
        }
        const auto id = QString::number(id_res.value());
        const auto hashes = m_addon_ids.values(id);
        if (hashes.isEmpty())
        {
            qCWarning(lcModPlatform)
                << "Invalid project id from the API response.";
            continue;
        }

        setStatus(tr("Parsing metadata from CurseForge"));

        ModPlatform::IndexedPack pack;
        auto pack_res = FlameMod::loadIndexedPack(pack, entry_object);
        if (!pack_res)
        {
            qCDebug(lcModPlatform) << pack_res.error();
            qCDebug(lcModPlatform) << entries;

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
                    emitFail(mod_it.value(), hash);
                }
            }
            continue;
        }

        const QPointer<EnsureMetadataTask> self(this);
        for (const auto& hash : hashes)
        {
            if (!self || !isRunning())
            {
                return;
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
                qCWarning(lcModPlatform)
                    << "Missing version data for mod hash.";
                continue;
            }

            updateMetadata(pack, version_it.value(), mod_it.value(), hash);
            if (!self)
            {
                return;
            }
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

    const auto metadata = Metadata::get(m_index_dir, pack.slug);
    if (!metadata.isValid())
    {
        qCCritical(lcModPlatform) << "Failed to generate metadata at last step!";
        emitFail(resource, hash);
        return;
    }

    resource->setMetadata(metadata);

    emitReady(resource, hash);
}

#include "moc_EnsureMetadataTask.cpp"
