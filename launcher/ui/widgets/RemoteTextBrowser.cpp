#include "RemoteTextBrowser.h"
#include "Logging.h"

#include "Application.h"
#include "DesktopServices.h"
#include "net/Download.h"

#include <QCryptographicHash>
#include <QDebug>
#include <QFile>
#include <QImageReader>
#include <QTextBlock>
#include <QTextCursor>
#include <QTextDocument>
#include <QTextImageFormat>

#include <QSize>
#include <QTimer>

#include <utility>

using namespace Qt::StringLiterals;

namespace
{

// replaces the broken image icon before load
QImage makePlaceholderImage()
{
    QImage i(1, 1, QImage::Format_ARGB32);
    i.fill(Qt::transparent);
    return i;
}

QImage placeholderImage()
{
    static QImage img = makePlaceholderImage();
    return img;
}

}  // namespace

RemoteTextBrowser::RemoteTextBrowser(QWidget* parent) : QTextBrowser(parent)
{
    document()->setDefaultStyleSheet(
        QStringLiteral("code { white-space: pre-wrap; }"));
    document()->setUndoRedoEnabled(false);

    setOpenLinks(false);
    connect(this, &QTextBrowser::anchorClicked, this,
            &RemoteTextBrowser::onAnchorClicked);
}

void RemoteTextBrowser::onAnchorClicked(const QUrl& url)
{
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

void RemoteTextBrowser::applyLoadedImage(QUrl url, const QImage& img)
{
    if (img.isNull())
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

    const bool wasEmpty = m_pendingImages.isEmpty();
    m_pendingImages.append({std::move(url), img});
    if (wasEmpty)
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

void RemoteTextBrowser::addLoadedImage(QUrl url, QImage img)
{
    document()->addResource(QTextDocument::ImageResource, url, img);
    m_loading.remove(url);
    rerender(document(), url, img.size());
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

void RemoteTextBrowser::onJobDestroyed(QObject* obj)
{
    m_pendingJobs.remove(obj);
    for (qsizetype i = m_jobs.size() - 1; i >= 0; --i)
    {
        if (!m_jobs[i] || m_jobs[i] == obj)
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
        QImage img = loadScaled(entry->getFullPath());
        if (!img.isNull())
        {
            applyLoadedImage(url, img);
            return placeholderImage();
        }
    }

    auto job =
        new NetJob(QStringLiteral("Download Image %1").arg(url.fileName()),
                   APPLICATION->network(), this);

    job->addNetAction(Net::Download::makeCached(url, entry));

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
    // abort remaining jobs
    const auto jobs = m_jobs;
    m_jobs.clear();
    m_pendingJobs.clear();

    for (auto job : jobs)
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
    QTextBrowser::setHtml(text);

    auto doc = document();

    // collect image urls
    const auto frags = collectFragments(doc);
    for (const auto& frag : frags)
    {
        if (frag.url.scheme() != "http"_L1 && frag.url.scheme() != "https"_L1)
        {
            continue;
        }

        // prevent the images from rendering for now
        // this prevents e.g. gigantic images from taking up a bunch of blank
        // space
        auto fmt = frag.fmt;
        fmt.setProperty(AuthorSize, QSizeF(qMax(qreal(0), fmt.width()),
                                           qMax(qreal(0), fmt.height())));
        applyFormat({0, 0}, true, doc, frag.pos, fmt);

        loadResource(QTextDocument::ImageResource, frag.url);
    }
}

void RemoteTextBrowser::rerender(QTextDocument* doc, const QUrl& url,
                                 const QSize& imageSize)
{
    // custom sized images in html need special handling
    const auto frags = collectFragments(doc);
    for (const auto& frag : frags)
    {
        if (frag.url != url)
        {
            continue;
        }

        QTextImageFormat fmt = frag.fmt;

        // forcefully downsize giant images
        if (fmt.isValid() &&
            (fmt.width() > imageSize.width() || fmt.property(Marked).isValid()))
        {
            applyFormat(
                fittedSize(imageSize, fmt.property(AuthorSize).toSizeF()), {},
                doc, frag.pos, fmt);
        }
        else
        {
            doc->markContentsDirty(frag.pos, 1);
        }
    }
}

QSize RemoteTextBrowser::fittedSize(const QSize& imageSize,
                                    const QSizeF& authorSize) const
{
    if (imageSize.isEmpty())
    {
        return {0, 0};
    }

    QSizeF size = imageSize;
    if (authorSize.width() > 0 && authorSize.height() > 0)
    {
        size = authorSize;
    }
    else if (authorSize.width() > 0)
    {
        size = {authorSize.width(),
                authorSize.width() * imageSize.height() / imageSize.width()};
    }
    else if (authorSize.height() > 0)
    {
        size = {authorSize.height() * imageSize.width() / imageSize.height(),
                authorSize.height()};
    }

    const int viewportWidth = viewport()->width();
    const int maxWidth = viewportWidth - 16;
    if (maxWidth >= 64 && size.width() > maxWidth)
    {
        size *= maxWidth / size.width();
    }

    return size.toSize().expandedTo({1, 1});
}

void RemoteTextBrowser::applyFormat(const QSize& size, const QVariant& mark,
                                    QTextDocument* doc, int pos,
                                    QTextImageFormat fmt)
{
    fmt.setWidth(size.width());
    fmt.setHeight(size.height());
    fmt.setProperty(Marked, mark);

    QTextCursor cursor(doc);
    cursor.setPosition(pos);
    cursor.setPosition(pos + 1, QTextCursor::KeepAnchor);
    cursor.mergeCharFormat(fmt);

    doc->markContentsDirty(pos, 1);
}

// faster decode directly from disk
QImage RemoteTextBrowser::loadScaled(const QString& path)
{
    QImageReader reader(path);
    reader.setAutoTransform(true);

    if (!reader.canRead())
    {
        return {};
    }

    const int viewportWidth = viewport()->width();
    const auto w = viewportWidth - 16;

    if (w >= 64)
    {
        // even scale
        const QSize s = reader.size();

        if (s.isValid() && s.width() > w)
        {
            const auto h = qMax(1, s.height() * w / s.width());
            reader.setScaledSize({w, h});
        }
    }

    return reader.read();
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
            const auto frag = it.fragment();
            if (!frag.isValid() || !frag.charFormat().isImageFormat())
            {
                continue;
            }

            const auto fmt = frag.charFormat().toImageFormat();
            fragments.append({frag.position(), QUrl(fmt.name()), fmt});
        }
    }

    return fragments;
}

#include "moc_RemoteTextBrowser.cpp"
