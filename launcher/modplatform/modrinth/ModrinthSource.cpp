// SPDX-License-Identifier: GPL-3.0-only

#include "ModrinthSource.h"

#include <QByteArray>
#include <QCryptographicHash>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QMutex>
#include <QMutexLocker>
#include <QUrl>

#include "BuildConfig.h"
#include "FileSystem.h"
#include "LauncherServices.h"
#include "net/HttpMetaCache.h"
#include "settings/SettingsObject.h"

using namespace Qt::StringLiterals;

namespace Modrinth
{

QString Source::displayName() const
{
    if (!name.isEmpty())
    {
        return name;
    }
    if (isOfficial())
    {
        return u"Modrinth"_s;
    }
    return QUrl(api_url).host();
}

QString Source::websiteRoot() const
{
    if (isOfficial())
    {
        return u"https://modrinth.com"_s;
    }
    if (!website_url.isEmpty())
    {
        return normalizeApiUrl(website_url);
    }

    const QUrl api(api_url);
    return api
        .adjusted(QUrl::RemovePath | QUrl::RemoveQuery | QUrl::RemoveFragment |
                  QUrl::RemoveUserInfo)
        .toString();
}

QString Source::key() const
{
    if (isOfficial())
    {
        return u"modrinth"_s;
    }

    // No dots, cache entry names are cut at the first one
    const auto hash =
        QCryptographicHash::hash(api_url.toUtf8(), QCryptographicHash::Sha1);
    return u"modrinth-"_s + QString::fromLatin1(hash.toHex().left(12));
}

QString Source::cacheName(const QString& id) const
{
    if (isOfficial())
    {
        return id;
    }
    return key() + u"-"_s + id;
}

QString normalizeApiUrl(QStringView url)
{
    QStringView normalized = url.trimmed();
    while (normalized.endsWith(u'/'))
    {
        normalized.chop(1);
    }
    return normalized.toString();
}

namespace
{
bool isOfficialApiUrl(QStringView url)
{
    return url.isEmpty() ||
           url == normalizeApiUrl(QString::fromUtf8(BuildConfig.MODRINTH_PROD_URL));
}

int modrinthDefaultPort(const QUrl& url)
{
    return url.scheme().compare("https"_L1, Qt::CaseInsensitive) == 0 ? 443
                                                                      : 80;
}

// Whether the URL is on the same scheme, host and port as the API root, and
// under its path. Files of a source served elsewhere, even on the same host,
// don't get its token.
bool isUnderModrinthApiRoot(const QUrl& url, const QString& root)
{
    const QUrl api(root);
    if (!url.isValid() || !api.isValid() || api.scheme().isEmpty() ||
        api.host().isEmpty())
    {
        return false;
    }

    if (url.scheme().compare(api.scheme(), Qt::CaseInsensitive) != 0 ||
        url.host().compare(api.host(), Qt::CaseInsensitive) != 0 ||
        url.port(modrinthDefaultPort(url)) !=
            api.port(modrinthDefaultPort(api)))
    {
        return false;
    }

    auto api_path = api.adjusted(QUrl::NormalizePathSegments).path();
    while (api_path.endsWith(u'/'))
    {
        api_path.chop(1);
    }
    const auto url_path = url.adjusted(QUrl::NormalizePathSegments).path();
    return api_path.isEmpty() || url_path == api_path ||
           url_path.startsWith(api_path + u'/');
}

QList<Source> parseCustomSources(const QString& json)
{
    QList<Source> sources;

    const auto doc = QJsonDocument::fromJson(json.toUtf8());
    const auto array = doc.array();
    for (const auto& value : array)
    {
        const auto obj = value.toObject();

        Source source;
        source.name = obj.value("name"_L1).toString().trimmed();
        source.api_url = normalizeApiUrl(obj.value("api_url"_L1).toString());
        source.website_url =
            normalizeApiUrl(obj.value("website_url"_L1).toString());
        source.token = obj.value("token"_L1).toString().trimmed();

        // Official Modrinth is always there, don't list it twice
        if (isOfficialApiUrl(source.api_url))
        {
            continue;
        }
        sources.append(source);
    }

    return sources;
}
}  // namespace

QList<Source> customSources()
{
    // Every request asks for the token to send, so only parse the setting
    // again when it changes
    static QMutex mutex;
    static QString cached_json;
    static QList<Source> cached_sources;

    const auto json =
        LAUNCHER_SERVICES->settings()->get(u"ModrinthSources"_s).toString();

    QMutexLocker locker(&mutex);
    if (cached_json.isNull() || json != cached_json)
    {
        cached_sources = parseCustomSources(json);
        cached_json = json;
    }
    return cached_sources;
}

void setCustomSources(const QList<Source>& sources)
{
    QJsonArray array;
    for (const auto& source : sources)
    {
        QJsonObject obj;
        obj.insert(u"name"_s, source.name);
        obj.insert(u"api_url"_s, normalizeApiUrl(source.api_url));
        obj.insert(u"website_url"_s, normalizeApiUrl(source.website_url));
        if (!source.token.isEmpty())
        {
            obj.insert(u"token"_s, source.token);
        }
        array.append(obj);
    }

    LAUNCHER_SERVICES->settings()->set(
        u"ModrinthSources"_s,
        QString::fromUtf8(QJsonDocument(array).toJson(QJsonDocument::Compact)));
}

Source officialSource()
{
    Source source;
    source.token =
        LAUNCHER_SERVICES->settings()->get(u"ModrinthToken"_s).toString().trimmed();
    return source;
}

QList<Source> allSources()
{
    QList<Source> sources{officialSource()};
    sources.append(customSources());
    return sources;
}

std::optional<Source> findSource(QStringView url)
{
    const auto normalized = normalizeApiUrl(url);
    if (isOfficialApiUrl(normalized))
    {
        return officialSource();
    }

    for (const auto& source : customSources())
    {
        if (source.api_url == normalized)
        {
            return source;
        }
    }

    return {};
}

std::optional<Source> findSourceByHost(const QUrl& url)
{
    const auto host = url.host().toLower();
    if (host.isEmpty())
    {
        return {};
    }

    for (const auto& source : customSources())
    {
        if (QUrl(source.api_url).host().toLower() == host ||
            QUrl(source.websiteRoot()).host().toLower() == host)
        {
            return source;
        }
    }

    return {};
}

QString tokenFor(const QUrl& url)
{
    for (const auto& source : allSources())
    {
        if (!source.token.isEmpty() &&
            isUnderModrinthApiRoot(url, source.isOfficial()
                                            ? QString::fromUtf8(BuildConfig.MODRINTH_PROD_URL)
                                            : source.api_url))
        {
            return source.token;
        }
    }
    return {};
}

QString sourceIconPath(const Source& source)
{
    return FS::pathCombine(
        LAUNCHER_SERVICES->metacache()->getBasePath(u"general"_s),
        u"modrinth_sources"_s, source.key() + u".png"_s);
}

}  // namespace Modrinth
