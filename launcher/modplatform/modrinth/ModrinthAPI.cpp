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
                                         QString hash_format,
                                         QByteArray* response)
{
    auto netJob = makeUniqueQObjectPtr<NetJob>(
        u"Modrinth::GetCurrentVersions"_s, APPLICATION->network());

    QJsonObject body_obj;

    Json::writeStringList(body_obj, u"hashes"_s, hashes);
    Json::writeString(body_obj, u"algorithm"_s, hash_format);

    QJsonDocument body(body_obj);
    auto body_raw = body.toJson();

    netJob->addNetAction(Net::Upload::makeByteArray(
        QUrl(apiRoot() + u"/version_files"_s), response, body_raw));

    return netJob;
}

NetJob::Ptr ModrinthAPI::latestVersions(const QStringList& hashes,
                                        QString hash_format,
                                        std::list<Version> mcVersions,
                                        ModLoaderTypes loaders,
                                        std::shared_ptr<QByteArray> response)
{
    auto netJob = makeUniqueQObjectPtr<NetJob>(
        u"Modrinth::GetLatestVersions"_s, APPLICATION->network());

    QJsonObject body_obj;

    Json::writeStringList(body_obj, u"hashes"_s, hashes);
    Json::writeString(body_obj, u"algorithm"_s, hash_format);

    Json::writeStringList(body_obj, u"loaders"_s, getModLoaderStrings(loaders));

    QStringList game_versions;
    for (auto& ver : mcVersions)
    {
        game_versions.append(ver.toString());
    }
    Json::writeStringList(body_obj, u"game_versions"_s, game_versions);

    QJsonDocument body(body_obj);
    auto body_raw = body.toJson();

    netJob->addNetAction(Net::Upload::makeByteArray(
        QUrl(apiRoot() + u"/version_files/update"_s), std::move(response),
        body_raw));

    return netJob;
}

NetJob::Ptr ModrinthAPI::getVersion(const QString& id,
                                    QByteArray* response) const
{
    auto netJob = makeUniqueQObjectPtr<NetJob>(
        u"Modrinth::GetVersion(%1)"_s.arg(id), APPLICATION->network());

    netJob->addNetAction(Net::Download::makeByteArray(
        QUrl(apiRoot() + u"/version/"_s + id), response));

    return netJob;
}

NetJob::Ptr ModrinthAPI::getCurrentUser(QByteArray* response) const
{
    auto netJob = makeUniqueQObjectPtr<NetJob>(
        u"Modrinth::GetCurrentUser"_s, APPLICATION->network());

    netJob->addNetAction(
        Net::Download::makeByteArray(QUrl(apiRoot() + u"/user"_s), response));

    return netJob;
}

NetJob::Ptr ModrinthAPI::getUserProjects(const QString& user,
                                         QByteArray* response) const
{
    auto netJob = makeUniqueQObjectPtr<NetJob>(
        u"Modrinth::GetUserProjects(%1)"_s.arg(user),
        APPLICATION->network());

    netJob->addNetAction(Net::Download::makeByteArray(
        QUrl(apiRoot() + u"/user/"_s + user + u"/projects"_s), response));

    return netJob;
}

QString ModrinthAPI::projectReference(const QString& text) const
{
    auto trimmed = text.trimmed();
    if (trimmed.isEmpty() || trimmed.contains(u' '))
    {
        return {};
    }

    // A link to a project on this source's website or API, like
    // https://modrinth.com/mod/sodium
    QUrl url(trimmed, QUrl::StrictMode);
    if (url.isValid() && !url.scheme().isEmpty() && !url.host().isEmpty())
    {
        auto host = url.host().toLower();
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

NetJob::Ptr ModrinthAPI::getProjects(QStringList addonIds,
                                     QByteArray* response) const
{
    auto netJob = makeUniqueQObjectPtr<NetJob>(u"Modrinth::GetProjects"_s,
                                               APPLICATION->network());
    auto searchUrl = getMultipleModInfoURL(addonIds);

    netJob->addNetAction(
        Net::Download::makeByteArray(QUrl(searchUrl), response));

    return netJob;
}
