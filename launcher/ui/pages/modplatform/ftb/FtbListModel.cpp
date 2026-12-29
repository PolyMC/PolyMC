/*
 * Copyright 2020-2021 Jamie Mansfield <jmansfield@cadixdev.org>
 *
 * Licensed under the Apache License, Version 2.0 (the "License");
 * you may not use this file except in compliance with the License.
 * You may obtain a copy of the License at
 *
 *     http://www.apache.org/licenses/LICENSE-2.0
 *
 * Unless required by applicable law or agreed to in writing, software
 * distributed under the License is distributed on an "AS IS" BASIS,
 * WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
 * See the License for the specific language governing permissions and
 * limitations under the License.
 */

#include "FtbListModel.h"
#include "Logging.h"

#include "BuildConfig.h"
#include "Application.h"
#include "Json.h"
#include "icons/MMCIcon.h"
#include "net/Download.h"
#include "net/HttpMetaCache.h"

#include <QDebug>
#include <QFileInfo>
#include <QFutureWatcher>
#include <QImage>
#include <QImageReader>
#include <QJsonDocument>
#include <QJsonParseError>
#include <QPainter>
#include <QPixmap>
#include <QPoint>
#include <QSize>
#include <QThreadPool>
#include <QUrl>
#include <QtConcurrentRun>

#include <utility>

using namespace Qt::StringLiterals;

namespace
{
QImage loadSmallLogo(QString fullpath, bool stale)
{
    constexpr int k_ftb_logo_dim = 96;
    const QString small_path = fullpath + u".small"_s;
    if (!stale && QFileInfo::exists(small_path))
    {
        QImageReader cached_reader(small_path, QByteArrayLiteral("png"));
        const QSize cached_size = cached_reader.size();
        if (cached_size.isValid() && (cached_size.width() > k_ftb_logo_dim ||
                                      cached_size.height() > k_ftb_logo_dim))
        {
            cached_reader.setScaledSize(
                cached_size
                    .scaled(QSize(k_ftb_logo_dim, k_ftb_logo_dim),
                            Qt::KeepAspectRatio)
                    .expandedTo(QSize(1, 1)));
        }
        return cached_reader.read();
    }

    QImageReader reader(fullpath, sniffIconFormat(fullpath));
    reader.setAutoTransform(true);
    const QSize native_size = reader.size();
    if (native_size.isValid() && (native_size.width() > k_ftb_logo_dim ||
                                  native_size.height() > k_ftb_logo_dim))
    {
        reader.setScaledSize(
            native_size
                .scaled(QSize(k_ftb_logo_dim, k_ftb_logo_dim),
                        Qt::KeepAspectRatio)
                .expandedTo(QSize(1, 1)));
    }
    const QImage image = reader.read();
    if (image.isNull())
    {
        return {};
    }

    const QImage scaled =
        (image.width() > k_ftb_logo_dim || image.height() > k_ftb_logo_dim)
            ? image.scaled(k_ftb_logo_dim, k_ftb_logo_dim, Qt::KeepAspectRatio,
                           Qt::SmoothTransformation)
            : image;

    const QPoint offset((k_ftb_logo_dim - scaled.width()) / 2,
                        (k_ftb_logo_dim - scaled.height()) / 2);
    QImage square(QSize(k_ftb_logo_dim, k_ftb_logo_dim), QImage::Format_ARGB32);
    square.fill(Qt::transparent);

    QPainter painter(&square);
    painter.drawImage(offset, scaled);
    painter.end();

    square.save(small_path, "PNG");
    return square;
}
}  // namespace

