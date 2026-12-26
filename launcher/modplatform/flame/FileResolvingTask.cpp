#include "FileResolvingTask.h"
#include "Logging.h"

#include "BuildConfig.h"
#include "Json.h"
#include "net/Download.h"
#include "net/Upload.h"

#include <QDebug>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QString>
#include <QUrl>
#include <QVariantList>

#include <algorithm>
#include <iterator>
#include <utility>

using namespace Qt::StringLiterals;

namespace
{

bool isUnresolved(const Flame::File* file)
{
    return !file->resolved;
}

}  // namespace

Flame::FileResolvingTask::FileResolvingTask(QNetworkAccessManager* network,
                                            const Flame::Manifest& manifest)
    : m_network(network), m_toProcess(manifest)
{
}

Flame::FileResolvingTask::~FileResolvingTask()
{
    if (m_dljob && m_dljob->isRunning())
    {
        disconnect(m_dljob.get(), nullptr, this, nullptr);
        m_dljob->abort();
    }
    m_modrinthDownloads.clear();
    blockedProjects.clear();
}

bool Flame::FileResolvingTask::abort()
{
    if (m_dljob)
    {
        return m_dljob->abort();
    }
    return true;
}

void Flame::FileResolvingTask::executeTask()
{
    m_stage = 0;
    setStatus(tr("Resolving mod IDs"));
    setProgressFormat(QString());
    setProgress(0, 0);
    m_dljob.reset(new NetJob(u"Mod id resolver"_s, m_network));
    result.reset(new QByteArray());
    // build json data to send
    QJsonObject object;

    QVariantList file_ids;
    for (const Flame::File& file : std::as_const(m_toProcess.files))
    {
        file_ids.push_back(file.fileId);
    }
    object[u"fileIds"_s] = QJsonArray::fromVariantList(file_ids);
    const QByteArray data = Json::toText(object);
    auto upload = Net::Upload::makeByteArray(
        QUrl(u"https://api.curseforge.com/v1/mods/files"_s), result.get(), data);
    m_dljob->addNetAction(std::move(upload));
    connect(m_dljob.get(), &NetJob::finished, this,
            &Flame::FileResolvingTask::netJobFinished);
    connect(m_dljob.get(), &NetJob::progress, this,
            &Flame::FileResolvingTask::onStageProgress);
    connect(m_dljob.get(), &NetJob::details, this, &Task::details);
    m_dljob->start();
}

void Flame::FileResolvingTask::onStageProgress(qint64 current, qint64 total)
{
    const qint64 base = m_stage * 333;
    const qint64 span = (m_stage == 2) ? 334 : 333;
    if (total <= 0)
    {
        if (m_stage == 0)
        {
            setProgress(0, 0);
        }
        else
        {
            setProgress(base, 1000);
        }
        return;
    }
    const qint64 clamped =
        current < 0 ? 0 : (current > total ? total : current);
    setProgress(base + (clamped * span) / total, 1000);
}

bool Flame::FileResolvingTask::stageAborted()
{
    if (!isRunning())
    {
        return true;
    }
    if (m_dljob->getState() != Task::State::AbortedByUser)
    {
        return false;
    }
    m_modrinthDownloads.clear();
    blockedProjects.clear();
    emitAborted();
    return true;
}

void Flame::FileResolvingTask::netJobFinished()
{
    if (stageAborted())
    {
        return;
    }
    m_stage = 1;
    setProgress(333, 1000);
    m_modrinthDownloads.clear();
    blockedProjects.clear();
    QJsonDocument doc;

    try
    {
        doc = Json::requireDocument(*result);
    }
    catch (const JSONValidationError& e)
    {
        qCDebug(lcModPlatform) << "Flame::FileResolvingTask: Json Validation error: "
                 << e.what();
        emitFailed(QString::fromUtf8(e.what()));
        return;
    }

    // This is a slot, an exception escaping from here would take the whole
    // launcher down
    QJsonArray array;
    try
    {
        array = Json::requireArray(doc.object()[u"data"_s]);
        for (const auto& file : std::as_const(array))
        {
            Json::requireInteger(Json::requireObject(file)[u"id"_s]);
        }
    }
    catch (const JSONValidationError& e)
    {
        qCDebug(lcModPlatform) << "Flame::FileResolvingTask: Json Validation error: "
                 << e.what();
        emitFailed(QString::fromUtf8(e.what()));
        return;
    }

    // job to check modrinth for blocked projects
    m_dljob.reset(new NetJob(u"Modrinth check"_s, m_network));
    for (const auto& file : std::as_const(array))
    {
        const auto file_id =
            Json::requireInteger(Json::requireObject(file)[u"id"_s]);
        auto& out = m_toProcess.files[file_id];
        try
        {
            out.parseFromObject(Json::requireObject(file));
        }
        catch (const JSONValidationError&)
        {
            qCDebug(lcModPlatform) << "Blocked mod on curseforge" << out.fileName;
            const auto& hash = out.hash;
            if (!hash.isEmpty())
            {
                const QString url = u"%1/version_file/%2?algorithm=sha1"_s
                                        .arg(BuildConfig.MODRINTH_PROD_URL, hash);
                auto output = std::make_shared<QByteArray>();
                auto download = Net::Download::makeByteArray(QUrl(url), output);
                m_modrinthDownloads.insert(download.get(), &out);
                QObject::connect(
                    download.get(), &Net::Download::succeeded, this,
                    &Flame::FileResolvingTask::onModrinthDownloadSucceeded);

                m_dljob->addNetAction(std::move(download));
                blockedProjects.insert(&out, output);
            }
            else
            {
                blockedProjects.insert(&out, {});
            }
        }
    }
    if (m_dljob->size() > 0)
    {
        setStatus(tr("Checking Modrinth for blocked mods"));
    }
    connect(m_dljob.get(), &NetJob::finished, this,
            &Flame::FileResolvingTask::modrinthCheckFinished);
    connect(m_dljob.get(), &NetJob::progress, this,
            &Flame::FileResolvingTask::onStageProgress);
    connect(m_dljob.get(), &NetJob::details, this, &Task::details);

    m_dljob->start();
}

