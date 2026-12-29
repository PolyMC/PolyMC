#include "FileResolvingTask.h"
#include "Logging.h"
#include "MinMax.h"

#include "Json.h"
#include "Result.h"
#include "modplatform/modrinth/ModrinthAPI.h"
#include "modplatform/modrinth/ModrinthPackIndex.h"
#include "net/Upload.h"

#include <QDebug>
#include <QJsonArray>
#include <QJsonObject>
#include <QSet>
#include <QString>
#include <QStringList>
#include <QUrl>

#include <algorithm>
#include <utility>

using namespace Qt::StringLiterals;

namespace
{

constexpr qsizetype k_flame_batch_limit = 500;
constexpr qsizetype k_modrinth_hash_batch_limit = 200;

void applyModrinthFallbackBatch(Flame::Manifest& manifest,
                                const QByteArray& response)
{
    if (response.isEmpty())
    {
        return;
    }

    auto doc_res = Json::requireDocument(response);
    if (!doc_res)
    {
        qCWarning(lcModPlatform)
            << "Couldn't read Modrinth fallback response:" << doc_res.error();
        return;
    }
    auto root_res = Json::requireObject(doc_res.value());
    if (!root_res)
    {
        qCWarning(lcModPlatform)
            << "Couldn't read Modrinth fallback object:" << root_res.error();
        return;
    }
    const QJsonObject& entries = root_res.value();

    for (auto& out : manifest.files)
    {
        if (out.resolved || out.hash.isEmpty())
        {
            continue;
        }
        const QJsonValue version_value = entries.value(out.hash.toLower());
        if (!version_value.isObject())
        {
            continue;
        }
        auto version_res = Modrinth::loadIndexedPackVersion(
            version_value.toObject(), u"sha1"_s);
        if (!version_res)
        {
            qCWarning(lcModPlatform)
                << "Couldn't read the Modrinth alternative of" << out.fileName
                << ":" << version_res.error();
            continue;
        }
        const QUrl fallback_url(version_res.value().downloadUrl,
                                QUrl::TolerantMode);
        if (!version_res.value().downloadUrl.isEmpty() &&
            fallback_url.isValid())
        {
            out.url = fallback_url;
            out.resolved = true;
            qCDebug(lcModPlatform)
                << "Found alternative on Modrinth for" << out.fileName;
        }
    }
}

}  // namespace

Flame::FileResolvingTask::FileResolvingTask(QNetworkAccessManager* network,
                                            const Flame::Manifest& manifest,
                                            bool resolve_modrinth_fallback)
    : m_network(network),
      m_toProcess(manifest),
      m_resolve_modrinth_fallback(resolve_modrinth_fallback)
{
}

Flame::FileResolvingTask::~FileResolvingTask()
{
    if (m_dljob && m_dljob->isRunning())
    {
        disconnect(m_dljob.get(), nullptr, this, nullptr);
        m_dljob->abort();
    }
    m_dljob.reset();
    m_stage_responses.clear();
}

bool Flame::FileResolvingTask::abort()
{
    return m_dljob ? m_dljob->abort() : true;
}

void Flame::FileResolvingTask::startBatchPost(
    const QString& job_name, const QUrl& url, QLatin1StringView array_key,
    const QJsonArray& items, qsizetype limit, const QJsonObject& extra_fields,
    void (FileResolvingTask::*on_finished)())
{
    m_dljob.reset(new NetJob(job_name, m_network));
    m_stage_responses.clear();

    for (qsizetype offset = 0; offset < items.size(); offset += limit)
    {
        const qsizetype batch_end = offset + limit;
        const qsizetype item_count = items.size();
        const qsizetype end = PMC_MIN(batch_end, item_count);
        QJsonArray chunk;
        for (qsizetype i = offset; i < end; ++i)
        {
            chunk.append(items.at(i));
        }

        QJsonObject body = extra_fields;
        body[array_key] = chunk;

        QByteArray& response = m_stage_responses.emplace_back();
        m_dljob->addNetAction(
            Net::Upload::makeByteArray(url, &response, Json::toText(body)));
    }

    connect(m_dljob.get(), &NetJob::finished, this, on_finished);
    connect(m_dljob.get(), &NetJob::progress, this,
            &Flame::FileResolvingTask::onStageProgress);
    connect(m_dljob.get(), &NetJob::details, this, &Task::details);
    m_dljob->start();
}

void Flame::FileResolvingTask::executeTask()
{
    m_stage = 0;
    m_stage_responses.clear();

    if (m_toProcess.files.isEmpty())
    {
        setProgress(1000, 1000);
        emitSucceeded();
        return;
    }

    setStatus(tr("Resolving mod IDs"));
    setProgressFormat(QString());
    setProgress(0, 0);

    QJsonArray file_ids;
    for (const Flame::File& file : std::as_const(m_toProcess.files))
    {
        file_ids.append(file.fileId);
    }

    startBatchPost(u"Flame::ResolveModIds"_s,
                   QUrl(u"https://api.curseforge.com/v1/mods/files"_s),
                   "fileIds"_L1, file_ids, k_flame_batch_limit, {},
                   &Flame::FileResolvingTask::netJobFinished);
}

