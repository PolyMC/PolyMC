#include "FlameAPI.h"
#include "Logging.h"
#include "FlameModIndex.h"

#include "Application.h"
#include "Json.h"
#include "Result.h"

#include "net/Download.h"
#include "net/Upload.h"

#include <QDebug>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonParseError>
#include <QObject>
#include <QSet>

#include <memory>
#include <string>
#include <utility>

using namespace Qt::StringLiterals;

namespace
{

class RequestBodyLogger : public QObject
{
public:
    RequestBodyLogger(QByteArray body, QObject* parent)
        : QObject(parent), m_body(std::move(body))
    {
    }

    void log()
    {
        qCDebug(lcModPlatform) << m_body;
    }

private:
    QByteArray m_body;
};

Result<ModPlatform::IndexedVersion> parseLatestVersionDoc(
    const QJsonDocument& doc, const QSet<QString>& versions)
{
    auto obj_res = Json::requireObject(doc);
    if (!obj_res)
    {
        return Unexpected(std::move(obj_res).error());
    }
    auto data_array_res = Json::requireArray(obj_res.value(), "data");
    if (!data_array_res)
    {
        return Unexpected(std::move(data_array_res).error());
    }

    ModPlatform::IndexedVersion candidate_version;
    const auto data_array = std::move(data_array_res).value();
    for (const auto file : data_array)
    {
        auto file_object_res = Json::requireObject(file);
        if (!file_object_res)
        {
            return Unexpected(std::move(file_object_res).error());
        }
        auto file_version_res =
            FlameMod::loadIndexedPackVersion(file_object_res.value());
        if (!file_version_res)
        {
            return Unexpected(std::move(file_version_res).error());
        }
        const auto file_version = std::move(file_version_res).value();
        if (!file_version.addonId.isValid())
        {
            continue;
        }
        if (!versions.isEmpty())
        {
            bool matches = false;
            for (const auto& file_game_version : file_version.mcVersion)
            {
                if (versions.contains(file_game_version))
                {
                    matches = true;
                    break;
                }
            }
            if (!matches)
            {
                continue;
            }
        }
        if (file_version.date > candidate_version.date)
        {
            candidate_version = file_version;
        }
    }

    return candidate_version;
}

}  // namespace

NetJob::Ptr FlameAPI::matchFingerprints(const QList<uint>& fingerprints,
                                        QByteArray* response) const
{
    auto* net_job =
        new NetJob(u"Flame::MatchFingerprints"_s, APPLICATION->network());

    QJsonObject body_object;
    QJsonArray fingerprints_array;
    for (const auto fingerprint : fingerprints)
    {
        fingerprints_array.append(u"%1"_s.arg(fingerprint));
    }

    body_object[u"fingerprints"_s] = fingerprints_array;

    const QJsonDocument body(body_object);
    const auto body_raw = body.toJson();

    net_job->addNetAction(Net::Upload::makeByteArray(
        QUrl(u"https://api.curseforge.com/v1/fingerprints"_s), response,
        body_raw));

    return NetJob::Ptr(net_job);
}

QString FlameAPI::getModFileChangelogURL(int mod, int file) const
{
    return u"https://api.curseforge.com/v1/mods/%1/files/%2/changelog"_s
        .arg(QString::fromStdString(std::to_string(mod)),
             QString::fromStdString(std::to_string(file)));
}

QString FlameAPI::parseModFileChangelog(const QByteArray& response)
{
    QJsonParseError parse_error{};
    const QJsonDocument doc = QJsonDocument::fromJson(response, &parse_error);
    if (parse_error.error != QJsonParseError::NoError)
    {
        qCWarning(lcModPlatform)
            << "Error while parsing JSON response from Flame::FileChangelog at "
            << parse_error.offset << " reason: " << parse_error.errorString();
        qCWarning(lcModPlatform) << response;
        return {};
    }

    return Json::ensureString(doc.object(), "data");
}

NetJob::Ptr FlameAPI::getModDescription(const QString& addon,
                                        QByteArray* response) const
{
    auto net_job = makeUniqueQObjectPtr<NetJob>(u"Flame::ModDescription"_s,
                                                APPLICATION->network());
    net_job->addNetAction(Net::Download::makeByteArray(
        QUrl(u"https://api.curseforge.com/v1/mods/%1/description"_s
                 .arg(addon)),
        response));
    return net_job;
}

