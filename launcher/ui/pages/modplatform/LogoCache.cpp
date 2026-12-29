#include "LogoCache.h"

#include "Application.h"
#include "icons/MMCIcon.h"
#include "net/NetJob.h"
#include "net/Download.h"
#include "net/HttpMetaCache.h"

#include <QFileInfo>
#include <QUrl>

#include <utility>

using namespace Qt::StringLiterals;

namespace
{
QString entryName(const QString& name)
{
    const QString base = QFileInfo(name).completeBaseName();
    return u"logos/%1"_s.arg(base.isEmpty() ? name : base);
}
}  // namespace

LogoCache::LogoCache(QString base, QString job, QString placeholder, Skip skip,
                     QObject* parent)
    : QObject(parent),
      m_base(std::move(base)),
      m_job(std::move(job)),
      m_placeholder(std::move(placeholder)),
      m_skip(skip)
{
}

LogoCache::~LogoCache()
{
    const auto pending = std::move(m_pending);
    m_pending.clear();
    for (auto it = pending.cbegin(); it != pending.cend(); ++it)
    {
        NetJob* job = it->job;
        job->disconnect(this);
        if (job->isRunning())
        {
            job->abort();
        }
        else
        {
            job->deleteLater();
        }
    }
}

QIcon LogoCache::icon(const QString& name, const QString& url)
{
    if (auto it = m_icons.constFind(name); it != m_icons.constEnd())
    {
        return *it;
    }
    request(name, url);
    return APPLICATION->getThemedIcon(m_placeholder);
}

QIcon LogoCache::cachedIcon(const QString& name) const
{
    if (auto it = m_icons.constFind(name); it != m_icons.constEnd())
    {
        return *it;
    }
    return {};
}

QString LogoCache::path(const QString& name, const QString& url)
{
    if (m_icons.contains(name))
    {
        return APPLICATION->metacache()
            ->resolveEntry(m_base, entryName(name))
            ->getFullPath();
    }
    request(name, url);
    return {};
}

bool LogoCache::skips(const QString& name, const QString& url) const
{
    return (m_skip == Skip::EmptyUrl && url.isEmpty()) ||
           (m_skip == Skip::NullName && name == "null"_L1);
}

void LogoCache::request(const QString& name, const QString& url)
{
    if (m_loading.contains(name) || m_failed.contains(name) || skips(name, url))
    {
        return;
    }

    MetaEntryPtr entry =
        APPLICATION->metacache()->resolveEntry(m_base, entryName(name));
    auto* job = new NetJob(u"%1 %2"_s.arg(m_job, name), APPLICATION->network());
    job->addNetAction(Net::Download::makeCached(QUrl(url), entry));

    m_pending.insert(job, PendingLogo{job, name, entry->getFullPath()});
    // succeeded, not finished: finished also comes after a failure, which would
    // store an empty logo
    connect(job, &NetJob::succeeded, this, &LogoCache::onDownloaded);
    connect(job, &NetJob::failed, this, &LogoCache::onFailed);
    connect(job, &QObject::destroyed, this, &LogoCache::onJobDestroyed);
    connect(job, &NetJob::finished, job, &QObject::deleteLater);

    m_loading.insert(name);
    job->start();
}

void LogoCache::onDownloaded()
{
    auto it = m_pending.find(sender());
    if (it == m_pending.end())
    {
        return;
    }
    const PendingLogo pending = it.value();
    m_pending.erase(it);

    m_loading.remove(pending.name);
    const QIcon loaded =
        loadIconFromFile(pending.file, sniffIconFormat(pending.file));
    if (loaded.isNull())
    {
        m_failed.insert(pending.name);
        return;
    }
    m_icons.insert(pending.name, loaded);
    Q_EMIT logoLoaded(pending.name);
}

void LogoCache::onFailed()
{
    auto it = m_pending.find(sender());
    if (it == m_pending.end())
    {
        return;
    }
    const QString name = it->name;
    m_pending.erase(it);

    m_failed.insert(name);
    m_loading.remove(name);
}

void LogoCache::onJobDestroyed(QObject* obj)
{
    m_pending.remove(obj);
}

#include "moc_LogoCache.cpp"
