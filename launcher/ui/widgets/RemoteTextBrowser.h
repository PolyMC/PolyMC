#pragma once

#include <QColor>
#include <QHash>
#include <QImage>
#include <QList>
#include <QPointer>
#include <QSet>
#include <QSize>
#include <QSizeF>
#include <QString>
#include <QTextBrowser>
#include <QTextImageFormat>
#include <QUrl>
#include <QVariant>
#include "net/HttpMetaCache.h"
#include "net/NetJob.h"

class QTextDocument;

class RemoteTextBrowser : public QTextBrowser
{
    Q_OBJECT
public:
    RemoteTextBrowser(QWidget* parent = nullptr);
    ~RemoteTextBrowser() override;

    void setAmbientAccent(const QColor& accent);

protected:
    static constexpr int Marked = QTextFormat::UserProperty + 1;
    static constexpr int AuthorSize = QTextFormat::UserProperty + 2;

    QVariant loadResource(int type, const QUrl& url) override;
    void paintEvent(QPaintEvent* event) override;

public Q_SLOTS:
    void setHtml(const QString& text);
    void clear();

private:
    void cancelJobs();
    void resetDocument();
    void rerender(QTextDocument* doc, const QUrl& url, const QSize& size);
    QSize fittedSize(const QSize& image, const QSizeF& author) const;
    QImage loadScaled(const QString& path) const;
    void onAnchorClicked(const QUrl& url);
    void applyLoadedImage(QUrl url, const QImage& image);
    void addLoadedImage(const QUrl& url, const QImage& image);
    void flushLoadedImages();
    void onImageDownloaded();
    void onImageDownloadFailed(const QString& reason);
    void onJobDestroyed(QObject* object);

    struct PendingImage
    {
        QUrl url;
        QImage image;
    };

    struct PendingJob
    {
        QUrl url;
        MetaEntryPtr entry;
    };

    struct ImageFragment
    {
        int pos;
        QUrl url;
        QTextImageFormat fmt;
    };

    static QList<ImageFragment> collectFragments(const QTextDocument* doc);
    static void applyFormat(const QSize& size, const QVariant& mark,
                            QTextDocument* doc, int position,
                            QTextImageFormat format);

    QSet<QUrl> m_loading;
    QSet<QUrl> m_failed;
    QList<PendingImage> m_pendingImages;
    QHash<QObject*, PendingJob> m_pendingJobs;

    QList<QPointer<NetJob>> m_jobs;
    QColor m_ambient_accent;
};
