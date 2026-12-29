// SPDX-License-Identifier: GPL-3.0-only
/*
 *  PolyMC - Minecraft Launcher
 *  Copyright (c) 2021 Jamie Mansfield <jmansfield@cadixdev.org>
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
 *
 * This file incorporates work covered by the following copyright and
 * permission notice:
 *
 *      Copyright 2020-2021 MultiMC Contributors
 *
 *      Licensed under the Apache License, Version 2.0 (the "License");
 *      you may not use this file except in compliance with the License.
 *      You may obtain a copy of the License at
 *
 *          http://www.apache.org/licenses/LICENSE-2.0
 *
 *      Unless required by applicable law or agreed to in writing, software
 *      distributed under the License is distributed on an "AS IS" BASIS,
 *      WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
 *      See the License for the specific language governing permissions and
 *      limitations under the License.
 */

#include "TechnicModel.h"
#include "Logging.h"
#include "Application.h"
#include "BuildConfig.h"
#include "Json.h"
#include "Result.h"
#include "net/Download.h"

#include <QDebug>
#include <QIcon>
#include <QJsonDocument>
#include <QJsonParseError>
#include <QUrl>

#include <utility>

#include "ui/pages/modplatform/LogoCache.h"

using namespace Qt::StringLiterals;

namespace
{
Result<QList<Technic::Modpack>> parseTechnicSearchResults(
    const QJsonDocument& doc, bool single)
{
    auto root_res = Json::requireObject(doc);
    if (!root_res)
    {
        return Unexpected(std::move(root_res).error());
    }
    const auto root = std::move(root_res).value();

    QList<Technic::Modpack> new_packs;
    if (!single)
    {
        auto entries_res = Json::requireArray(root, "modpacks");
        if (!entries_res)
        {
            return Unexpected(std::move(entries_res).error());
        }
        const auto pack_entries = std::move(entries_res).value();
        for (const auto technic_pack : pack_entries)
        {
            Technic::Modpack pack;
            auto pack_obj_res = Json::requireObject(technic_pack);
            if (!pack_obj_res)
            {
                return Unexpected(std::move(pack_obj_res).error());
            }
            const auto pack_object = std::move(pack_obj_res).value();

            auto name_res = Json::requireString(pack_object, "name");
            if (!name_res)
            {
                return Unexpected(std::move(name_res).error());
            }
            pack.name = std::move(name_res).value();

            auto slug_res = Json::requireString(pack_object, "slug");
            if (!slug_res)
            {
                return Unexpected(std::move(slug_res).error());
            }
            pack.slug = std::move(slug_res).value();

            if (pack.slug == "vanilla"_L1)
            {
                continue;
            }

            const auto raw_url =
                Json::ensureString(pack_object, "iconUrl", u"null"_s);
            if (raw_url == "null"_L1)
            {
                pack.logoUrl = u"null"_s;
                pack.logoName = u"null"_s;
            }
            else
            {
                pack.logoUrl = raw_url;
                QStringView logo_view(raw_url);
                const qsizetype slash = logo_view.lastIndexOf(u'/');
                if (slash >= 0)
                {
                    logo_view = logo_view.sliced(slash + 1);
                }
                const qsizetype dot = logo_view.indexOf(u'.');
                if (dot >= 0)
                {
                    logo_view = logo_view.first(dot);
                }
                pack.logoName = logo_view.toString();
            }
            pack.broken = false;
            new_packs.append(pack);
        }
        return new_packs;
    }

    if (root.contains("error"_L1))
    {
        // Invalid API url
        return new_packs;
    }

    Technic::Modpack pack;
    auto name_res = Json::requireString(root, "displayName");
    if (!name_res)
    {
        return Unexpected(std::move(name_res).error());
    }
    pack.name = std::move(name_res).value();

    auto slug_res = Json::requireString(root, "name");
    if (!slug_res)
    {
        return Unexpected(std::move(slug_res).error());
    }
    pack.slug = std::move(slug_res).value();

    if (root.contains("icon"_L1))
    {
        auto icon_obj_res = Json::requireObject(root, "icon");
        if (!icon_obj_res)
        {
            return Unexpected(std::move(icon_obj_res).error());
        }
        const auto icon_object = std::move(icon_obj_res).value();

        auto icon_url_res = Json::requireString(icon_object, "url");
        if (!icon_url_res)
        {
            return Unexpected(std::move(icon_url_res).error());
        }
        const auto icon_url = std::move(icon_url_res).value();

        pack.logoUrl = icon_url;
        QStringView logo_view(icon_url);
        const qsizetype slash = logo_view.lastIndexOf(u'/');
        if (slash >= 0)
        {
            logo_view = logo_view.sliced(slash + 1);
        }
        const qsizetype dot = logo_view.indexOf(u'.');
        if (dot >= 0)
        {
            logo_view = logo_view.first(dot);
        }
        pack.logoName = logo_view.toString();
    }
    else
    {
        pack.logoUrl = u"null"_s;
        pack.logoName = u"null"_s;
    }

    pack.broken = false;
    new_packs.append(pack);
    return new_packs;
}
}  // namespace

Technic::ListModel::ListModel(QObject* parent)
    : QAbstractListModel(parent),
      m_logos(new LogoCache(u"TechnicPacks"_s, u"Technic Icon Download"_s,
                            u"screenshot-placeholder"_s, LogoCache::Skip::NullName,
                            this))
{
    connect(m_logos, &LogoCache::logoLoaded, this, &ListModel::onLogoLoaded);
}

