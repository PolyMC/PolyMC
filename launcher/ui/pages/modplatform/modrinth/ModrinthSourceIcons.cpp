// SPDX-License-Identifier: GPL-3.0-only
/*
 *  PolyMC - Minecraft Launcher
 *
 *  This program is free software: you can redistribute it and/or modify
 *  it under the terms of the GNU General Public License as published by
 *  the Free Software Foundation, version 3.
 *
 *  This program is distributed in the hope that it will be useful,
 *  but WITHOUT ANY WARRANTY; without even the implied warranty of
 *  MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 *  GNU General Public License for more details.
 *
 *  You should have received a copy of the GNU General Public License
 *  along with this program.  If not, see <https://www.gnu.org/licenses/>.
 */

#include "ModrinthSourceIcons.h"

#include "Application.h"
#include "FileSystem.h"
#include "Logging.h"
#include "net/NetJob.h"
#include "net/Request.h"

#include <QCoreApplication>
#include <QDebug>
#include <QFile>
#include <QHash>
#include <QIcon>
#include <QImage>
#include <QImageReader>
#include <QObject>
#include <QRegularExpression>
#include <QSet>
#include <QSize>
#include <QUrl>
#include <QUuid>

#include <utility>

using namespace Qt::StringLiterals;

namespace Modrinth
{

namespace
{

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
            new NetJob(u"Modrinth source page"_s, APPLICATION->network()));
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

        m_download_path = sourceIconPath(m_source) + u"."_s +
                          QUuid::createUuid().toString(QUuid::Id128) +
                          u".download"_s;
        m_icon_job.reset(
            new NetJob(u"Modrinth source icon"_s, APPLICATION->network()));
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
                                         << m_source.displayName()
                                         << "isn't an image";
            }
            else
            {
                if (image.width() > 64 || image.height() > 64)
                {
                    image = image.scaled(64, 64, Qt::KeepAspectRatio,
                                         Qt::SmoothTransformation);
                }
                const QString icon_path = sourceIconPath(m_source);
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

}  // namespace

QIcon sourceIcon(const Source& source)
{
    if (source.isOfficial())
    {
        return APPLICATION->getThemedIcon(u"modrinth"_s);
    }

    auto& loaded = loadedSourceIcons();
    const auto cached = loaded.constFind(source.key());
    if (cached != loaded.constEnd())
    {
        return *cached;
    }

    const auto path = sourceIconPath(source);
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
    return APPLICATION->getThemedIcon(u"worlds"_s);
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
                     QFile::exists(sourceIconPath(source))))
    {
        return;
    }
    tried.insert(source.key());

    auto* fetcher = new ModrinthSourceIconFetcher(source);
    fetcher->start();
}

}  // namespace Modrinth
