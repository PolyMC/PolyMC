#include "RemoteTextBrowser.h"
#include "Logging.h"

#include "Application.h"
#include "DesktopServices.h"
#include "net/Request.h"
#include "ui/themes/ThemeUtils.h"

#include <QCryptographicHash>
#include <QDebug>
#include <QFile>
#include <QImageReader>
#include <QLinearGradient>
#include <QPaintEvent>
#include <QPainter>
#include <QScrollBar>
#include <QTextBlock>
#include <QTextCursor>
#include <QTextDocument>
#include <QTextImageFormat>

#include <QSize>
#include <QTimer>
#include <QUrlQuery>

#include <utility>

using namespace Qt::StringLiterals;

namespace
{

// replaces the broken image icon before load
QImage makePlaceholderImage()
{
    QImage image(1, 1, QImage::Format_ARGB32);
    image.fill(Qt::transparent);
    return image;
}

QImage placeholderImage()
{
    static const QImage placeholder = makePlaceholderImage();
    return placeholder;
}

}  // namespace

RemoteTextBrowser::RemoteTextBrowser(QWidget* parent) : QTextBrowser(parent)
{
    resetDocument();

    setOpenLinks(false);
    connect(this, &QTextBrowser::anchorClicked, this,
            &RemoteTextBrowser::onAnchorClicked);
}

RemoteTextBrowser::~RemoteTextBrowser()
{
    cancelJobs();
}

void RemoteTextBrowser::setAmbientAccent(const QColor& accent)
{
    if (m_ambient_accent == accent)
    {
        return;
    }
    m_ambient_accent = accent;
    viewport()->update();
}

void RemoteTextBrowser::paintEvent(QPaintEvent* event)
{
    if (m_ambient_accent.isValid() && !ThemeUtils::isHighContrast())
    {
        const int scroll_y =
            verticalScrollBar() ? verticalScrollBar()->value() : 0;
        constexpr int wash_height = 64;
        const QRect wash_rect(0, -scroll_y, viewport()->width(), wash_height);
        if (wash_rect.intersects(event->rect()))
        {
            const bool dark = ThemeUtils::isDarkPalette(palette());
            QPainter painter(viewport());

            QColor top_color = m_ambient_accent;
            top_color.setAlpha(dark ? 20 : 14);
            QColor mid_color = m_ambient_accent;
            mid_color.setAlpha(dark ? 6 : 4);
            QColor bottom_color = m_ambient_accent;
            bottom_color.setAlpha(0);

            QLinearGradient gradient(wash_rect.topLeft(),
                                     wash_rect.bottomLeft());
            gradient.setColorAt(0.0, top_color);
            gradient.setColorAt(0.55, mid_color);
            gradient.setColorAt(1.0, bottom_color);
            painter.fillRect(wash_rect, gradient);
        }
    }
    QTextBrowser::paintEvent(event);
}

void RemoteTextBrowser::cancelJobs()
{
    const auto jobs = std::move(m_jobs);
    m_jobs.clear();
    m_pendingJobs.clear();

    for (const auto& job : jobs)
    {
        if (job)
        {
            disconnect(job, nullptr, this, nullptr);
            if (job->isRunning())
            {
                job->abort();
            }
        }
    }

    m_loading.clear();
    m_failed.clear();
    m_pendingImages.clear();
}

void RemoteTextBrowser::resetDocument()
{
    QTextDocument* old_doc = document();
    const bool owns_old_doc = old_doc && old_doc->parent() == this;
    auto* new_doc = new QTextDocument(this);
    if (old_doc)
    {
        new_doc->setDefaultFont(old_doc->defaultFont());
        new_doc->setDocumentMargin(old_doc->documentMargin());
    }
    new_doc->setDefaultStyleSheet(
        QStringLiteral("code { white-space: pre-wrap; }"));
    new_doc->setUndoRedoEnabled(false);
    setDocument(new_doc);
    if (owns_old_doc)
    {
        delete old_doc;
    }
}

void RemoteTextBrowser::clear()
{
    m_ambient_accent = QColor();
    cancelJobs();
    resetDocument();
}

void RemoteTextBrowser::onAnchorClicked(const QUrl& url)
{
    if (url.scheme().isEmpty() && url.path().endsWith("/linkout"_L1))
    {
        const QString raw_remote = QUrlQuery(url.query()).queryItemValue(
            u"remoteUrl"_s, QUrl::FullyDecoded);
        const QUrl target(QUrl::fromPercentEncoding(raw_remote.toUtf8()));
        if (target.isValid() && (target.scheme() == "http"_L1 ||
                                 target.scheme() == "https"_L1))
        {
            DesktopServices::openUrl(target);
        }
        return;
    }

    if (url.scheme() == "http"_L1 || url.scheme() == "https"_L1 ||
        url.scheme() == "mailto"_L1)
    {
        DesktopServices::openUrl(url);
    }
    else if (url.isRelative() && url.path().isEmpty() && url.hasFragment())
    {
        scrollToAnchor(url.fragment());
    }
}

