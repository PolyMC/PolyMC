// SPDX-License-Identifier: GPL-3.0-only

#include "ModrinthSource.h"
#include "Logging.h"

#include <QByteArray>
#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDebug>
#include <QFile>
#include <QHash>
#include <QIcon>
#include <QImage>
#include <QImageReader>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QMutex>
#include <QMutexLocker>
#include <QObject>
#include <QRegularExpression>
#include <QSet>
#include <QSize>
#include <QUrl>
#include <QUuid>

#include <memory>
#include <utility>

#include "LauncherServices.h"
#include <QCoreApplication>
#include "BuildConfig.h"
#include "FileSystem.h"
#include "net/Request.h"
#include "net/HttpMetaCache.h"
#include "net/NetJob.h"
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
           url == normalizeApiUrl(BuildConfig.MODRINTH_PROD_URL);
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

QString modrinthSourceIconPath(const Source& source)
{
    return FS::pathCombine(LAUNCHER_SERVICES->metacache()->getBasePath(u"general"_s),
                           u"modrinth_sources"_s, source.key() + u".png"_s);
}

bool g_loaded_source_icons_cleanup_registered = false;

void clearLoadedSourceIcons();

// The cached icons already loaded, by source key. Mod lists ask for them
// every time they're drawn.
QHash<QString, QIcon>& loadedSourceIcons()
{
    static QHash<QString, QIcon> icons;
    if (!g_loaded_source_icons_cleanup_registered)
    {
        g_loaded_source_icons_cleanup_registered = true;
        qAddPostRoutine(clearLoadedSourceIcons);
    }
    return icons;
}

void clearLoadedSourceIcons()
{
    loadedSourceIcons().clear();
    g_loaded_source_icons_cleanup_registered = false;
}

// Finds the icon a source's website declares and caches it as a PNG. Labrinth
// front ends often still serve Modrinth's own favicon.ico, so only icons the
// page links to are used.
class ModrinthSourceIconFetcher : public QObject
{
public:
    explicit ModrinthSourceIconFetcher(Source source)
        : QObject(QCoreApplication::instance()), m_source(std::move(source))
    {
    }

    ~ModrinthSourceIconFetcher() override
    {
        if (m_page_job)
        {
            m_page_job->disconnect(this);
            if (m_page_job->isRunning())
            {
                m_page_job->abort();
            }
            m_page_job.reset();
        }
        if (m_icon_job)
        {
            m_icon_job->disconnect(this);
            if (m_icon_job->isRunning())
            {
                m_icon_job->abort();
            }
            m_icon_job.reset();
        }
        if (!m_download_path.isEmpty())
        {
            QFile::remove(m_download_path);
        }
    }

    void start()
    {
        m_page_job.reset(
            new NetJob(u"Modrinth source page"_s, LAUNCHER_SERVICES->network()));
        m_page_job->addNetAction(Net::Request::makeByteArray(
            QUrl(m_source.websiteRoot() + u"/"_s)));
        connect(m_page_job.get(), &NetJob::finished, this,
                &ModrinthSourceIconFetcher::onPageFinished);
        m_page_job->start();
    }

private:
    void onPageFinished()
    {
        if (!m_page_job->wasSuccessful())
        {
            deleteLater();
            return;
        }

        const auto url = declaredIconUrl();
        if (!url.isValid())
        {
            deleteLater();
            return;
        }

        m_download_path = modrinthSourceIconPath(m_source) + u"."_s +
                          QUuid::createUuid().toString(QUuid::Id128) +
                          u".download"_s;
        m_icon_job.reset(
            new NetJob(u"Modrinth source icon"_s, LAUNCHER_SERVICES->network()));
        m_icon_job->addNetAction(Net::Request::makeFile(url, m_download_path));
        connect(m_icon_job.get(), &NetJob::finished, this,
                &ModrinthSourceIconFetcher::onIconFinished);
        m_icon_job->start();
    }