ModPlatform::IndexedVersion FlameAPI::parseLatestVersion(
    const QByteArray& response, const std::list<Version>& versions)
{
    ModPlatform::IndexedVersion latest_version;
    if (response.isEmpty())
    {
        return latest_version;
    }

    QJsonParseError parse_error{};
    const QJsonDocument doc = QJsonDocument::fromJson(response, &parse_error);
    if (parse_error.error != QJsonParseError::NoError)
    {
        qCWarning(lcModPlatform)
            << "Error while parsing JSON response from latest mod version at "
            << parse_error.offset << " reason: " << parse_error.errorString();
        qCWarning(lcModPlatform) << response;
        return latest_version;
    }

    QSet<QString> allowed_versions;
    for (const auto& game_version : versions)
    {
        allowed_versions.insert(game_version.toString());
    }

    auto version_res = parseLatestVersionDoc(doc, allowed_versions);
    if (!version_res)
    {
        qCCritical(lcModPlatform)
            << "Failed to parse response from a version request.";
        qCCritical(lcModPlatform) << version_res.error();
        qCDebug(lcModPlatform) << doc;
        return latest_version;
    }

    return std::move(version_res).value();
}

NetJob::Ptr FlameAPI::getProjects(QStringList addons,
                                  QByteArray* response) const
{
    auto* net_job =
        new NetJob(u"Flame::GetProjects"_s, APPLICATION->network());

    QJsonObject body_object;
    QJsonArray addons_array;
    for (const auto& addon_id : std::as_const(addons))
    {
        bool ok = false;
        const int numeric_id = addon_id.toInt(&ok);
        if (ok)
        {
            addons_array.append(numeric_id);
        }
        else
        {
            addons_array.append(addon_id);
        }
    }

    body_object[u"modIds"_s] = addons_array;

    const QJsonDocument body(body_object);
    const auto body_raw = body.toJson();

    net_job->addNetAction(Net::Upload::makeByteArray(
        QUrl(u"https://api.curseforge.com/v1/mods"_s), response, body_raw));

    auto* logger = new RequestBodyLogger(body_raw, net_job);
    QObject::connect(net_job, &NetJob::failed, logger, &RequestBodyLogger::log);

    return NetJob::Ptr(net_job);
}

NetJob::Ptr FlameAPI::getFiles(const QStringList& files,
                               std::shared_ptr<QByteArray> response) const
{
    auto* net_job =
        new NetJob(u"Flame::GetFiles"_s, APPLICATION->network());

    QJsonObject body_object;
    QJsonArray files_array;
    for (const auto& file_id : files)
    {
        bool ok = false;
        const int numeric_id = file_id.toInt(&ok);
        if (ok)
        {
            files_array.append(numeric_id);
        }
        else
        {
            files_array.append(file_id);
        }
    }

    body_object[u"fileIds"_s] = files_array;

    const QJsonDocument body(body_object);
    const auto body_raw = body.toJson();

    net_job->addNetAction(Net::Upload::makeByteArray(
        QUrl(u"https://api.curseforge.com/v1/mods/files"_s), std::move(response),
        body_raw));

    auto* logger = new RequestBodyLogger(body_raw, net_job);
    QObject::connect(net_job, &NetJob::failed, logger, &RequestBodyLogger::log);

    return NetJob::Ptr(net_job);
}

NetJob::Ptr FlameAPI::searchModpacks(const QString& query,
                                     QByteArray* response) const
{
    auto net_job = makeUniqueQObjectPtr<NetJob>(u"Flame::SearchModpacks"_s,
                                                APPLICATION->network());
    const QString url =
        u"https://api.curseforge.com/v1/mods/search?"
        "gameId=432&classId=4471&index=0&pageSize=15&"
        "searchFilter=%1&sortField=2&sortOrder=desc"_s.arg(
            QString::fromUtf8(QUrl::toPercentEncoding(query)));
    net_job->addNetAction(Net::Download::makeByteArray(QUrl(url), response));
    return net_job;
}

int FlameAPI::getMappedModLoader(ModLoaderType loader) noexcept
{
    // https://docs.curseforge.com/rest-api/#tocS_ModLoaderType
    switch (loader)
    {
        case Forge:
            return 1;
        case Fabric:
            return 4;
        case Quilt:
            return 5;
        case NeoForge:
            return 6;
        default:
            return 0;
    }
}

int FlameAPI::getMappedModLoader(ModLoaderTypes loaders) noexcept
{
    if (loaders & Forge)
    {
        return 1;
    }
    if (loaders & Fabric)
    {
        return 4;
    }
    if (loaders & Quilt)
    {
        return 5;
    }
    if (loaders & NeoForge)
    {
        return 6;
    }
    return 0;
}

QStringList FlameAPI::getModLoaderIds(ModLoaderTypes loaders)
{
    QStringList ids;
    for (const auto loader : ModAPI::allModLoaders())
    {
        if (loaders & loader)
        {
            const int mapped = getMappedModLoader(loader);
            if (mapped != 0)
            {
                ids.append(QString::number(mapped));
            }
        }
    }
    if ((loaders & Quilt) && (~loaders & Fabric))
    {
        // Most Fabric mods also work under Quilt
        ids.append(QString::number(getMappedModLoader(Fabric)));
    }
    return ids;
}