void RemoteTextBrowser::applyLoadedImage(QUrl url, const QImage& image)
{
    if (image.isNull())
    {
        m_loading.remove(url);
        m_failed.insert(url);

        // don't render this image at all
        rerender(document(), url, QSize(0, 0));

        return;
    }

    // Keep url in m_loading until flushLoadedImages() registers it on the
    // document so repeated loadResource() calls (e.g. disk-cache hits during
    // setHtml() or duplicate <img> tags) do not re-decode the same image.
    m_loading.insert(url);

    const bool was_empty = m_pendingImages.isEmpty();
    m_pendingImages.append({std::move(url), image});
    if (was_empty)
    {
        QTimer::singleShot(0, this, &RemoteTextBrowser::flushLoadedImages);
    }

    viewport()->update();
}

void RemoteTextBrowser::flushLoadedImages()
{
    const auto pending = std::move(m_pendingImages);
    m_pendingImages.clear();
    for (const auto& item : pending)
    {
        addLoadedImage(item.url, item.image);
    }
}

void RemoteTextBrowser::addLoadedImage(const QUrl& url, const QImage& image)
{
    document()->addResource(QTextDocument::ImageResource, url, image);
    m_loading.remove(url);
    rerender(document(), url, image.size());
}

void RemoteTextBrowser::onImageDownloaded()
{
    auto it = m_pendingJobs.find(sender());
    if (it == m_pendingJobs.end())
    {
        return;
    }
    const PendingJob job = it.value();
    m_pendingJobs.erase(it);
    applyLoadedImage(job.url, loadScaled(job.entry->getFullPath()));
}

void RemoteTextBrowser::onImageDownloadFailed(const QString& reason)
{
    auto it = m_pendingJobs.find(sender());
    if (it == m_pendingJobs.end())
    {
        return;
    }
    const PendingJob job = it.value();
    m_pendingJobs.erase(it);
    qCDebug(lcLauncher) << "Failed to load image from" << job.url << "at"
             << job.entry->getFullPath() << "because:" << reason;

    applyLoadedImage(job.url, QImage{});
}

void RemoteTextBrowser::onJobDestroyed(QObject* object)
{
    m_pendingJobs.remove(object);
    for (qsizetype i = m_jobs.size() - 1; i >= 0; --i)
    {
        if (!m_jobs[i] || m_jobs[i] == object)
        {
            m_jobs.removeAt(i);
        }
    }
}

QVariant RemoteTextBrowser::loadResource(int type, const QUrl& url)
{
    if (type != QTextDocument::ImageResource ||
        (url.scheme() != "http"_L1 && url.scheme() != "https"_L1))
    {
        return {};
    }

    // do not attempt reload
    if (m_loading.contains(url) || m_failed.contains(url))
    {
        return placeholderImage();
    }

    const auto key = QString::fromLatin1(
        QCryptographicHash::hash(url.toString(QUrl::FullyEncoded).toUtf8(),
                                 QCryptographicHash::Sha1)
            .toHex());
    auto entry = APPLICATION->metacache()->resolveEntry(u"images"_s, key);

    // disk cache
    if (!entry->isStale() && QFile::exists(entry->getFullPath()))
    {
        const QImage image = loadScaled(entry->getFullPath());
        if (!image.isNull())
        {
            applyLoadedImage(url, image);
            return placeholderImage();
        }
    }

    auto* job =
        new NetJob(QStringLiteral("Download Image %1").arg(url.fileName()),
                   APPLICATION->network(), this);

    job->addNetAction(Net::Request::makeCached(url, entry));

    m_pendingJobs.insert(job, PendingJob{url, entry});

    connect(job, &NetJob::succeeded, this,
            &RemoteTextBrowser::onImageDownloaded);

    connect(job, &NetJob::failed, this,
            &RemoteTextBrowser::onImageDownloadFailed);

    connect(job, &QObject::destroyed, this,
            &RemoteTextBrowser::onJobDestroyed);

    connect(job, &NetJob::finished, job, &QObject::deleteLater);

    m_loading.insert(url);
    m_jobs.append(job);
    job->start();

    return placeholderImage();
}

