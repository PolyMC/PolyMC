#include "EnsureMetadataTask.h"

#include <QDebug>
#include <QEventLoop>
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
    m_hashing_task.reset(new HashingTask(nullptr, "MakeHashesTask", 10));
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
        m_hashing_task->addTask(hash_task);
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
    emitFail(mod, "", RemoveFromList::No);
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

QString EnsureMetadataTask::getExistingHash(Mod* mod)
{
    // Check for already computed hashes
    // (linear on the number of mods vs. linear on the size of the mod's JAR)
    auto it = m_mods.keyValueBegin();
    while (it != m_mods.keyValueEnd())
    {
        if ((*it).second == mod)
        {
            break;
        }
        it++;
    }

    // We already have the hash computed
    if (it != m_mods.keyValueEnd())
    {
        return (*it).first;
    }

    // No existing hash
    return {};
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
    setStatus(tr("Checking if mods have metadata..."));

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
            qDebug() << "Mod" << mod->name() << "is invalid!";
            emitFail(mod, it.key(), RemoveFromList::No);
            it = m_mods.erase(it);
            continue;
        }

        // They already have the right metadata :o
        if (mod->status() != ModStatus::NoMetadata && mod->metadata() &&
            mod->metadata()->provider == m_provider)
        {
            qDebug() << "Mod" << mod->name() << "already has metadata!";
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

    if (m_mods.size() > 1)
    {
        setStatus(tr("Requesting metadata information from %1...")
                      .arg(MetadataProviderCaps.readableName(m_provider)));
    }
    else if (!m_mods.empty())
    {
        setStatus(tr("Requesting metadata information from %1 for '%2'...")
                      .arg(MetadataProviderCaps.readableName(m_provider),
                           m_mods.begin().value()->name()));
    }

    m_current_task = version_task;
    m_current_task->start();
}

void EnsureMetadataTask::invalidateLeftover()
{
    for (auto mod = m_mods.constBegin(); mod != m_mods.constEnd(); mod++)
    {
        emitFail(mod.value(), mod.key(), RemoveFromList::No);
    }
    m_mods.clear();

    emitSucceeded();
}

void EnsureMetadataTask::onVersionTaskFinished()
{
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

    m_current_task = project_task;
    m_current_task->start();
}

void EnsureMetadataTask::onProjectTaskFinished()
{
    m_current_task.reset();
    invalidateLeftover();
}

void EnsureMetadataTask::emitReady(Mod* m, QString key, RemoveFromList remove)
{
    if (!m)
    {
        qCritical() << "Tried to mark a null mod as ready.";
        if (!key.isEmpty())
        {
            m_mods.remove(key);
        }

        return;
    }

    qDebug() << QString("Generated metadata for %1").arg(m->name());
    emit metadataReady(m);

    if (remove == RemoveFromList::Yes)
    {
        if (key.isEmpty())
        {
            key = getExistingHash(m);
        }
        m_mods.remove(key);
    }
}

void EnsureMetadataTask::emitFail(Mod* m, QString key, RemoveFromList remove)
{
    if (!m)
    {
        qCritical() << "Tried to mark a null mod as failed.";
        if (!key.isEmpty())
        {
            m_mods.remove(key);
        }

        return;
    }

    qDebug() << QString("Failed to generate metadata for %1").arg(m->name());
    emit metadataFailed(m);

    if (remove == RemoveFromList::Yes)
    {
        if (key.isEmpty())
        {
            key = getExistingHash(m);
        }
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

    // Prevents unfortunate timings when aborting the task
    if (!ver_task)
    {
        return {};
    }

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
        qWarning() << "Error while parsing JSON response from "
                      "Modrinth::CurrentVersions at "
                   << parse_error.offset
                   << " reason: " << parse_error.errorString();
        qWarning() << m_response;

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

                setStatus(tr("Parsing API response from Modrinth for '%1'...")
                              .arg(mod->name()));
                qDebug() << "Getting version for" << mod->name()
                         << "from Modrinth";

                m_temp_versions.insert(hash,
                                       Modrinth::loadIndexedPackVersion(entry));
            }
            catch (Json::JsonException& e)
            {
                qDebug() << e.cause();
                qDebug() << entries;

                emitFail(mod);
            }
        }
    }
    catch (Json::JsonException& e)
    {
        qDebug() << e.cause();
        qDebug() << doc;
    }
}

