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

#include "BuildConfig.h"
#include "Application.h"
#include "Json.h"
#include "net/Download.h"
#include "net/HttpMetaCache.h"

#include <QDebug>
#include <QFileInfo>
#include <QFutureWatcher>
#include <QImage>
#include <QJsonDocument>
#include <QJsonParseError>
#include <QPainter>
#include <QPixmap>
#include <QPoint>
#include <QSize>
#include <QThreadPool>
#include <QUrl>
#include <QtConcurrentRun>

#include <memory>
#include <utility>

namespace
{
class BufferLifetimeGuard : public QObject
{
public:
    BufferLifetimeGuard(std::shared_ptr<QByteArray> buffer, QObject* parent)
        : QObject(parent), m_buffer(std::move(buffer))
    {
    }

private:
    std::shared_ptr<QByteArray> m_buffer;
};

QImage loadSmallLogo(QString fullpath, bool stale)
{
    const QString smallPath = fullpath + ".small";
    if (!stale && QFileInfo::exists(smallPath))
    {
        return QImage(smallPath);
    }

    QImage image(fullpath);
    if (image.isNull())
    {
        return {};
    }

    QImage scaled;
    if (image.width() > image.height())
    {
        scaled = image.scaledToWidth(512).scaledToWidth(
            256, Qt::SmoothTransformation);
    }
    else
    {
        scaled = image.scaledToHeight(512).scaledToHeight(
            256, Qt::SmoothTransformation);
    }

    QPoint offset((256 - scaled.width()) / 2, (256 - scaled.height()) / 2);
    QImage square(QSize(256, 256), QImage::Format_ARGB32);
    square.fill(Qt::transparent);

    QPainter painter(&square);
    painter.drawImage(offset, scaled);
    painter.end();

    square.save(smallPath, "PNG");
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
    if (jobPtr && jobPtr->isRunning())
    {
        jobPtr->disconnect(this);
        jobPtr->abort();
    }
    m_pendingLogos.clear();
    m_pendingLogoTasks.clear();
    for (auto& logo : m_logoMap)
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
    int pos = index.row();
    if (pos >= modpacks.size() || pos < 0 || !index.isValid())
    {
        return {};
    }

    FTB::Modpack pack = modpacks.at(pos);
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
        QIcon placeholder =
            APPLICATION->getThemedIcon("screenshot-placeholder");

        auto iter = m_logoMap.find(pack.id);
        if (iter != m_logoMap.end())
        {
            auto& logo = *iter;
            if (!logo.result.isNull())
            {
                return logo.result;
            }
            return placeholder;
        }

        for (const auto& art : std::as_const(pack.art))
        {
            if (art.type == "square")
            {
                const_cast<ListModel*>(this)->requestLogo(pack.id, art.url);
                break;
            }
        }
        return placeholder;
    }
    else if (role == Qt::UserRole)
    {
        QVariant v;
        v.setValue(pack);
        return v;
    }

    return QVariant();
}

QString ListModel::logoPath(int packId, const QString& url)
{
    auto iter = m_logoMap.constFind(packId);
    if (iter != m_logoMap.constEnd())
    {
        if (!iter->result.isNull())
        {
            return iter->fullpath;
        }
        return {};
    }
    requestLogo(packId, url);
    return {};
}

void ListModel::request()
{
    beginResetModel();
    modpacks.clear();
    endResetModel();

    auto* netJob = new NetJob("Ftb::Request", APPLICATION->network());
    auto url = BuildConfig.FTB_API_BASE_URL + "/modpack/all";
    netJob->addNetAction(Net::Download::makeByteArray(QUrl(url), &response));
    jobPtr = netJob;
    jobPtr->start();

    QObject::connect(netJob, &NetJob::succeeded, this,
                     &ListModel::requestFinished);
    QObject::connect(netJob, &NetJob::failed, this, &ListModel::requestFailed);
}

void ListModel::requestFinished()
{
    jobPtr.reset();

    QJsonParseError parse_error{};
    QJsonDocument doc = QJsonDocument::fromJson(response, &parse_error);
    if (parse_error.error != QJsonParseError::NoError)
    {
        qWarning() << "Error while parsing JSON response from FTB at "
                   << parse_error.offset
                   << " reason: " << parse_error.errorString();
        qWarning() << response;
        return;
    }

    auto packs = doc.object().value("packs").toArray();
    if (packs.isEmpty())
    {
        return;
    }

    auto* netJob = new NetJob("Ftb::Packs", APPLICATION->network());
    for (auto pack : std::as_const(packs))
    {
        auto packUrl =
            (BuildConfig.FTB_API_BASE_URL + "/modpack/%1").arg(pack.toInt());
        auto packResponse = std::make_shared<QByteArray>();
        auto dl =
            Net::Download::makeByteArray(QUrl(packUrl), packResponse.get());
        new BufferLifetimeGuard(packResponse, dl.get());
        m_packResponses.insert(dl.get(), packResponse);
        QObject::connect(dl.get(), &Net::Download::succeeded, this,
                         &ListModel::onPackRequestFinished);
        QObject::connect(dl.get(), &QObject::destroyed, this,
                         &ListModel::onPackDownloadDestroyed);
        netJob->addNetAction(dl);
    }
    jobPtr = netJob;

    QObject::connect(netJob, &NetJob::finished, this,
                     &ListModel::onPacksJobFinished);
    jobPtr->start();
}

