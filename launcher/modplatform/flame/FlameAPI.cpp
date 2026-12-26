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
        addons_array.append(addon_id);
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
        files_array.append(file_id);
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
