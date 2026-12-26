#include "FlameAPI.h"
#include "Logging.h"
#include "FlameModIndex.h"

#include "Application.h"
#include "Json.h"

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

}  // namespace

NetJob::Ptr FlameAPI::matchFingerprints(const QList<uint>& fingerprints,
                                        QByteArray* response)
{
    auto* netJob =
        new NetJob(QString("Flame::MatchFingerprints"), APPLICATION->network());

    QJsonObject body_obj;
    QJsonArray fingerprints_arr;
    for (auto& fp : fingerprints)
    {
        fingerprints_arr.append(QString("%1").arg(fp));
    }

    body_obj["fingerprints"] = fingerprints_arr;

    QJsonDocument body(body_obj);
    auto body_raw = body.toJson();

    netJob->addNetAction(Net::Upload::makeByteArray(
        QUrl("https://api.curseforge.com/v1/fingerprints"), response,
        body_raw));

    return NetJob::Ptr(netJob);
}

QString FlameAPI::getModFileChangelogURL(int modId, int fileId) const
{
    return QString("https://api.curseforge.com/v1/mods/%1/files/%2/changelog")
        .arg(QString::fromStdString(std::to_string(modId)),
             QString::fromStdString(std::to_string(fileId)));
}

QString FlameAPI::parseModFileChangelog(const QByteArray& response)
{
    QJsonParseError parse_error{};
    QJsonDocument doc = QJsonDocument::fromJson(response, &parse_error);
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

NetJob::Ptr FlameAPI::getModDescription(const QString& addonId,
                                        QByteArray* response) const
{
    auto netJob = makeUniqueQObjectPtr<NetJob>(QString("Flame::ModDescription"),
                                               APPLICATION->network());
    netJob->addNetAction(Net::Download::makeByteArray(
        QUrl(QString("https://api.curseforge.com/v1/mods/%1/description")
                 .arg(addonId)),
        response));
    return netJob;
}

ModPlatform::IndexedVersion FlameAPI::parseLatestVersion(
    const QByteArray& response, const std::list<Version>& mcVersions)
{
    ModPlatform::IndexedVersion ver;
    if (response.isEmpty())
    {
        return ver;
    }

    QJsonParseError parse_error{};
    QJsonDocument doc = QJsonDocument::fromJson(response, &parse_error);
    if (parse_error.error != QJsonParseError::NoError)
    {
        qCWarning(lcModPlatform)
            << "Error while parsing JSON response from latest mod version at "
            << parse_error.offset << " reason: " << parse_error.errorString();
        qCWarning(lcModPlatform) << response;
        return ver;
    }

    QSet<QString> allowed_versions;
    for (const auto& mc_ver : mcVersions)
    {
        allowed_versions.insert(mc_ver.toString());
    }

    try
    {
        auto obj = Json::requireObject(doc);
        auto arr = Json::requireArray(obj, "data");

        ModPlatform::IndexedVersion ver_tmp;

        for (auto file : std::as_const(arr))
        {
            auto file_obj = Json::requireObject(file);
            auto file_tmp = FlameMod::loadIndexedPackVersion(file_obj);
            if (!file_tmp.addonId.isValid())
            {
                continue;
            }
            if (!allowed_versions.isEmpty())
            {
                bool matches = false;
                for (const auto& file_mc_ver : std::as_const(file_tmp.mcVersion))
                {
                    if (allowed_versions.contains(file_mc_ver))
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
            if (file_tmp.date > ver_tmp.date)
            {
                ver_tmp = file_tmp;
            }
        }

        ver = ver_tmp;
    }
    catch (Json::JsonException& e)
    {
        qCCritical(lcModPlatform) << "Failed to parse response from a version request.";
        qCCritical(lcModPlatform) << e.what();
        qCDebug(lcModPlatform) << doc;
    }

    return ver;
}

NetJob::Ptr FlameAPI::getProjects(QStringList addonIds,
                                  QByteArray* response) const
{
    auto* netJob =
        new NetJob(QString("Flame::GetProjects"), APPLICATION->network());

    QJsonObject body_obj;
    QJsonArray addons_arr;
    for (auto& addonId : addonIds)
    {
        addons_arr.append(addonId);
    }

    body_obj["modIds"] = addons_arr;

    QJsonDocument body(body_obj);
    auto body_raw = body.toJson();

    netJob->addNetAction(Net::Upload::makeByteArray(
        QUrl("https://api.curseforge.com/v1/mods"), response, body_raw));

    auto* logger = new RequestBodyLogger(body_raw, netJob);
    QObject::connect(netJob, &NetJob::failed, logger, &RequestBodyLogger::log);

    return NetJob::Ptr(netJob);
}

NetJob::Ptr FlameAPI::getFiles(const QStringList& fileIds,
                               std::shared_ptr<QByteArray> response) const
{
    auto* netJob =
        new NetJob(QString("Flame::GetFiles"), APPLICATION->network());

    QJsonObject body_obj;
    QJsonArray files_arr;
    for (auto& fileId : fileIds)
    {
        files_arr.append(fileId);
    }

    body_obj["fileIds"] = files_arr;

    QJsonDocument body(body_obj);
    auto body_raw = body.toJson();

    netJob->addNetAction(Net::Upload::makeByteArray(
        QUrl("https://api.curseforge.com/v1/mods/files"), std::move(response),
        body_raw));

    auto* logger = new RequestBodyLogger(body_raw, netJob);
    QObject::connect(netJob, &NetJob::failed, logger, &RequestBodyLogger::log);

    return NetJob::Ptr(netJob);
}