void Flame::FileResolvingTask::onModrinthDownloadSucceeded()
{
    auto* file = m_modrinthDownloads.take(sender());
    if (file)
    {
        file->resolved = true;
    }
}

void Flame::FileResolvingTask::modrinthCheckFinished()
{
    if (stageAborted())
    {
        return;
    }
    m_stage = 2;
    setProgress(666, 1000);
    qCDebug(lcModPlatform) << "Finished with blocked mods : " << blockedProjects.size();

    for (auto it = blockedProjects.keyBegin(); it != blockedProjects.keyEnd();
         ++it)
    {
        auto* out = *it;
        const auto bytes = blockedProjects.value(out);
        if (!out->resolved || !bytes)
        {
            continue;
        }
        const QJsonDocument doc = QJsonDocument::fromJson(*bytes);
        const auto obj = doc.object();
        try
        {
            bool found_primary = false;
            const auto array = Json::requireArray(obj, "files");
            for (const auto file : array)
            {
                const auto file_object = Json::requireObject(file);
                if (Json::requireBoolean(file_object, "primary"))
                {
                    out->url = Json::requireUrl(file_object, "url");
                    found_primary = !out->url.isEmpty();
                    qCDebug(lcModPlatform)
                        << "Found alternative on modrinth " << out->fileName;
                    break;
                }
            }
            if (!found_primary)
            {
                out->resolved = false;
            }
        }
        catch (const JSONValidationError& e)
        {
            // Treat it like it wasn't found on Modrinth, so the user gets asked
            // to download it
            qCWarning(lcModPlatform) << "Couldn't read the Modrinth alternative of"
                       << out->fileName << ":" << e.cause();
            out->resolved = false;
        }
    }
    // copy to an output list and filter out projects found on modrinth
    m_blocked.clear();
    const auto blocked_keys = blockedProjects.keys();
    std::copy_if(blocked_keys.begin(), blocked_keys.end(),
                 std::back_inserter(m_blocked), isUnresolved);
    m_modrinthDownloads.clear();
    blockedProjects.clear();
    // Display not found mods early
    if (!m_blocked.empty())
    {
        // blocked mods found, we need the slug for displaying.... we need
        // another job :D !
        m_slugs = QVector<QByteArray>(m_blocked.size());
        m_dljob.reset(new NetJob(u"Slug Job"_s, m_network));
        int index = 0;
        for (const auto* file_info : std::as_const(m_blocked))
        {
            const auto project_id = file_info->projectId;
            const QString url =
                u"https://api.curseforge.com/v1/mods/%1"_s.arg(project_id);
            auto download =
                Net::Download::makeByteArray(QUrl(url), &m_slugs[index]);
            m_dljob->addNetAction(std::move(download));
            index++;
        }
        setStatus(tr("Fetching web links for blocked mods"));
        // Use finished: the links are only used for display, one failed lookup
        // shouldn't stop everything
        connect(m_dljob.get(), &NetJob::finished, this,
                &Flame::FileResolvingTask::onSlugJobFinished);
        connect(m_dljob.get(), &NetJob::progress, this,
                &Flame::FileResolvingTask::onStageProgress);
        connect(m_dljob.get(), &NetJob::details, this, &Task::details);
        m_dljob->start();
    }
    else
    {
        setProgress(1000, 1000);
        emitSucceeded();
    }
}

void Flame::FileResolvingTask::onSlugJobFinished()
{
    if (stageAborted())
    {
        return;
    }
    int index = 0;
    for (const auto& slug_result : std::as_const(m_slugs))
    {
        auto* mod = m_blocked.at(index);
        index++;
        try
        {
            const auto json = QJsonDocument::fromJson(slug_result);
            const auto base = Json::requireString(
                Json::requireObject(
                    Json::requireObject(Json::requireObject(json), "data"),
                    "links"),
                "websiteUrl");
            const QString link =
                u"%1/download/%2"_s.arg(base, QString::number(mod->fileId));
            mod->websiteUrl = link;
        }
        catch (const JSONValidationError& e)
        {
            qCWarning(lcModPlatform) << "Couldn't get the website of blocked mod"
                       << mod->fileName << ":" << e.cause();
        }
    }
    setProgress(1000, 1000);
    emitSucceeded();
}

#include "moc_FileResolvingTask.cpp"
