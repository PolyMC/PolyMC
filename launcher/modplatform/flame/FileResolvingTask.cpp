#include "FileResolvingTask.h"
#include "Logging.h"

#include "BuildConfig.h"
#include "Json.h"
#include "Result.h"
#include "net/Download.h"
#include "net/Upload.h"

#include <QDebug>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QString>
#include <QUrl>
#include <QVariantList>
#include <QVector>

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

Result<QVector<std::pair<int, QJsonObject>>> parseFileEntries(
    const QByteArray& data)
{
    auto doc_res = Json::requireDocument(data);
    if (!doc_res)
    {
        return Unexpected(std::move(doc_res).error());
    }

    auto array_res =
        Json::requireArray(doc_res.value().object().value("data"_L1));
    if (!array_res)
    {
        return Unexpected(std::move(array_res).error());
    }

    const auto array = std::move(array_res).value();
    QVector<std::pair<int, QJsonObject>> entries;
    entries.reserve(array.size());
    for (const auto& file : array)
    {
        auto file_obj_res = Json::requireObject(file);
        if (!file_obj_res)
        {
            return Unexpected(std::move(file_obj_res).error());
        }
        auto id_res =
            Json::requireInteger(file_obj_res.value().value("id"_L1));
        if (!id_res)
        {
            return Unexpected(std::move(id_res).error());
        }
        entries.emplace_back(id_res.value(), std::move(file_obj_res).value());
    }
    return entries;
}

Result<QUrl> parseModrinthPrimaryUrl(const QByteArray& bytes)
{
    const QJsonDocument doc = QJsonDocument::fromJson(bytes);
    const auto obj = doc.object();
    auto array_res = Json::requireArray(obj, "files");
    if (!array_res)
    {
        return Unexpected(std::move(array_res).error());
    }

    const auto array = std::move(array_res).value();
    for (const auto file : array)
    {
        auto file_object_res = Json::requireObject(file);
        if (!file_object_res)
        {
            return Unexpected(std::move(file_object_res).error());
        }
        auto primary_res =
            Json::requireBoolean(file_object_res.value(), "primary");
        if (!primary_res)
        {
            return Unexpected(std::move(primary_res).error());
        }
        if (primary_res.value())
        {
            return Json::requireUrl(file_object_res.value(), "url");
        }
    }
    return QUrl();
}

Result<QString> parseWebsiteUrl(const QByteArray& data)
{
    const auto json = QJsonDocument::fromJson(data);
    auto root_res = Json::requireObject(json);
    if (!root_res)
    {
        return Unexpected(std::move(root_res).error());
    }
    auto data_res = Json::requireObject(root_res.value(), "data");
    if (!data_res)
    {
        return Unexpected(std::move(data_res).error());
    }
    auto links_res = Json::requireObject(data_res.value(), "links");
    if (!links_res)
    {
        return Unexpected(std::move(links_res).error());
    }
    return Json::requireString(links_res.value(), "websiteUrl");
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

    auto entries_res = parseFileEntries(*result);
    if (!entries_res)
    {
        qCDebug(lcModPlatform)
            << "Flame::FileResolvingTask: Json Validation error: "
            << entries_res.error();
        emitFailed(entries_res.error());
        return;
    }

    // job to check modrinth for blocked projects
    m_dljob.reset(new NetJob(u"Modrinth check"_s, m_network));
    const auto entries = std::move(entries_res).value();
    for (const auto& [file_id, file_obj] : entries)
    {
        auto& out = m_toProcess.files[file_id];
        if (const auto parse_res = out.parseFromObject(file_obj); !parse_res)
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
        auto url_res = parseModrinthPrimaryUrl(*bytes);
        if (!url_res)
        {
            // Treat it like it wasn't found on Modrinth, so the user gets asked
            // to download it
            qCWarning(lcModPlatform)
                << "Couldn't read the Modrinth alternative of" << out->fileName
                << ":" << url_res.error();
            out->resolved = false;
        }
        else if (!url_res.value().isEmpty())
        {
            out->url = std::move(url_res).value();
            qCDebug(lcModPlatform)
                << "Found alternative on modrinth " << out->fileName;
        }
        else
        {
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
        auto base_res = parseWebsiteUrl(slug_result);
        if (base_res)
        {
            const QString link = u"%1/download/%2"_s.arg(
                base_res.value(), QString::number(mod->fileId));
            mod->websiteUrl = link;
        }
        else
        {
            qCWarning(lcModPlatform) << "Couldn't get the website of blocked mod"
                                     << mod->fileName << ":"
                                     << base_res.error();
        }
    }
    setProgress(1000, 1000);
    emitSucceeded();
}

#include "moc_FileResolvingTask.cpp"
