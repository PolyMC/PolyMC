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
#include "minecraft/mod/Mod.h"
#include "minecraft/mod/tasks/LocalModUpdateTask.h"

#include "modplatform/flame/FlameAPI.h"
#include "modplatform/flame/FlameModIndex.h"
#include "modplatform/modrinth/ModrinthAPI.h"
#include "modplatform/modrinth/ModrinthPackIndex.h"

#include "net/NetJob.h"

using namespace Qt::StringLiterals;

static ModPlatform::ProviderCapabilities MetadataProviderCaps;

static FlameAPI flame_api;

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

EnsureMetadataTask::EnsureMetadataTask(Mod* mod, QDir dir,
                                       ModPlatform::Provider prov,
                                       Modrinth::Source source)
    : Task(nullptr),
      m_index_dir(dir),
      m_provider(prov),
      m_source(std::move(source)),
      m_hashing_task(nullptr)
{
    auto hash_task = createNewHash(mod);
    if (!hash_task)
    {
        return;
    }
    auto hash = hash_task->computeHash();
    if (hash.isEmpty())
    {
        m_failed_initial_mods.append(mod);
    }
    else
    {
        m_mods.insert(hash, mod);
    }
}

EnsureMetadataTask::EnsureMetadataTask(QList<Mod*>& mods, QDir dir,
                                       ModPlatform::Provider prov,
                                       Modrinth::Source source)
    : Task(nullptr),
      m_index_dir(dir),
      m_provider(prov),
      m_source(std::move(source))
{
    m_hashing_task.reset(new HashingTask(nullptr, u"MakeHashesTask"_s, 10));
    m_hashing_task->setStatusSubject(tr("Hashing"), tr("mod"), tr("mods"));
    for (auto* mod : mods)
    {
        auto hash_task = createNewHash(mod);
        if (!hash_task)
        {
            continue;
        }
        m_hash_mods.insert(hash_task.get(), mod);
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
    auto* sender_obj = sender();
    auto it = m_hash_mods.find(sender_obj);
    if (it == m_hash_mods.end())
    {
        return;
    }
    auto* mod = it.value();
    m_hash_mods.erase(it);
    auto* hasher = static_cast<Hashing::Hasher*>(sender_obj);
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

Hashing::Hasher::Ptr EnsureMetadataTask::createNewHash(Mod* mod)
{
    if (!mod || !mod->valid() || mod->type() == ResourceType::FOLDER)
    {
        return nullptr;
    }

    return Hashing::createHasher(mod->fileinfo().absoluteFilePath(),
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
        if (!mod->valid())
        {
            qCDebug(lcModPlatform) << "Mod" << mod->name() << "is invalid!";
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

    setStatus(tr("Requesting metadata from %1")
                  .arg(MetadataProviderCaps.readableName(m_provider)));

    m_current_task = std::move(version_task);
    m_current_task->start();
}

void EnsureMetadataTask::invalidateLeftover()
{
    for (auto mod = m_mods.constBegin(); mod != m_mods.constEnd(); mod++)
    {
        emitFail(mod.value(), mod.key(), RemoveFromList::No);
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

void EnsureMetadataTask::emitReady(Mod* m, QString key, RemoveFromList remove)
{
    Q_ASSERT(m != nullptr);

    qCDebug(lcModPlatform) << u"Generated metadata for %1"_s.arg(m->name());
    Q_EMIT metadataReady(m);

    if (remove == RemoveFromList::Yes && !key.isEmpty())
    {
        m_mods.remove(key);
    }
}

void EnsureMetadataTask::emitFail(Mod* m, QString key, RemoveFromList remove)
{
    Q_ASSERT(m != nullptr);

    qCDebug(lcModPlatform) << u"Failed to generate metadata for %1"_s.arg(m->name());
    Q_EMIT metadataFailed(m);

    if (remove == RemoveFromList::Yes && !key.isEmpty())
    {
        m_mods.remove(key);
    }
}

// Modrinth

NetJob::Ptr EnsureMetadataTask::modrinthVersionsTask()
{
    auto hash_type =
        MetadataProviderCaps.hashType(ModPlatform::Provider::MODRINTH).first();

    auto ver_task = ModrinthAPI(m_source).currentVersions(
        m_mods.keys(), hash_type, &m_response);

    connect(ver_task.get(), &NetJob::succeeded, this,
            &EnsureMetadataTask::onModrinthVersionsReceived);

    return ver_task;
}

void EnsureMetadataTask::onModrinthVersionsReceived()
{
    QJsonParseError parse_error{};
    QJsonDocument doc = QJsonDocument::fromJson(m_response, &parse_error);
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

    try
    {
        auto entries = Json::requireObject(doc);
        for (auto& hash : m_mods.keys())
        {
            auto mod = m_mods.find(hash).value();
            try
            {
                auto entry = Json::requireObject(entries, hash);

                setStatus(tr("Parsing metadata from Modrinth"));
                qCDebug(lcModPlatform) << "Getting version for" << mod->name()
                         << "from Modrinth";

                m_temp_versions.insert(hash,
                                       Modrinth::loadIndexedPackVersion(entry));
            }
            catch (Json::JsonException& e)
            {
                qCDebug(lcModPlatform) << e.cause();
                qCDebug(lcModPlatform) << entries;

                emitFail(mod, hash);
            }
        }
    }
    catch (Json::JsonException& e)
    {
        qCDebug(lcModPlatform) << e.cause();
        qCDebug(lcModPlatform) << doc;
    }
}

NetJob::Ptr EnsureMetadataTask::modrinthProjectsTask()
{
    m_addon_ids.clear();
    for (auto it = m_temp_versions.cbegin(); it != m_temp_versions.cend(); ++it)
    {
        auto id_str = it.value().addonId.toString();
        if (!id_str.isEmpty())
        {
            m_addon_ids.insert(id_str, it.key());
        }
    }

    auto unique_ids = m_addon_ids.uniqueKeys();
    NetJob::Ptr proj_task;

    if (unique_ids.isEmpty())
    {
        qCWarning(lcModPlatform) << "No addonId found!";
    }
    else if (unique_ids.size() == 1)
    {
        proj_task =
            ModrinthAPI(m_source).getProject(unique_ids.first(), &m_response);
    }
    else
    {
        proj_task = ModrinthAPI(m_source).getProjects(unique_ids, &m_response);
    }

    // Prevents unfortunate timings when aborting the task
    if (!proj_task)
    {
        return {};
    }

    connect(proj_task.get(), &NetJob::succeeded, this,
            &EnsureMetadataTask::onModrinthProjectsReceived);

    return proj_task;
}

void EnsureMetadataTask::onModrinthProjectsReceived()
{
    QJsonParseError parse_error{};
    auto doc = QJsonDocument::fromJson(m_response, &parse_error);
    if (parse_error.error != QJsonParseError::NoError)
    {
        qCWarning(lcModPlatform) << "Error while parsing JSON response from Modrinth "
                      "projects task at "
                   << parse_error.offset
                   << " reason: " << parse_error.errorString();
        qCWarning(lcModPlatform) << m_response;
        return;
    }

    try
    {
        QJsonArray entries;
        if (m_addon_ids.uniqueKeys().size() == 1)
        {
            entries = {doc.object()};
        }
        else
        {
            entries = Json::requireArray(doc);
        }

        for (auto entry : std::as_const(entries))
        {
            if (!isRunning())
            {
                return;
            }
            // A malformed project shouldn't stop the remaining projects from
            // getting their metadata
            ModPlatform::IndexedPack pack;
            try
            {
                auto entry_obj = Json::requireObject(entry);
                ModrinthAPI api(m_source);
                Modrinth::loadIndexedPack(pack, entry_obj, ModAPI::Mod, &api);
            }
            catch (Json::JsonException& e)
            {
                qCDebug(lcModPlatform) << e.cause();
                qCDebug(lcModPlatform) << entry;
                continue;
            }

            const auto hashes = m_addon_ids.values(pack.addonId.toString());
            if (hashes.isEmpty())
            {
                qCWarning(lcModPlatform) << "Invalid project id from the API response.";
                continue;
            }

            QPointer<EnsureMetadataTask> self(this);
            for (const auto& hash : hashes)
            {
                if (!self || !isRunning())
                {
                    return;
                }

                auto mod_iter = m_mods.find(hash);
                if (mod_iter == m_mods.end())
                {
                    qCWarning(lcModPlatform) << "Invalid project id from the API response.";
                    continue;
                }

                auto ver_iter = m_temp_versions.find(hash);
                if (ver_iter == m_temp_versions.end())
                {
                    qCWarning(lcModPlatform) << "Missing version data for mod hash.";
                    continue;
                }

                auto* mod = mod_iter.value();

                try
                {
                    setStatus(tr("Parsing metadata from Modrinth"));

                    updateMetadata(pack, ver_iter.value(), mod, hash);
                    if (!self)
                    {
                        return;
                    }
                }
                catch (Json::JsonException& e)
                {
                    qCDebug(lcModPlatform) << e.cause();
                    qCDebug(lcModPlatform) << entries;

                    emitFail(mod, hash);
                }
            }
        }
    }
    catch (Json::JsonException& e)
    {
        qCDebug(lcModPlatform) << e.cause();
        qCDebug(lcModPlatform) << doc;
    }
}

// Flame
NetJob::Ptr EnsureMetadataTask::flameVersionsTask()
{
    QList<uint> fingerprints;
    for (auto& murmur : m_mods.keys())
    {
        fingerprints.push_back(murmur.toUInt());
    }

    auto ver_task = flame_api.matchFingerprints(fingerprints, &m_response);

    connect(ver_task.get(), &Task::succeeded, this,
            &EnsureMetadataTask::onFlameVersionsReceived);

    return ver_task;
}

void EnsureMetadataTask::onFlameVersionsReceived()
{
    QJsonParseError parse_error{};
    QJsonDocument doc = QJsonDocument::fromJson(m_response, &parse_error);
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

    try
    {
        auto doc_obj = Json::requireObject(doc);
        auto data_obj = Json::requireObject(doc_obj, "data");
        auto data_arr = Json::requireArray(data_obj, "exactMatches");

        if (data_arr.isEmpty())
        {
            qCWarning(lcModPlatform) << "No matches found for fingerprint search!";

            return;
        }

        for (auto match : std::as_const(data_arr))
        {
            auto match_obj = Json::ensureObject(match, {});
            auto file_obj = Json::ensureObject(match_obj, "file", {});

            if (match_obj.isEmpty() || file_obj.isEmpty())
            {
                qCWarning(lcModPlatform) << "Fingerprint match is empty!";

                continue;
            }

            auto fingerprint = QString::number(
                Json::ensureVariant(file_obj, "fileFingerprint").toUInt());
            auto mod = m_mods.find(fingerprint);
            if (mod == m_mods.end())
            {
                qCWarning(lcModPlatform) << "Invalid fingerprint from the API response.";
                continue;
            }

            setStatus(tr("Parsing metadata from CurseForge"));

            m_temp_versions.insert(fingerprint,
                                   FlameMod::loadIndexedPackVersion(file_obj));
        }
    }
    catch (Json::JsonException& e)
    {
        qCDebug(lcModPlatform) << e.cause();
        qCDebug(lcModPlatform) << doc;
    }
}

NetJob::Ptr EnsureMetadataTask::flameProjectsTask()
{
    m_addon_ids.clear();
    for (auto const& hash : m_mods.keys())
    {
        if (m_temp_versions.contains(hash))
        {
            auto const& dataObj = m_temp_versions.find(hash);
            auto const& data = dataObj.value();

            auto id_str = data.addonId.toString();
            if (!id_str.isEmpty())
            {
                m_addon_ids.insert(data.addonId.toString(), hash);
            }
        }
    }

    auto unique_ids = m_addon_ids.uniqueKeys();
    NetJob::Ptr proj_task;

    if (unique_ids.isEmpty())
    {
        qCWarning(lcModPlatform) << "No addonId found!";
    }
    else if (unique_ids.size() == 1)
    {
        proj_task = flame_api.getProject(unique_ids.first(), &m_response);
    }
    else
    {
        proj_task = flame_api.getProjects(unique_ids, &m_response);
    }

    // Prevents unfortunate timings when aborting the task
    if (!proj_task)
    {
        return {};
    }

    connect(proj_task.get(), &NetJob::succeeded, this,
            &EnsureMetadataTask::onFlameProjectsReceived);

    return proj_task;
}

void EnsureMetadataTask::onFlameProjectsReceived()
{
    QJsonParseError parse_error{};
    auto doc = QJsonDocument::fromJson(m_response, &parse_error);
    if (parse_error.error != QJsonParseError::NoError)
    {
        qCWarning(lcModPlatform) << "Error while parsing JSON response from CurseForge "
                      "projects task at "
                   << parse_error.offset
                   << " reason: " << parse_error.errorString();
        qCWarning(lcModPlatform) << m_response;
        return;
    }

    try
    {
        QJsonArray entries;
        if (m_addon_ids.uniqueKeys().size() == 1)
        {
            entries = {Json::requireObject(Json::requireObject(doc), "data")};
        }
        else
        {
            entries = Json::requireArray(Json::requireObject(doc), "data");
        }

        for (auto entry : std::as_const(entries))
        {
            if (!isRunning())
            {
                return;
            }
            auto entry_obj = Json::requireObject(entry);

            auto id = QString::number(Json::requireInteger(entry_obj, "id"));
            const auto hashes = m_addon_ids.values(id);
            if (hashes.isEmpty())
            {
                qCWarning(lcModPlatform) << "Invalid project id from the API response.";
                continue;
            }

            QPointer<EnsureMetadataTask> self(this);
            for (const auto& hash : hashes)
            {
                if (!self || !isRunning())
                {
                    return;
                }

                auto mod_iter = m_mods.find(hash);
                if (mod_iter == m_mods.end())
                {
                    qCWarning(lcModPlatform) << "Invalid project id from the API response.";
                    continue;
                }

                auto ver_iter = m_temp_versions.find(hash);
                if (ver_iter == m_temp_versions.end())
                {
                    qCWarning(lcModPlatform) << "Missing version data for mod hash.";
                    continue;
                }

                auto* mod = mod_iter.value();

                try
                {
                    setStatus(tr("Parsing metadata from CurseForge"));

                    ModPlatform::IndexedPack pack;
                    FlameMod::loadIndexedPack(pack, entry_obj);

                    updateMetadata(pack, ver_iter.value(), mod, hash);
                    if (!self)
                    {
                        return;
                    }
                }
                catch (Json::JsonException& e)
                {
                    qCDebug(lcModPlatform) << e.cause();
                    qCDebug(lcModPlatform) << entries;

                    emitFail(mod, hash);
                }
            }
        }
    }
    catch (Json::JsonException& e)
    {
        qCDebug(lcModPlatform) << e.cause();
        qCDebug(lcModPlatform) << doc;
    }
}

void EnsureMetadataTask::updateMetadata(ModPlatform::IndexedPack& pack,
                                        ModPlatform::IndexedVersion& ver,
                                        Mod* mod, const QString& hash)
{
    // Prevent file name mismatch
    ver.fileName = mod->fileinfo().fileName();
    if (ver.fileName.endsWith(u".disabled"_s))
    {
        ver.fileName.chop(9);
    }

    LocalModUpdateTask update_metadata(m_index_dir, pack, ver);
    update_metadata.start();

    auto metadata = Metadata::get(m_index_dir, pack.slug);
    if (!metadata.isValid())
    {
        qCCritical(lcModPlatform) << "Failed to generate metadata at last step!";
        emitFail(mod, hash);
        return;
    }

    mod->setMetadata(metadata);

    emitReady(mod, hash);
}

#include "moc_EnsureMetadataTask.cpp"