Technic::ListModel::~ListModel()
{
    if (jobPtr && jobPtr->isRunning())
    {
        jobPtr->disconnect(this);
        jobPtr->abort();
    }
}

QVariant Technic::ListModel::data(const QModelIndex& index, int role) const
{
    const int pos = index.row();
    if (pos >= modpacks.size() || pos < 0 || !index.isValid())
    {
        return {};
    }

    const Modpack& pack = modpacks.at(pos);
    if (role == Qt::DisplayRole)
    {
        return pack.name;
    }
    else if (role == Qt::DecorationRole)
    {
        return m_logos->icon(pack.logoName, pack.logoUrl);
    }
    else if (role == Qt::UserRole)
    {
        return QVariant::fromValue(pack);
    }
    return QVariant();
}

int Technic::ListModel::columnCount(const QModelIndex& parent) const
{
    return parent.isValid() ? 0 : 1;
}

int Technic::ListModel::rowCount(const QModelIndex& parent) const
{
    return parent.isValid() ? 0 : modpacks.size();
}

void Technic::ListModel::searchWithTerm(const QString& term)
{
    if (currentSearchTerm == term &&
        currentSearchTerm.isNull() == term.isNull())
    {
        return;
    }
    currentSearchTerm = term;
    // Only abort a search that is still going, a finished one never reports
    // back. Set the state first, aborting can report back right away.
    if (jobPtr && jobPtr->isRunning())
    {
        searchState = ResetRequested;
        jobPtr->abort();
        return;
    }
    else
    {
        beginResetModel();
        modpacks.clear();
        endResetModel();
        searchState = None;
    }
    performSearch();
}

void Technic::ListModel::performSearch()
{
    NetJob* net_job = new NetJob(u"Technic::Search"_s, APPLICATION->network());
    QString search_url;
    if (currentSearchTerm.isEmpty())
    {
        search_url = u"%1trending?build=%2"_s
                         .arg(BuildConfig.TECHNIC_API_BASE_URL,
                              BuildConfig.TECHNIC_API_BUILD);
        searchMode = List;
    }
    else if (currentSearchTerm.startsWith(
                 "http://api.technicpack.net/modpack/"_L1))
    {
        search_url = u"https://%1?build=%2"_s.arg(
            QStringView(currentSearchTerm).sliced(7),
            BuildConfig.TECHNIC_API_BUILD);
        searchMode = Single;
    }
    else if (currentSearchTerm.startsWith(
                 "https://api.technicpack.net/modpack/"_L1))
    {
        search_url = u"%1?build=%2"_s
                         .arg(currentSearchTerm, BuildConfig.TECHNIC_API_BUILD);
        searchMode = Single;
    }
    else
    {
        // Encode the search, characters like & or # would otherwise end the
        // parameter early
        search_url =
            u"%1search?build=%2&q=%3"_s.arg(
                BuildConfig.TECHNIC_API_BASE_URL, BuildConfig.TECHNIC_API_BUILD,
                QString::fromUtf8(QUrl::toPercentEncoding(currentSearchTerm)));
        searchMode = List;
    }
    net_job->addNetAction(Net::Download::makeByteArray(QUrl(search_url)));
    jobPtr.reset(net_job);
    jobPtr->start();
    QObject::connect(net_job, &NetJob::succeeded, this,
                     &ListModel::searchRequestFinished);
    QObject::connect(net_job, &NetJob::failed, this,
                     &ListModel::searchRequestFailed);
    QObject::connect(net_job, &NetJob::aborted, this,
                     &ListModel::searchRequestFailed);
}

void Technic::ListModel::searchRequestFinished()
{
    auto job = std::move(jobPtr);
    const QByteArray response = job->takeResponse();
    job.reset();

    QJsonParseError parse_error;
    const QJsonDocument doc = QJsonDocument::fromJson(response, &parse_error);
    if (parse_error.error != QJsonParseError::NoError)
    {
        qCWarning(lcModPlatform) << "Error while parsing JSON response from Technic at "
                   << parse_error.offset
                   << " reason: " << parse_error.errorString();
        qCWarning(lcModPlatform) << response;
        return;
    }

    auto packs_res = parseTechnicSearchResults(doc, searchMode == Single);
    if (!packs_res)
    {
        qCCritical(lcModPlatform)
            << "Couldn't parse technic search results:" << packs_res.error();
        return;
    }
    const auto new_packs = std::move(packs_res).value();
    searchState = Finished;

    // When you have a Qt build with assertions turned on, proceeding here will
    // abort the application
    if (new_packs.isEmpty())
    {
        return;
    }

    beginInsertRows(QModelIndex(), modpacks.size(),
                    modpacks.size() + new_packs.size() - 1);
    modpacks.append(new_packs);
    endInsertRows();
}

QString Technic::ListModel::logoPath(const QString& logo, const QString& url)
{
    return m_logos->path(logo, url);
}

void Technic::ListModel::searchRequestFailed()
{
    jobPtr.reset();

    if (searchState == ResetRequested)
    {
        beginResetModel();
        modpacks.clear();
        endResetModel();

        searchState = None;
        performSearch();
    }
    else
    {
        searchState = Finished;
    }
}

void Technic::ListModel::onLogoLoaded(const QString& logo)
{
    for (int i = 0; i < modpacks.size(); i++)
    {
        if (modpacks[i].logoName == logo)
        {
            Q_EMIT dataChanged(createIndex(i, 0), createIndex(i, 0),
                             {Qt::DecorationRole});
        }
    }
}

#include "moc_TechnicModel.cpp"