void ListModel::onPacksJobFinished()
{
    jobPtr.reset();
}

void ListModel::requestFailed(QString /*reason*/)
{
    jobPtr.reset();
}

void ListModel::onPackRequestFinished()
{
    auto it = m_packResponses.find(sender());
    if (it == m_packResponses.end())
    {
        return;
    }
    auto body = it.value();
    m_packResponses.erase(it);
    packRequestFinished(body);
}

void ListModel::onPackDownloadDestroyed(QObject* obj)
{
    m_packResponses.remove(obj);
}

void ListModel::packRequestFinished(const std::shared_ptr<QByteArray>& body)
{
    QByteArray data = std::move(*body);
    *body = {};

    QJsonParseError parse_error;
    QJsonDocument doc = QJsonDocument::fromJson(data, &parse_error);

    if (parse_error.error != QJsonParseError::NoError)
    {
        qWarning() << "Error while parsing JSON response from FTB at "
                   << parse_error.offset
                   << " reason: " << parse_error.errorString();
        qWarning() << data;
        return;
    }

    auto obj = doc.object();

    FTB::Modpack pack;
    try
    {
        FTB::loadModpack(pack, obj);
    }
    catch (const JSONValidationError& e)
    {
        qDebug() << QString::fromUtf8(data);
        qWarning() << "Error while reading pack manifest from FTB: "
                   << e.cause();
        return;
    }

    // Since there is no guarantee that packs have a version, this will just
    // ignore those "dud" packs.
    if (pack.versions.empty())
    {
        qWarning() << "FTB Pack " << pack.id
                   << " ignored. reason: lacking any versions";
    }
    else
    {
        beginInsertRows(QModelIndex(), modpacks.size(), modpacks.size());
        modpacks.append(pack);
        endInsertRows();
    }
}

void ListModel::logoLoaded(int packId, bool stale)
{
    auto iter = m_logoMap.find(packId);
    if (iter == m_logoMap.end())
    {
        return;
    }
    iter->downloadJob.reset();

    auto* watcher = new QFutureWatcher<QImage>(this);
    m_pendingLogoTasks.insert(watcher, packId);
    QObject::connect(watcher, &QFutureWatcher<QImage>::finished, this,
                     &ListModel::onLogoProcessed);
    QObject::connect(watcher, &QObject::destroyed, this,
                     &ListModel::onLogoTaskDestroyed);
    watcher->setFuture(QtConcurrent::run(QThreadPool::globalInstance(),
                                         &loadSmallLogo, iter->fullpath,
                                         stale));
}

void ListModel::onLogoProcessed()
{
    auto* watcher = static_cast<QFutureWatcher<QImage>*>(sender());
    auto it = m_pendingLogoTasks.find(watcher);
    if (it == m_pendingLogoTasks.end())
    {
        return;
    }
    const int packId = it.value();
    m_pendingLogoTasks.erase(it);

    const QImage image = watcher->result();
    watcher->deleteLater();
    if (image.isNull())
    {
        return;
    }

    auto logoIt = m_logoMap.find(packId);
    if (logoIt == m_logoMap.end())
    {
        return;
    }
    logoIt->result = QIcon(QPixmap::fromImage(image));
    for (int i = 0; i < modpacks.size(); i++)
    {
        if (modpacks[i].id == packId)
        {
            emit dataChanged(createIndex(i, 0), createIndex(i, 0),
                             {Qt::DecorationRole});
        }
    }
}

void ListModel::onLogoTaskDestroyed(QObject* obj)
{
    m_pendingLogoTasks.remove(obj);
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

void ListModel::onLogoJobDestroyed(QObject* obj)
{
    m_pendingLogos.remove(obj);
}

void ListModel::requestLogo(int packId, const QString& url)
{
    if (m_logoMap.contains(packId))
    {
        return;
    }

    MetaEntryPtr entry = APPLICATION->metacache()->resolveEntry(
        "FTBPacks", QString("logos/ftb_%1").arg(packId));

    bool stale = entry->isStale();

    NetJob* job = new NetJob(QString("FTB Icon Download %1").arg(packId),
                             APPLICATION->network());
    job->addNetAction(Net::Download::makeCached(QUrl(url), entry));

    auto fullPath = entry->getFullPath();
    m_pendingLogos.insert(job, PendingLogo{packId, stale});
    QObject::connect(job, &NetJob::finished, this,
                     &ListModel::onLogoJobFinished);
    QObject::connect(job, &QObject::destroyed, this,
                     &ListModel::onLogoJobDestroyed);

    auto& newLogoEntry = m_logoMap[packId];
    newLogoEntry.downloadJob = job;
    newLogoEntry.fullpath = fullPath;
    job->start();
}

}  // namespace Ftb

#include "moc_FtbListModel.cpp"
