#include "ModrinthAPI.h"

#include <QDebug>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonParseError>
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

QString ModrinthAPI::mapMCVersion(const Version& version)
{
    QString text = version.toString();
    if (text.contains(" Pre-Release "_L1))
    {
        text.replace(" Pre-Release "_L1, "-pre"_L1);
    }
    text.replace(u' ', u'-');
    return text;
}

bool ModrinthAPI::supportsModLoader(ModLoaderType type) const noexcept
{
    switch (type)
    {
        case NeoForge:
        case Forge:
        case LiteLoader:
        case Fabric:
        case Quilt:
        case Babric:
        case BTABabric:
        case LegacyFabric:
        case Ornithe:
        case Rift:
            return true;
        default:
            return false;
    }
}

QStringList ModrinthAPI::getModLoaderStrings(ModLoaderTypes types)
{
    QStringList loaders;
    if (types == Unspecified)
    {
        return loaders;
    }

    for (const auto loader : ModAPI::allModLoaders())
    {
        if (types & loader)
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

QString ModrinthAPI::getSideFilters(ModPlatform::Side side)
{
    switch (side)
    {
        case ModPlatform::Side::ClientSide:
            return u"\"environment:client_only\","
                    "\"environment:client_only_server_optional\","
                    "\"environment:singleplayer_only\","
                    "\"environment:client_or_server\","
                    "\"environment:client_or_server_prefers_both\""_s;
        case ModPlatform::Side::ServerSide:
            return u"\"environment:server_only\","
                    "\"environment:server_only_client_optional\","
                    "\"environment:dedicated_server_only\","
                    "\"environment:client_or_server\","
                    "\"environment:client_or_server_prefers_both\""_s;
        case ModPlatform::Side::UniversalSide:
            return u"\"environment:client_and_server\","
                    "\"environment:client_or_server_prefers_both\""_s;
        case ModPlatform::Side::NoSide:
            break;
    }
    return {};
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

QString ModrinthAPI::buildFacets(const SearchArgs& args)
{
    QStringList facets;

    if (args.type == Mod && args.loaders != Unspecified)
    {
        const auto loaders = getModLoaderFilters(args.loaders);
        if (!loaders.isEmpty())
        {
            facets.append(u"[%1]"_s.arg(loaders));
        }
    }

    if (!args.versions.empty())
    {
        QStringList version_entries;
        version_entries.reserve(static_cast<qsizetype>(args.versions.size()));
        for (const auto& version : args.versions)
        {
            version_entries.append(
                u"\"versions:%1\""_s.arg(mapMCVersion(version)));
        }
        facets.append(u"[%1]"_s.arg(version_entries.join(u',')));
    }

    if (args.side != ModPlatform::Side::NoSide)
    {
        const auto side_filters = getSideFilters(args.side);
        if (!side_filters.isEmpty())
        {
            facets.append(u"[%1]"_s.arg(side_filters));
        }
    }

    for (const auto& category : args.category_ids)
    {
        if (!category.isEmpty())
        {
            facets.append(u"[\"categories:%1\"]"_s.arg(category));
        }
    }

    if (args.open_source)
    {
        facets.append(u"[\"open_source:true\"]"_s);
    }

    facets.append(getProjectTypeFacets(args.type));
    return u"[%1]"_s.arg(facets.join(u','));
}

QString ModrinthAPI::getModSearchURL(SearchArgs& args) const
{
    if (args.type == Mod && !validateModLoaders(args.loaders))
    {
        qCWarning(lcModPlatform)
            << "Modrinth does not support the requested mod loader!";
        return u""_s;
    }

    const auto offset = QString::number(args.offset);
    const auto facets = buildFacets(args);
    // Characters like & or # in the search would otherwise end the
    // parameter early
    const auto search = QString::fromUtf8(QUrl::toPercentEncoding(args.search));

    return QString(apiRoot() +
                   u"/search?offset=%1&limit=25&query=%2&index=%3&facets=%4"_s)
        .arg(offset, search, args.sorting, facets);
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
    QStringList params;
    if (!args.mcVersions.empty())
    {
        QStringList mapped_versions;
        mapped_versions.reserve(
            static_cast<qsizetype>(args.mcVersions.size()));
        for (const auto& version : args.mcVersions)
        {
            mapped_versions.append(
                u"\"%1\""_s.arg(mapMCVersion(version)));
        }
        params.append(
            u"game_versions=[%1]"_s.arg(mapped_versions.join(u',')));
    }
    if (args.type == Mod && args.loaders != Unspecified)
    {
        const auto loader_strings = getModLoaderStrings(args.loaders);
        if (!loader_strings.isEmpty())
        {
            params.append(
                u"loaders=[\"%1\"]"_s.arg(loader_strings.join(u"\",\""_s)));
        }
    }

    const QString query =
        params.isEmpty() ? QString() : u"?"_s + params.join(u'&');
    return apiRoot() + u"/project/"_s + args.addonId + u"/version"_s + query;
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
        result += u"\"versions:%1\","_s.arg(mapMCVersion(version));
    }
    result.chop(1);  // remove last comma
    return u"[%1],"_s.arg(result);
}

bool ModrinthAPI::validateModLoaders(ModLoaderTypes loaders) const
{
    if (loaders == Unspecified)
    {
        return true;
    }
    for (const auto loader : ModAPI::allModLoaders())
    {
        if ((loaders & loader) && supportsModLoader(loader))
        {
            return true;
        }
    }
    return false;
}

NetJob::Ptr ModrinthAPI::getCategories(ResourceType /*type*/,
                                       QByteArray* response) const
{
    auto net_job = makeUniqueQObjectPtr<NetJob>(u"Modrinth::GetCategories"_s,
                                                APPLICATION->network());
    net_job->addNetAction(Net::Download::makeByteArray(
        QUrl(apiRoot() + u"/tag/category"_s), response));
    return net_job;
}

QList<ModPlatform::Category> ModrinthAPI::parseCategories(
    const QByteArray& response, ResourceType type) const
{
    QList<ModPlatform::Category> categories;
    QJsonParseError parse_error{};
    const QJsonDocument doc = QJsonDocument::fromJson(response, &parse_error);
    if (parse_error.error != QJsonParseError::NoError || !doc.isArray())
    {
        qCWarning(lcModPlatform)
            << "Error while parsing Modrinth categories:"
            << parse_error.errorString();
        return categories;
    }

    const QString target_type = getProjectType(type);
    const auto array = doc.array();
    for (const auto& value : array)
    {
        if (!value.isObject())
        {
            continue;
        }
        const auto obj = value.toObject();
        const QString name = Json::ensureString(obj, "name");
        const QString project_type = Json::ensureString(obj, "project_type");
        if (!name.isEmpty() && project_type == target_type)
        {
            categories.append({name, name});
        }
    }
    return categories;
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

    const auto loader_strings = getModLoaderStrings(loaders);
    if (!loader_strings.isEmpty())
    {
        Json::writeStringList(body_obj, u"loaders"_s, loader_strings);
    }

    if (!versions.empty())
    {
        QStringList game_versions;
        for (const auto& version : versions)
        {
            game_versions.append(mapMCVersion(version));
        }
        Json::writeStringList(body_obj, u"game_versions"_s, game_versions);
    }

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
