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

#include "AtlListModel.h"
#include "Logging.h"

#include <BuildConfig.h>
#include <Application.h>
#include <Json.h>

#include <QDebug>
#include <QJsonDocument>
#include <QJsonParseError>
#include <QUrl>

#include "net/Download.h"
#include "ui/pages/modplatform/LogoCache.h"

using namespace Qt::StringLiterals;

namespace Atl
{

ListModel::ListModel(QObject* parent)
    : QAbstractListModel(parent),
      m_logos(new LogoCache(u"ATLauncherPacks"_s, u"ATLauncher Icon Download"_s,
                            u"atlauncher-placeholder"_s, LogoCache::Skip::Nothing,
                            this))
{
    connect(m_logos, &LogoCache::logoLoaded, this, &ListModel::onLogoLoaded);
}

ListModel::~ListModel()
{
    if (jobPtr && jobPtr->isRunning())
    {
        jobPtr->disconnect(this);
        jobPtr->abort();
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

    const auto& pack = modpacks.at(row);
    if (role == Qt::DisplayRole)
    {
        return pack.name;
    }
    else if (role == Qt::ToolTipRole)
    {
        return pack.name;
    }
    else if (role == Qt::DecorationRole)
    {
        const QString url = QString(BuildConfig.ATL_DOWNLOAD_SERVER_URL +
                                    u"launcher/images/%1.png"_s)
                                .arg(pack.safeName.toLower());
        return m_logos->icon(pack.safeName, url);
    }
    else if (role == Qt::UserRole)
    {
        QVariant variant;
        variant.setValue(pack);
        return variant;
    }

    return QVariant();
}

void ListModel::request()
{
    beginResetModel();
    modpacks.clear();
    endResetModel();

    auto* net_job = new NetJob(u"Atl::Request"_s, APPLICATION->network());
    const QString url =
        BuildConfig.ATL_DOWNLOAD_SERVER_URL + u"launcher/json/packsnew.json"_s;
    net_job->addNetAction(Net::Download::makeByteArray(QUrl(url)));
    jobPtr.reset(net_job);
    jobPtr->start();

    QObject::connect(net_job, &NetJob::succeeded, this,
                     &ListModel::requestFinished);
    QObject::connect(net_job, &NetJob::failed, this, &ListModel::requestFailed);
}

void ListModel::requestFinished()
{
    auto job = std::move(jobPtr);
    const QByteArray response = job->takeResponse();
    job.reset();

    QJsonParseError parse_error;
    const QJsonDocument document =
        QJsonDocument::fromJson(response, &parse_error);
    if (parse_error.error != QJsonParseError::NoError)
    {
        qCWarning(lcModPlatform) << "Error while parsing JSON response from ATL at "
                   << parse_error.offset
                   << " reason: " << parse_error.errorString();
        qCWarning(lcModPlatform) << response;
        return;
    }

    QList<ATLauncher::IndexedPack> new_packs;

    const auto packs = document.array();
    for (const auto pack_raw : packs)
    {
        const auto pack_object = pack_raw.toObject();

        ATLauncher::IndexedPack pack;

        const auto pack_res = ATLauncher::loadIndexedPack(pack, pack_object);
        if (!pack_res)
        {
            qCDebug(lcModPlatform) << QString::fromUtf8(response);
            qCWarning(lcModPlatform)
                << "Error while reading pack manifest from ATLauncher: "
                << pack_res.error();
            return;
        }

        // ignore packs without a published version
        if (pack.versions.length() == 0)
        {
            continue;
        }
        // only display public packs (for now)
        if (pack.type != ATLauncher::PackType::Public)
        {
            continue;
        }
        // ignore "system" packs (Vanilla, Vanilla with Forge, etc)
        if (pack.system)
        {
            continue;
        }

        new_packs.append(pack);
    }

    // Inserting zero rows is invalid, and asserts in debug builds of Qt
    if (new_packs.isEmpty())
    {
        return;
    }

    beginInsertRows(QModelIndex(), modpacks.size(),
                    modpacks.size() + new_packs.size() - 1);
    modpacks.append(new_packs);
    endInsertRows();
}

void ListModel::requestFailed(QString /*reason*/)
{
    jobPtr.reset();
}

QString ListModel::logoPath(const QString& logo, const QString& url)
{
    return m_logos->path(logo, url);
}

void ListModel::onLogoLoaded(const QString& logo)
{
    for (int i = 0; i < modpacks.size(); i++)
    {
        if (modpacks[i].safeName == logo)
        {
            Q_EMIT dataChanged(createIndex(i, 0), createIndex(i, 0),
                             {Qt::DecorationRole});
        }
    }
}

}  // namespace Atl

#include "moc_AtlListModel.cpp"