void Flame::FileResolvingTask::onStageProgress(qint64 current, qint64 total)
{
    const qint64 base = m_stage * 333;
    const qint64 span = (m_stage == 2) ? 334 : 333;
    if (total <= 0)
    {
        setProgress(m_stage == 0 ? 0 : base, m_stage == 0 ? 0 : 1000);
        return;
    }
    const qint64 clamped = std::clamp<qint64>(current, 0, total);
    setProgress(base + (clamped * span) / total, 1000);
}

bool Flame::FileResolvingTask::stageAborted()
{
    if (!isRunning())
    {
        return true;
    }
    if (m_dljob && m_dljob->getState() == Task::State::AbortedByUser)
    {
        m_dljob.reset();
        m_stage_responses.clear();
        emitAborted();
        return true;
    }
    return false;
}

void Flame::FileResolvingTask::netJobFinished()
{
    if (stageAborted())
    {
        return;
    }
    if (!m_dljob || !m_dljob->wasSuccessful())
    {
        const QString reason =
            m_dljob ? m_dljob->failReason()
                    : tr("Failed to resolve CurseForge file IDs.");
        m_dljob.reset();
        m_stage_responses.clear();
        emitFailed(reason);
        return;
    }

    m_stage = 1;
    setProgress(333, 1000);

    m_dljob.reset();
    const auto responses = std::move(m_stage_responses);
    m_stage_responses.clear();

    QStringList blocked_hashes;
    for (const QByteArray& chunk : responses)
    {
        const auto res = Flame::applyFilesMetadata(
            m_toProcess, chunk, m_resolve_modrinth_fallback,
            m_resolve_modrinth_fallback ? &blocked_hashes : nullptr);
        if (!res)
        {
            qCDebug(lcModPlatform)
                << "Flame::FileResolvingTask: Json Validation error: "
                << res.error();
            emitFailed(res.error());
            return;
        }
    }

    if (!m_resolve_modrinth_fallback || blocked_hashes.isEmpty())
    {
        startProjectResolution();
        return;
    }

    QJsonArray hash_array;
    for (const QString& hash : std::as_const(blocked_hashes))
    {
        hash_array.append(hash);
    }
    QJsonObject extra;
    extra[u"algorithm"_s] = u"sha1"_s;

    setStatus(tr("Checking Modrinth for blocked mods"));
    startBatchPost(u"Modrinth check"_s,
                   QUrl(ModrinthAPI{}.apiRoot() + u"/version_files"_s),
                   "hashes"_L1, hash_array, k_modrinth_hash_batch_limit, extra,
                   &Flame::FileResolvingTask::modrinthCheckFinished);
}

void Flame::FileResolvingTask::modrinthCheckFinished()
{
    if (stageAborted())
    {
        return;
    }

    const bool succeeded = m_dljob && m_dljob->wasSuccessful();
    m_dljob.reset();
    const auto responses = std::move(m_stage_responses);
    m_stage_responses.clear();

    if (succeeded)
    {
        for (const QByteArray& chunk : responses)
        {
            applyModrinthFallbackBatch(m_toProcess, chunk);
        }
    }
    else
    {
        qCDebug(lcModPlatform)
            << "Modrinth fallback lookup failed; continuing with CurseForge "
               "project metadata.";
    }

    startProjectResolution();
}

void Flame::FileResolvingTask::startProjectResolution()
{
    m_stage = 2;
    setProgress(666, 1000);

    QSet<int> seen_projects;
    QJsonArray project_ids;
    for (const Flame::File& file : std::as_const(m_toProcess.files))
    {
        if (file.projectId > 0 && !seen_projects.contains(file.projectId))
        {
            seen_projects.insert(file.projectId);
            project_ids.append(file.projectId);
        }
    }

    if (project_ids.isEmpty())
    {
        setProgress(1000, 1000);
        emitSucceeded();
        return;
    }

    setStatus(tr("Resolving project metadata"));
    startBatchPost(u"CurseForge project metadata"_s,
                   QUrl(u"https://api.curseforge.com/v1/mods"_s), "modIds"_L1,
                   project_ids, k_flame_batch_limit, {},
                   &Flame::FileResolvingTask::onProjectsJobFinished);
}

void Flame::FileResolvingTask::onProjectsJobFinished()
{
    if (stageAborted())
    {
        return;
    }

    const bool succeeded = m_dljob && m_dljob->wasSuccessful();
    m_dljob.reset();
    const auto responses = std::move(m_stage_responses);
    m_stage_responses.clear();

    if (succeeded)
    {
        for (const QByteArray& chunk : responses)
        {
            if (chunk.isEmpty())
            {
                continue;
            }
            if (const auto res =
                    Flame::applyProjectsMetadata(m_toProcess, chunk);
                !res)
            {
                qCWarning(lcModPlatform)
                    << "Couldn't read CurseForge project metadata:"
                    << res.error();
            }
        }
    }
    else
    {
        qCWarning(lcModPlatform)
            << "Couldn't fetch CurseForge project metadata; falling back to "
               "filename classification.";
    }

    setProgress(1000, 1000);
    emitSucceeded();
}

#include "moc_FileResolvingTask.cpp"