NetJob::Ptr EnsureMetadataTask::modrinthProjectsTask()
{
    m_addon_ids.clear();
    for (auto const& data : std::as_const(m_temp_versions))
    {
        m_addon_ids.insert(data.addonId.toString(), data.hash);
    }

    NetJob::Ptr proj_task;

    if (m_addon_ids.isEmpty())
    {
        qWarning() << "No addonId found!";
    }
    else if (m_addon_ids.size() == 1)
    {
        proj_task = ModrinthAPI(m_source).getProject(*m_addon_ids.keyBegin(),
                                                     &m_response);
    }
    else
    {
        proj_task =
            ModrinthAPI(m_source).getProjects(m_addon_ids.keys(), &m_response);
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
        qWarning() << "Error while parsing JSON response from Modrinth "
                      "projects task at "
                   << parse_error.offset
                   << " reason: " << parse_error.errorString();
        qWarning() << m_response;
        return;
    }

    try
    {
        QJsonArray entries;
        if (m_addon_ids.size() == 1)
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
                qDebug() << e.cause();
                qDebug() << entry;
                continue;
            }

            auto hash_iter = m_addon_ids.constFind(pack.addonId.toString());
            if (hash_iter == m_addon_ids.constEnd())
            {
                qWarning() << "Invalid project id from the API response.";
                continue;
            }
            auto hash = hash_iter.value();

            auto mod_iter = m_mods.find(hash);
            if (mod_iter == m_mods.end())
            {
                qWarning() << "Invalid project id from the API response.";
                continue;
            }

            auto* mod = mod_iter.value();

            QPointer<EnsureMetadataTask> self(this);
            try
            {
                setStatus(tr("Parsing API response from Modrinth for '%1'...")
                              .arg(mod->name()));

                modrinthCallback(pack, m_temp_versions.find(hash).value(), mod);
                if (!self)
                {
                    return;
                }
            }
            catch (Json::JsonException& e)
            {
                qDebug() << e.cause();
                qDebug() << entries;

                emitFail(mod);
            }
        }
    }
    catch (Json::JsonException& e)
    {
        qDebug() << e.cause();
        qDebug() << doc;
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
        qWarning() << "Error while parsing JSON response from "
                      "Modrinth::CurrentVersions at "
                   << parse_error.offset
                   << " reason: " << parse_error.errorString();
        qWarning() << m_response;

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
            qWarning() << "No matches found for fingerprint search!";

            return;
        }

        for (auto match : std::as_const(data_arr))
        {
            auto match_obj = Json::ensureObject(match, {});
            auto file_obj = Json::ensureObject(match_obj, "file", {});

            if (match_obj.isEmpty() || file_obj.isEmpty())
            {
                qWarning() << "Fingerprint match is empty!";

                continue;
            }

            auto fingerprint = QString::number(
                Json::ensureVariant(file_obj, "fileFingerprint").toUInt());
            auto mod = m_mods.find(fingerprint);
            if (mod == m_mods.end())
            {
                qWarning() << "Invalid fingerprint from the API response.";
                continue;
            }

            setStatus(tr("Parsing API response from CurseForge for '%1'...")
                          .arg((*mod)->name()));

            m_temp_versions.insert(fingerprint,
                                   FlameMod::loadIndexedPackVersion(file_obj));
        }
    }
    catch (Json::JsonException& e)
    {
        qDebug() << e.cause();
        qDebug() << doc;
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

    NetJob::Ptr proj_task;

    if (m_addon_ids.isEmpty())
    {
        qWarning() << "No addonId found!";
    }
    else if (m_addon_ids.size() == 1)
    {
        proj_task = flame_api.getProject(*m_addon_ids.keyBegin(), &m_response);
    }
    else
    {
        proj_task = flame_api.getProjects(m_addon_ids.keys(), &m_response);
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
        qWarning() << "Error while parsing JSON response from Modrinth "
                      "projects task at "
                   << parse_error.offset
                   << " reason: " << parse_error.errorString();
        qWarning() << m_response;
        return;
    }

    try
    {
        QJsonArray entries;
        if (m_addon_ids.size() == 1)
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
            auto hash_iter = m_addon_ids.constFind(id);
            if (hash_iter == m_addon_ids.constEnd())
            {
                qWarning() << "Invalid project id from the API response.";
                continue;
            }
            auto hash = hash_iter.value();

            auto mod_iter = m_mods.find(hash);
            if (mod_iter == m_mods.end())
            {
                qWarning() << "Invalid project id from the API response.";
                continue;
            }
            auto mod = mod_iter.value();

            QPointer<EnsureMetadataTask> self(this);
            try
            {
                setStatus(tr("Parsing API response from CurseForge for "
                             "'%1'...")
                              .arg(mod->name()));

                ModPlatform::IndexedPack pack;
                FlameMod::loadIndexedPack(pack, entry_obj);

                flameCallback(pack, m_temp_versions.find(hash).value(), mod);
                if (!self)
                {
                    return;
                }
            }
            catch (Json::JsonException& e)
            {
                qDebug() << e.cause();
                qDebug() << entries;

                emitFail(mod);
            }
        }
    }
    catch (Json::JsonException& e)
    {
        qDebug() << e.cause();
        qDebug() << doc;
    }
}

