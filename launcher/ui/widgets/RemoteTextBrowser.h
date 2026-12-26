#pragma once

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

protected:
    static constexpr int Marked = QTextFormat::UserProperty + 1;
    static constexpr int AuthorSize = QTextFormat::UserProperty + 2;

    QVariant loadResource(int type, const QUrl& name) override;

public Q_SLOTS:
    void setHtml(const QString& text);

private:
    void rerender(QTextDocument* doc, const QUrl& url, const QSize& imageSize);
    QSize fittedSize(const QSize& imageSize, const QSizeF& authorSize) const;
    QImage loadScaled(const QString& path);
    void onAnchorClicked(const QUrl& url);
    void applyLoadedImage(QUrl url, const QImage& img);
    void addLoadedImage(QUrl url, QImage img);
    void flushLoadedImages();
    void onImageDownloaded();
    void onImageDownloadFailed(const QString& reason);
    void onJobDestroyed(QObject* obj);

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
                            QTextDocument* doc, int pos, QTextImageFormat fmt);

    QSet<QUrl> m_loading;
    QSet<QUrl> m_failed;
    QList<PendingImage> m_pendingImages;
    QHash<QObject*, PendingJob> m_pendingJobs;

    QList<QPointer<NetJob>> m_jobs;
};