void RemoteTextBrowser::setHtml(const QString& text)
{
    cancelJobs();
    resetDocument();

    if (text.isEmpty())
    {
        return;
    }

    QTextBrowser::setHtml(text);

    auto* doc = document();

    // collect image urls
    const auto fragments = collectFragments(doc);
    for (const auto& fragment : fragments)
    {
        if (fragment.url.scheme() != "http"_L1 &&
            fragment.url.scheme() != "https"_L1)
        {
            continue;
        }

        // prevent the images from rendering for now
        // this prevents e.g. gigantic images from taking up a bunch of blank
        // space
        auto format = fragment.fmt;
        format.setProperty(AuthorSize, QSizeF(qMax(qreal(0), format.width()),
                                              qMax(qreal(0), format.height())));
        applyFormat({0, 0}, true, doc, fragment.pos, format);

        loadResource(QTextDocument::ImageResource, fragment.url);
    }
}

void RemoteTextBrowser::rerender(QTextDocument* doc, const QUrl& url,
                                 const QSize& size)
{
    // custom sized images in html need special handling
    const auto fragments = collectFragments(doc);
    for (const auto& fragment : fragments)
    {
        if (fragment.url != url)
        {
            continue;
        }

        const QTextImageFormat& format = fragment.fmt;

        // forcefully downsize giant images
        if (format.isValid() && (format.width() > size.width() ||
                                 format.property(Marked).isValid()))
        {
            applyFormat(fittedSize(size, format.property(AuthorSize).toSizeF()),
                        {}, doc, fragment.pos, format);
        }
        else
        {
            doc->markContentsDirty(fragment.pos, 1);
        }
    }
}

QSize RemoteTextBrowser::fittedSize(const QSize& image,
                                    const QSizeF& author) const
{
    if (image.isEmpty())
    {
        return {0, 0};
    }

    QSizeF size = image;
    if (author.width() > 0 && author.height() > 0)
    {
        size = author;
    }
    else if (author.width() > 0)
    {
        size = {author.width(),
                author.width() * image.height() / image.width()};
    }
    else if (author.height() > 0)
    {
        size = {author.height() * image.width() / image.height(),
                author.height()};
    }

    const int viewport_width = viewport()->width();
    const int max_width = viewport_width - 16;
    if (max_width >= 64 && size.width() > max_width)
    {
        size *= max_width / size.width();
    }

    return size.toSize().expandedTo({1, 1});
}

void RemoteTextBrowser::applyFormat(const QSize& size, const QVariant& mark,
                                    QTextDocument* doc, int position,
                                    QTextImageFormat format)
{
    format.setWidth(size.width());
    format.setHeight(size.height());
    format.setProperty(Marked, mark);

    QTextCursor cursor(doc);
    cursor.setPosition(position);
    cursor.setPosition(position + 1, QTextCursor::KeepAnchor);
    cursor.mergeCharFormat(format);

    doc->markContentsDirty(position, 1);
}

// faster decode directly from disk
QImage RemoteTextBrowser::loadScaled(const QString& path) const
{
    QImageReader reader(path);
    reader.setAutoTransform(true);

    if (!reader.canRead())
    {
        return {};
    }

    constexpr int default_max_width = 1024;
    constexpr int max_height = 2048;

    const int viewport_width = viewport()->width();
    const int max_width =
        viewport_width >= 80 ? viewport_width - 16 : default_max_width;
    const qreal dpr = qMax<qreal>(1.0, devicePixelRatioF());
    const QSize max_size =
        (QSizeF(max_width, max_height) * dpr).toSize().expandedTo({1, 1});

    const QSize image_size = reader.size();
    if (image_size.isValid() && (image_size.width() > max_size.width() ||
                                 image_size.height() > max_size.height()))
    {
        const QSize scaled =
            image_size.scaled(max_size, Qt::KeepAspectRatio).expandedTo({1, 1});
        reader.setScaledSize(scaled);
    }

    QImage image = reader.read();
    if (!image.isNull() && (image.width() > max_size.width() ||
                            image.height() > max_size.height()))
    {
        image = image.scaled(max_size, Qt::KeepAspectRatio,
                             Qt::SmoothTransformation);
    }

    return image;
}

QList<RemoteTextBrowser::ImageFragment> RemoteTextBrowser::collectFragments(
    const QTextDocument* doc)
{
    QList<RemoteTextBrowser::ImageFragment> fragments;
    for (QTextBlock block = doc->begin(); block != doc->end();
         block = block.next())
    {
        for (auto it = block.begin(); !it.atEnd(); ++it)
        {
            // check if its an image
            const auto fragment = it.fragment();
            if (!fragment.isValid() || !fragment.charFormat().isImageFormat())
            {
                continue;
            }

            const auto format = fragment.charFormat().toImageFormat();
            fragments.append(
                {fragment.position(), QUrl(format.name()), format});
        }
    }

    return fragments;
}

#include "moc_RemoteTextBrowser.cpp"
