#include "ModrinthAPI.h"

#include <QDebug>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRegularExpression>
#include <QStringList>
#include <QUrl>

#include <array>
#include <memory>
#include <utility>

#include "Application.h"
#include "BuildConfig.h"
#include "Json.h"
#include "Logging.h"
#include "net/Download.h"
#include "net/Upload.h"

using namespace Qt::StringLiterals;

ModrinthAPI::ModrinthAPI(Modrinth::Source source) : m_source(std::move(source))
{
}

QString ModrinthAPI::apiRoot() const
{
    // Read here instead of stored, static ModrinthAPI objects can be
    // created before BuildConfig
    if (m_source.isOfficial())
    {
        return BuildConfig.MODRINTH_PROD_URL;
    }
    return m_source.api_url;
}

QString ModrinthAPI::websiteRoot() const
{
    return m_source.websiteRoot();
}

QString ModrinthAPI::getAuthorURL(const QString& name) const
{
    return websiteRoot() + u"/user/"_s + name;
}

QString ModrinthAPI::getProjectType(ResourceType type)
{
    switch (type)
    {
        case ResourcePack:
            return u"resourcepack"_s;
        case ShaderPack:
            return u"shader"_s;
        case DataPack:
            return u"datapack"_s;
        default:
            return u"mod"_s;
    }
}

QStringList ModrinthAPI::getModLoaderStrings(ModLoaderTypes types)
{
    QStringList loaders;
    for (const auto loader : {Forge, NeoForge, Fabric, Quilt})
    {
        if ((types & loader) || types == Unspecified)
        {
            loaders << ModAPI::getModLoaderString(loader);
        }
    }
    if ((types & Quilt) && (~types & Fabric))
    {
        // Add Fabric if Quilt is in use, if Fabric isn't already there
        loaders << ModAPI::getModLoaderString(Fabric);
    }
    return loaders;
}

QString ModrinthAPI::getModLoaderFilters(ModLoaderTypes types)
{
    QStringList filters;
    for (const auto& loader : getModLoaderStrings(types))
    {
        filters << u"\"categories:%1\""_s.arg(loader);
    }
    return filters.join(u',');
}

QString ModrinthAPI::getProjectTypeFacets(ResourceType type)
{
    const auto project_type = getProjectType(type);
    if (type == DataPack)
    {
        return u"[\"all_project_types:%1\"]"_s.arg(project_type);
    }
    return u"[\"project_type:%1\"]"_s.arg(project_type);
}

QString ModrinthAPI::getModSearchURL(SearchArgs& args) const
{
    if (args.type == Mod && !validateModLoaders(args.loaders))
    {
        qCWarning(lcModPlatform)
            << "Modrinth only have Forge, NeoForge and Fabric-compatible mods!";
        return u""_s;
    }

    const auto offset = QString::number(args.offset);
    const auto filter =
        args.type == Mod ? u"[%1],"_s.arg(getModLoaderFilters(args.loaders))
                         : QString();
    const auto type_facets = getProjectTypeFacets(args.type);
    // Characters like & or # in the search would otherwise end the
    // parameter early
    const auto search = QString::fromUtf8(QUrl::toPercentEncoding(args.search));

    return QString(apiRoot() +
                   u"/search?offset=%1&limit=25&query=%2&index=%3&facets=[%4%5%6]"_s)
        .arg(offset, search, args.sorting, filter,
             getGameVersionsArray(args.versions), type_facets);
}

QString ModrinthAPI::getModInfoURL(QString& id) const
{
    return apiRoot() + u"/project/"_s + id;
}

QString ModrinthAPI::getMultipleModInfoURL(const QStringList& ids) const
{
    if (ids.isEmpty())
    {
        return apiRoot() + u"/projects?ids=[]"_s;
    }
    return apiRoot() + u"/projects?ids=[\"%1\"]"_s.arg(ids.join(u"\",\""_s));
}

QString ModrinthAPI::getVersionsURL(VersionSearchArgs& args) const
{
    const auto loaders =
        args.type == Mod
            ? u"&loaders=[\"%1\"]"_s.arg(
                  getModLoaderStrings(args.loaders).join(u"\",\""_s))
            : QString();
    return QString(apiRoot() + u"/project/%1/version?game_versions=[%2]%3"_s)
        .arg(args.addonId, getGameVersionsString(args.mcVersions), loaders);
}

QString ModrinthAPI::getGameVersionsArray(
    const std::list<Version>& versions) const
{
    if (versions.empty())
    {
        return {};
    }

    QString result;
    for (const auto& version : versions)
    {
        result += u"\"versions:%1\","_s.arg(version.toString());
    }
    result.chop(1);  // remove last comma
    return u"[%1],"_s.arg(result);
}

bool ModrinthAPI::validateModLoaders(ModLoaderTypes loaders) const
{
    return (loaders == Unspecified) ||
           (loaders & (Forge | NeoForge | Fabric | Quilt));
}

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
    const QStringView trimmed = QStringView(text).trimmed();
    if (trimmed.isEmpty() || trimmed.contains(u' '))
    {
        return {};
    }

    // A link to a project on this source's website or API, like
    // https://modrinth.com/mod/sodium
    const QUrl url(trimmed.toString(), QUrl::StrictMode);
    if (url.isValid() && !url.scheme().isEmpty() && !url.host().isEmpty())
    {
        const auto host = url.host().toLower();
        if (host != QUrl(websiteRoot()).host().toLower() &&
            host != QUrl(apiRoot()).host().toLower())
        {
            return {};
        }

        constexpr std::array<QLatin1StringView, 7> k_project_paths = {
            "project"_L1,      "mod"_L1,    "modpack"_L1, "plugin"_L1,
            "resourcepack"_L1, "shader"_L1, "datapack"_L1};
        const QString url_path = url.path();
        bool take_next = false;
        for (const QStringView part :
             QStringView(url_path).tokenize(u'/', Qt::SkipEmptyParts))
        {
            if (take_next)
            {
                return part.toString();
            }
            for (const QLatin1StringView kind : k_project_paths)
            {
                if (part == kind)
                {
                    take_next = true;
                    break;
                }
            }
        }
        return {};
    }

    // Modrinth's rules for slugs, which also fit IDs
    static const QRegularExpression slug(
        QRegularExpression::anchoredPattern(uR"([\w!@$()`.+,"\-']{3,64})"_s));
    return slug.matchView(trimmed).hasMatch() ? trimmed.toString() : QString();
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