namespace Ftb
{

ListModel::ListModel(QObject* parent) : QAbstractListModel(parent)
{
}

ListModel::~ListModel()
{
    if (m_job_ptr && m_job_ptr->isRunning())
    {
        m_job_ptr->disconnect(this);
        m_job_ptr->abort();
    }
    m_job_ptr.reset();
    m_pack_responses.clear();
    m_pack_buffers.clear();
    m_pendingLogos.clear();
    m_pendingLogoTasks.clear();
    for (auto& [id, logo] : m_logoMap)
    {
        if (logo.downloadJob && logo.downloadJob->isRunning())
        {
            logo.downloadJob->disconnect(this);
            logo.downloadJob->abort();
        }
    }
}

int ListModel::rowCount(const QModelIndex& parent) const
{
    return parent.isValid() ? 0 : modpacks.size();
}

int ListModel::columnCount(const QModelIndex& parent) const
{
    return parent.isValid() ? 0 : 1;
}

QVariant ListModel::data(const QModelIndex& index, int role) const
{
    const int row = index.row();
    if (row >= modpacks.size() || row < 0 || !index.isValid())
    {
        return {};
    }

    const FTB::Modpack& pack = modpacks.at(row);
    if (role == Qt::DisplayRole)
    {
        return pack.name;
    }
    else if (role == Qt::ToolTipRole)
    {
        return pack.synopsis;
    }
    else if (role == Qt::DecorationRole)
    {
        const QIcon placeholder =
            APPLICATION->getThemedIcon(u"screenshot-placeholder"_s);

        const auto logo_it = m_logoMap.find(pack.id);
        if (logo_it != m_logoMap.end())
        {
            const auto& logo = logo_it->second;
            if (!logo.result.isNull())
            {
                return logo.result;
            }
            return placeholder;
        }

        for (const auto& art : std::as_const(pack.art))
        {
            if (art.type == "square"_L1)
            {
                const_cast<ListModel*>(this)->requestLogo(pack.id, art.url);
                break;
            }
        }
        return placeholder;
    }
    else if (role == Qt::UserRole)
    {
        QVariant result;
        result.setValue(pack);
        return result;
    }

    return QVariant();
}

QString ListModel::logoPath(int64_t id, const QString& url)
{
    const auto logo_it = m_logoMap.find(id);
    if (logo_it != m_logoMap.end())
    {
        if (!logo_it->second.result.isNull())
        {
            return logo_it->second.fullpath;
        }
        return {};
    }
    requestLogo(id, url);
    return {};
}

void ListModel::request()
{
    beginResetModel();
    modpacks.clear();
    endResetModel();

    m_job_ptr.reset();
    m_pack_responses.clear();
    m_pack_buffers.clear();

    auto* net_job = new NetJob(u"Ftb::Request"_s, APPLICATION->network());
    const QString url = BuildConfig.FTB_API_BASE_URL + u"/modpack/all"_s;
    net_job->addNetAction(Net::Download::makeByteArray(QUrl(url), &response));
    m_job_ptr.reset(net_job);
    m_job_ptr->start();

    QObject::connect(net_job, &NetJob::succeeded, this,
                     &ListModel::requestFinished);
    QObject::connect(net_job, &NetJob::failed, this, &ListModel::requestFailed);
}

void ListModel::requestFinished()
{
    m_job_ptr.reset();

    QJsonParseError parse_error{};
    const QJsonDocument doc = QJsonDocument::fromJson(response, &parse_error);
    if (parse_error.error != QJsonParseError::NoError)
    {
        qCWarning(lcModPlatform) << "Error while parsing JSON response from FTB at "
                   << parse_error.offset
                   << " reason: " << parse_error.errorString();
        qCWarning(lcModPlatform) << response;
        return;
    }

    const auto packs = doc.object().value("packs"_L1).toArray();
    if (packs.isEmpty())
    {
        return;
    }

    m_pack_responses.clear();
    m_pack_buffers.clear();
    auto* net_job = new NetJob(u"Ftb::Packs"_s, APPLICATION->network());
    for (const auto pack : packs)
    {
        const QString pack_url =
            QString(BuildConfig.FTB_API_BASE_URL + u"/modpack/%1"_s)
                .arg(pack.toInteger());
        QByteArray& pack_response = m_pack_buffers.emplace_back();
        auto download =
            Net::Download::makeByteArray(QUrl(pack_url), &pack_response);
        m_pack_responses.insert(download.get(), &pack_response);
        QObject::connect(download.get(), &Net::Download::succeeded, this,
                         &ListModel::onPackRequestFinished);
        QObject::connect(download.get(), &QObject::destroyed, this,
                         &ListModel::onPackDownloadDestroyed);
        net_job->addNetAction(std::move(download));
    }
    m_job_ptr.reset(net_job);

    QObject::connect(net_job, &NetJob::finished, this,
                     &ListModel::onPacksJobFinished);
    m_job_ptr->start();
}

void ListModel::onPacksJobFinished()
{
    m_job_ptr.reset();
    m_pack_responses.clear();
    m_pack_buffers.clear();
}

void ListModel::requestFailed(QString /*reason*/)
{
    m_job_ptr.reset();
    m_pack_responses.clear();
    m_pack_buffers.clear();
}

void ListModel::onPackRequestFinished()
{
    auto it = m_pack_responses.find(sender());
    if (it == m_pack_responses.end())
    {
        return;
    }
    QByteArray* body = it.value();
    m_pack_responses.erase(it);
    packRequestFinished(std::move(*body));
}

void ListModel::onPackDownloadDestroyed(QObject* object)
{
    m_pack_responses.remove(object);
}

void ListModel::packRequestFinished(QByteArray data)
{
    QJsonParseError parse_error;
    const QJsonDocument doc = QJsonDocument::fromJson(data, &parse_error);

    if (parse_error.error != QJsonParseError::NoError)
    {
        qCWarning(lcModPlatform) << "Error while parsing JSON response from FTB at "
                   << parse_error.offset
                   << " reason: " << parse_error.errorString();
        qCWarning(lcModPlatform) << data;
        return;
    }

    const auto object = doc.object();

    FTB::Modpack pack;
    const auto pack_res = FTB::loadModpack(pack, object);
    if (!pack_res)
    {
        qCDebug(lcModPlatform) << QString::fromUtf8(data);
        qCWarning(lcModPlatform)
            << "Error while reading pack manifest from FTB: "
            << pack_res.error();
        return;
    }

    // Since there is no guarantee that packs have a version, this will just
    // ignore those "dud" packs.
    if (pack.versions.empty())
    {
        qCWarning(lcModPlatform) << "FTB Pack " << pack.id
                   << " ignored. reason: lacking any versions";
    }
    else
    {
        beginInsertRows(QModelIndex(), modpacks.size(), modpacks.size());
        modpacks.append(pack);
        endInsertRows();
    }
}

void ListModel::logoLoaded(int64_t id, bool stale)
{
    auto logo_it = m_logoMap.find(id);
    if (logo_it == m_logoMap.end())
    {
        return;
    }
    logo_it->second.downloadJob.reset();

    auto* watcher = new QFutureWatcher<QImage>(this);
    m_pendingLogoTasks.insert(watcher, id);
    QObject::connect(watcher, &QFutureWatcher<QImage>::finished, this,
                     &ListModel::onLogoProcessed);
    QObject::connect(watcher, &QObject::destroyed, this,
                     &ListModel::onLogoTaskDestroyed);
    watcher->setFuture(QtConcurrent::run(QThreadPool::globalInstance(),
                                         &loadSmallLogo,
                                         logo_it->second.fullpath, stale));
}

void ListModel::onLogoProcessed()
{
    auto* watcher = static_cast<QFutureWatcher<QImage>*>(sender());
    auto it = m_pendingLogoTasks.find(watcher);
    if (it == m_pendingLogoTasks.end())
    {
        return;
    }
    const int64_t pack_id = it.value();
    m_pendingLogoTasks.erase(it);

    const QImage image = watcher->result();
    watcher->deleteLater();
    if (image.isNull())
    {
        return;
    }

    auto logo_it = m_logoMap.find(pack_id);
    if (logo_it == m_logoMap.end())
    {
        return;
    }
    logo_it->second.result = QIcon(QPixmap::fromImage(image));
    for (int i = 0; i < modpacks.size(); i++)
    {
        if (modpacks[i].id == pack_id)
        {
            Q_EMIT dataChanged(createIndex(i, 0), createIndex(i, 0),
                             {Qt::DecorationRole});
        }
    }
}

void ListModel::onLogoTaskDestroyed(QObject* object)
{
    m_pendingLogoTasks.remove(object);
}

void ListModel::onLogoJobFinished()
{
    auto it = m_pendingLogos.find(sender());
    if (it == m_pendingLogos.end())
    {
        return;
    }
    const PendingLogo pending = it.value();
    m_pendingLogos.erase(it);
    logoLoaded(pending.packId, pending.stale);
}

void ListModel::onLogoJobDestroyed(QObject* object)
{
    m_pendingLogos.remove(object);
}

void ListModel::requestLogo(int64_t id, const QString& url)
{
    if (m_logoMap.contains(id))
    {
        return;
    }

    MetaEntryPtr entry = APPLICATION->metacache()->resolveEntry(
        u"FTBPacks"_s, u"logos/ftb_%1"_s.arg(id));

    const bool stale = entry->isStale();

    auto* job = new NetJob(u"FTB Icon Download %1"_s.arg(id),
                           APPLICATION->network());
    job->addNetAction(Net::Download::makeCached(QUrl(url), entry));

    const QString full_path = entry->getFullPath();
    m_pendingLogos.insert(job, PendingLogo{id, stale});
    QObject::connect(job, &NetJob::finished, this,
                     &ListModel::onLogoJobFinished);
    QObject::connect(job, &QObject::destroyed, this,
                     &ListModel::onLogoJobDestroyed);

    auto& logo_entry = m_logoMap[id];
    logo_entry.downloadJob.reset(job);
    logo_entry.fullpath = full_path;
    job->start();
}

}  // namespace Ftb

#include "moc_FtbListModel.cpp"
