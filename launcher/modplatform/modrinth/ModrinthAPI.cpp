#include "ModrinthAPI.h"

#include <QJsonDocument>
#include <QJsonObject>
#include <QRegularExpression>
#include <QStringList>
#include <QUrl>

#include <memory>
#include <utility>

#include "Application.h"
#include "Json.h"
#include "net/Download.h"
#include "net/Upload.h"

using namespace Qt::StringLiterals;

NetJob::Ptr ModrinthAPI::currentVersions(const QStringList& hashes,
                                         const QString& format,
                                         QByteArray* response) const
{
    auto net_job = makeUniqueQObjectPtr<NetJob>(
        u"Modrinth::GetCurrentVersions"_s, APPLICATION->network());

    QJsonObject body_obj;

    Json::writeStringList(body_obj, u"hashes"_s, hashes);
    Json::writeString(body_obj, u"algorithm"_s, format);

    const QJsonDocument body(body_obj);
    const auto body_raw = body.toJson();

    net_job->addNetAction(Net::Upload::makeByteArray(
        QUrl(apiRoot() + u"/version_files"_s), response, body_raw));

    return net_job;
}

NetJob::Ptr ModrinthAPI::latestVersions(const QStringList& hashes,
                                        const QString& format,
                                        const std::list<Version>& versions,
                                        ModLoaderTypes loaders,
                                        std::shared_ptr<QByteArray> response)
    const
{
    auto net_job = makeUniqueQObjectPtr<NetJob>(
        u"Modrinth::GetLatestVersions"_s, APPLICATION->network());

    QJsonObject body_obj;

    Json::writeStringList(body_obj, u"hashes"_s, hashes);
    Json::writeString(body_obj, u"algorithm"_s, format);

    Json::writeStringList(body_obj, u"loaders"_s, getModLoaderStrings(loaders));

    QStringList game_versions;
    for (const auto& version : versions)
    {
        game_versions.append(version.toString());
    }
    Json::writeStringList(body_obj, u"game_versions"_s, game_versions);

    const QJsonDocument body(body_obj);
    const auto body_raw = body.toJson();

    net_job->addNetAction(Net::Upload::makeByteArray(
        QUrl(apiRoot() + u"/version_files/update"_s), std::move(response),
        body_raw));

    return net_job;
}

NetJob::Ptr ModrinthAPI::getVersion(const QString& id,
                                    QByteArray* response) const
{
    auto net_job = makeUniqueQObjectPtr<NetJob>(
        u"Modrinth::GetVersion(%1)"_s.arg(id), APPLICATION->network());

    net_job->addNetAction(Net::Download::makeByteArray(
        QUrl(apiRoot() + u"/version/"_s + id), response));

    return net_job;
}

NetJob::Ptr ModrinthAPI::getCurrentUser(QByteArray* response) const
{
    auto net_job = makeUniqueQObjectPtr<NetJob>(
        u"Modrinth::GetCurrentUser"_s, APPLICATION->network());

    net_job->addNetAction(
        Net::Download::makeByteArray(QUrl(apiRoot() + u"/user"_s), response));

    return net_job;
}

NetJob::Ptr ModrinthAPI::getUserProjects(const QString& user,
                                         QByteArray* response) const
{
    auto net_job = makeUniqueQObjectPtr<NetJob>(
        u"Modrinth::GetUserProjects(%1)"_s.arg(user),
        APPLICATION->network());

    net_job->addNetAction(Net::Download::makeByteArray(
        QUrl(apiRoot() + u"/user/"_s + user + u"/projects"_s), response));

    return net_job;
}

QString ModrinthAPI::projectReference(const QString& text) const
{
    const auto trimmed = text.trimmed();
    if (trimmed.isEmpty() || trimmed.contains(u' '))
    {
        return {};
    }

    // A link to a project on this source's website or API, like
    // https://modrinth.com/mod/sodium
    const QUrl url(trimmed, QUrl::StrictMode);
    if (url.isValid() && !url.scheme().isEmpty() && !url.host().isEmpty())
    {
        const auto host = url.host().toLower();
        if (host != QUrl(websiteRoot()).host().toLower() &&
            host != QUrl(apiRoot()).host().toLower())
        {
            return {};
        }

        static const QStringList project_paths{
            u"project"_s,      u"mod"_s,    u"modpack"_s, u"plugin"_s,
            u"resourcepack"_s, u"shader"_s, u"datapack"_s};
        const auto parts = url.path().split(u'/', Qt::SkipEmptyParts);
        for (int i = 0; i + 1 < parts.size(); i++)
        {
            if (project_paths.contains(parts.at(i)))
            {
                return parts.at(i + 1);
            }
        }
        return {};
    }

    // Modrinth's rules for slugs, which also fit IDs
    static const QRegularExpression slug(
        QRegularExpression::anchoredPattern(uR"([\w!@$()`.+,"\-']{3,64})"_s));
    return slug.match(trimmed).hasMatch() ? trimmed : QString();
}

NetJob::Ptr ModrinthAPI::getProjects(QStringList ids,
                                     QByteArray* response) const
{
    auto net_job = makeUniqueQObjectPtr<NetJob>(u"Modrinth::GetProjects"_s,
                                                APPLICATION->network());
    const auto search_url = getMultipleModInfoURL(ids);

    net_job->addNetAction(
        Net::Download::makeByteArray(QUrl(search_url), response));

    return net_job;
}