    void onIconFinished()
    {
        if (m_icon_job->wasSuccessful())
        {
            QImageReader reader(m_download_path);
            reader.setDecideFormatFromContent(true);
            // SVGs would otherwise be drawn at whatever size they declare
            if (reader.canRead() && reader.format().startsWith("svg"))
            {
                reader.setScaledSize(QSize(64, 64));
            }

            auto image = reader.read();
            if (image.isNull())
            {
                qCWarning(lcModPlatform) << "The icon of the Modrinth source"
                           << m_source.displayName() << "isn't an image";
            }
            else
            {
                if (image.width() > 64 || image.height() > 64)
                {
                    image = image.scaled(64, 64, Qt::KeepAspectRatio,
                                         Qt::SmoothTransformation);
                }
                const QString icon_path = modrinthSourceIconPath(m_source);
                FS::ensureFilePathExists(icon_path);
                image.save(icon_path, "PNG");
                loadedSourceIcons().remove(m_source.key());
            }
        }

        QFile::remove(m_download_path);
        m_download_path.clear();
        deleteLater();
    }

    QUrl declaredIconUrl() const
    {
        static const QRegularExpression link_tag(
            uR"(<link\b[^>]*>)"_s, QRegularExpression::CaseInsensitiveOption);
        static const QRegularExpression rel_attribute(
            uR"(\brel\s*=\s*["']([^"']*)["'])"_s,
            QRegularExpression::CaseInsensitiveOption);
        static const QRegularExpression href_attribute(
            uR"(\bhref\s*=\s*["']([^"']*)["'])"_s,
            QRegularExpression::CaseInsensitiveOption);

        const QUrl page_url(m_source.websiteRoot() + u"/"_s);
        QUrl best;
        int best_rank = 0;

        const QString page_html = QString::fromUtf8(m_page_job->response());
        auto tags = link_tag.globalMatchView(page_html);
        while (tags.hasNext())
        {
            const QStringView tag = tags.next().capturedView(0);
            const QStringView rel_attr =
                rel_attribute.matchView(tag).capturedView(1);
            const QStringView href =
                href_attribute.matchView(tag).capturedView(1);
            if (href.isEmpty())
            {
                continue;
            }

            // Plain icons are meant for small sizes like ours, apple-touch-icon
            // is a large one for phones
            int rank = 0;
            for (const QStringView rel :
                 rel_attr.tokenize(u' ', Qt::SkipEmptyParts))
            {
                if (rel.compare("icon"_L1, Qt::CaseInsensitive) == 0)
                {
                    rank = 2;
                    break;
                }
                if (rel.compare("apple-touch-icon"_L1, Qt::CaseInsensitive) ==
                    0)
                {
                    rank = 1;
                }
            }

            if (rank > best_rank)
            {
                const auto candidate = page_url.resolved(QUrl(href.toString()));
                const auto scheme = candidate.scheme();
                if (!candidate.isValid() ||
                    (scheme.compare("http"_L1, Qt::CaseInsensitive) != 0 &&
                     scheme.compare("https"_L1, Qt::CaseInsensitive) != 0))
                {
                    continue;
                }
                best_rank = rank;
                best = candidate;
            }
        }

        return best;
    }

    Source m_source;
    NetJob::Ptr m_page_job;
    NetJob::Ptr m_icon_job;
    QString m_download_path;
};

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
                                            ? BuildConfig.MODRINTH_PROD_URL
                                            : source.api_url))
        {
            return source.token;
        }
    }
    return {};
}

QIcon sourceIcon(const Source& source)
{
    if (source.isOfficial())
    {
        return LAUNCHER_SERVICES->getThemedIcon(u"modrinth"_s);
    }

    auto& loaded = loadedSourceIcons();
    const auto cached = loaded.constFind(source.key());
    if (cached != loaded.constEnd())
    {
        return *cached;
    }

    const auto path = modrinthSourceIconPath(source);
    if (QFile::exists(path))
    {
        const QIcon icon(path);
        if (!icon.isNull())
        {
            loaded.insert(source.key(), icon);
            return icon;
        }
    }

    // Not Modrinth's icon, so the source can't be mistaken for it
    return LAUNCHER_SERVICES->getThemedIcon(u"worlds"_s);
}

void fetchSourceIcon(const Source& source, bool refresh)
{
    if (source.isOfficial())
    {
        return;
    }

    // Pages pick the icon up the next time they're made, so trying once per
    // session is enough
    static QSet<QString> tried;
    if (!refresh && (tried.contains(source.key()) ||
                     QFile::exists(modrinthSourceIconPath(source))))
    {
        return;
    }
    tried.insert(source.key());

    auto* fetcher = new ModrinthSourceIconFetcher(source);
    fetcher->start();
}

}  // namespace Modrinth