void EnsureMetadataTask::modrinthCallback(ModPlatform::IndexedPack& pack,
                                          ModPlatform::IndexedVersion& ver,
                                          Mod* mod)
{
    // Prevent file name mismatch
    ver.fileName = mod->fileinfo().fileName();
    if (ver.fileName.endsWith(".disabled"))
    {
        ver.fileName.chop(9);
    }

    QPointer<EnsureMetadataTask> self(this);
    QPointer<Mod> mod_guard(mod);
    QDir tmp_index_dir(m_index_dir);

    {
        LocalModUpdateTask update_metadata(m_index_dir, pack, ver);
        QEventLoop loop;

        QObject::connect(&update_metadata, &Task::finished, &loop,
                         &QEventLoop::quit);

        update_metadata.start();

        if (!update_metadata.isFinished())
        {
            loop.exec();
        }
    }

    if (!self || !mod_guard)
    {
        return;
    }

    auto metadata = Metadata::get(tmp_index_dir, pack.slug);
    if (!metadata.isValid())
    {
        qCritical() << "Failed to generate metadata at last step!";
        emitFail(mod);
        return;
    }

    mod->setMetadata(metadata);

    emitReady(mod);
}

void EnsureMetadataTask::flameCallback(ModPlatform::IndexedPack& pack,
                                       ModPlatform::IndexedVersion& ver,
                                       Mod* mod)
{
    try
    {
        // Prevent file name mismatch
        ver.fileName = mod->fileinfo().fileName();
        if (ver.fileName.endsWith(".disabled"))
        {
            ver.fileName.chop(9);
        }

        QDir tmp_index_dir(m_index_dir);

        {
            LocalModUpdateTask update_metadata(m_index_dir, pack, ver);
            QEventLoop loop;

            QObject::connect(&update_metadata, &Task::finished, &loop,
                             &QEventLoop::quit);

            update_metadata.start();

            if (!update_metadata.isFinished())
            {
                loop.exec();
            }
        }

        auto metadata = Metadata::get(tmp_index_dir, pack.slug);
        if (!metadata.isValid())
        {
            qCritical() << "Failed to generate metadata at last step!";
            emitFail(mod);
            return;
        }

        mod->setMetadata(metadata);

        emitReady(mod);
    }
    catch (Json::JsonException& e)
    {
        qDebug() << e.cause();

        emitFail(mod);
    }
}

#include "moc_EnsureMetadataTask.cpp"