QStringList FlameAPI::getModLoaderStrings(ModLoaderTypes loaders)
{
    QStringList names;
    for (const auto loader : ModAPI::allModLoaders())
    {
        if ((loaders & loader) && getMappedModLoader(loader) != 0)
        {
            names.append(ModAPI::getModLoaderString(loader));
        }
    }
    if ((loaders & Quilt) && (~loaders & Fabric))
    {
        names.append(ModAPI::getModLoaderString(Fabric));
    }
    return names;
}

bool FlameAPI::supportsLoaders(const ModPlatform::IndexedVersion& version,
                               ModLoaderTypes loaders)
{
    if (loaders == Unspecified || version.loaders.isEmpty())
    {
        return true;
    }

    if (loaders & Quilt)
    {
        // Most Fabric mods also work under Quilt
        loaders |= Fabric;
    }
    // Not getModLoaderStrings(), that leaves out loaders the API can't filter
    // by
    for (const auto loader : ModAPI::allModLoaders())
    {
        if ((loaders & loader) &&
            version.loaders.contains(ModAPI::getModLoaderString(loader)))
        {
            return true;
        }
    }
    return false;
}

bool FlameAPI::supportsModLoader(ModLoaderType type) const noexcept
{
    return getMappedModLoader(type) != 0;
}

QString FlameAPI::getModSearchURL(SearchArgs& args) const
{
    QStringList params;
    params.append(u"gameId=432"_s);
    params.append(u"classId=%1"_s.arg(getClassId(args.type)));
    params.append(u"index=%1"_s.arg(args.offset));
    params.append(u"pageSize=25"_s);
    // Characters like & or # in the search would otherwise end the
    // parameter early
    params.append(u"searchFilter=%1"_s.arg(
        QString::fromUtf8(QUrl::toPercentEncoding(args.search))));
    params.append(u"sortField=%1"_s.arg(getSortFieldInt(args.sorting)));
    params.append(u"sortOrder=desc"_s);

    if (args.type == Mod && args.loaders != Unspecified)
    {
        const auto loader_ids = getModLoaderIds(args.loaders);
        if (!loader_ids.isEmpty())
        {
            params.append(
                u"modLoaderTypes=[%1]"_s.arg(loader_ids.join(u',')));
        }
    }

    if (!args.category_ids.isEmpty())
    {
        params.append(
            u"categoryIds=[%1]"_s.arg(args.category_ids.join(u',')));
    }

    if (!args.versions.empty())
    {
        params.append(
            u"gameVersion=%1"_s.arg(args.versions.front().toString()));
    }

    return u"https://api.curseforge.com/v1/mods/search?"_s +
           params.join(u'&');
}

QString FlameAPI::getVersionsURL(VersionSearchArgs& args) const
{
    QStringList params;
    params.append(u"pageSize=10000"_s);
    if (args.mcVersions.size() == 1)
    {
        params.append(
            u"gameVersion=%1"_s.arg(args.mcVersions.front().toString()));
    }
    if (args.type == Mod && args.loaders != Unspecified)
    {
        const auto loader_ids = getModLoaderIds(args.loaders);
        if (loader_ids.size() == 1)
        {
            params.append(u"modLoaderType=%1"_s.arg(loader_ids.first()));
        }
    }

    return u"https://api.curseforge.com/v1/mods/%1/files?"_s.arg(args.addonId) +
           params.join(u'&');
}

NetJob::Ptr FlameAPI::getCategories(ResourceType type,
                                    QByteArray* response) const
{
    auto net_job = makeUniqueQObjectPtr<NetJob>(u"Flame::GetCategories"_s,
                                                APPLICATION->network());
    net_job->addNetAction(Net::Download::makeByteArray(
        QUrl(u"https://api.curseforge.com/v1/categories?gameId=432&classId=%1"_s
                 .arg(getClassId(type))),
        response));
    return net_job;
}

QList<ModPlatform::Category> FlameAPI::parseCategories(
    const QByteArray& response, ResourceType /*type*/) const
{
    QList<ModPlatform::Category> categories;
    QJsonParseError parse_error{};
    const QJsonDocument doc = QJsonDocument::fromJson(response, &parse_error);
    if (parse_error.error != QJsonParseError::NoError || !doc.isObject())
    {
        qCWarning(lcModPlatform)
            << "Error while parsing CurseForge categories:"
            << parse_error.errorString();
        return categories;
    }

    const auto data = Json::ensureArray(doc.object(), "data");
    for (const auto& value : data)
    {
        if (!value.isObject())
        {
            continue;
        }
        const auto obj = value.toObject();
        const int id = Json::ensureInteger(obj, "id", 0);
        const QString name = Json::ensureString(obj, "name");
        if (id != 0 && !name.isEmpty())
        {
            categories.append({name, QString::number(id)});
        }
    }
    return categories;
}
