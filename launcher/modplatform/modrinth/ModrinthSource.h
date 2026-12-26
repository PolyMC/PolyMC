// SPDX-License-Identifier: GPL-3.0-only

#pragma once

#include <QList>
#include <QString>
#include <QStringView>

#include <optional>

class QIcon;
class QUrl;

namespace Modrinth
{

// A site serving the Modrinth API: official Modrinth, or a Modrinth-compatible
// one such as a self-hosted Labrinth. Project and version IDs only mean
// something within the source they came from.
struct Source
{
    QString name;
    // Versioned API root, like https://api.modrinth.com/v2. Empty means
    // official Modrinth.
    QString api_url;
    // Empty means the scheme and host of the API URL
    QString website_url;
    // Lets the API show private projects, like drafts. Only ever sent to the
    // API URL. Empty for none.
    QString token;

    bool isOfficial() const
    {
        return api_url.isEmpty();
    }

    QString displayName() const;
    QString websiteRoot() const;

    // Short and stable, used in page IDs and cache entry names
    QString key() const;
    // Keeps cached files of projects with the same ID on different sources
    // apart
    QString cacheName(const QString& id) const;
};

// Trims whitespace and trailing slashes so equal URLs compare equal
QString normalizeApiUrl(QStringView url);

// The Modrinth-compatible sources the user added, without official Modrinth
QList<Source> customSources();
void setCustomSources(const QList<Source>& sources);

// Official Modrinth, with its token if one is set
Source officialSource();

// Official Modrinth first, then the custom sources
QList<Source> allSources();

// The source with this API URL, if it is configured. An empty URL is
// official Modrinth.
std::optional<Source> findSource(QStringView url);

// The configured Modrinth-compatible source whose API or website is on the
// host of this URL, if there is one. Never official Modrinth.
std::optional<Source> findSourceByHost(const QUrl& url);

// The token to send with a request to this URL: the one of the Modrinth
// source whose API it goes to, if that source has one. Empty otherwise.
QString tokenFor(const QUrl& url);

// The icon the source's website declares, once fetchSourceIcon() got it, a
// generic one before that
QIcon sourceIcon(const Source& source);
// Downloads and caches the icon the source's website declares. Without
// refresh, only when it isn't cached and wasn't tried yet this session.
void fetchSourceIcon(const Source& source, bool refresh = false);

}  // namespace Modrinth

Q_DECLARE_TYPEINFO(Modrinth::Source, Q_RELOCATABLE_TYPE);
