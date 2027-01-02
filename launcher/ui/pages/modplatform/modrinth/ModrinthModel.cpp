// SPDX-License-Identifier: GPL-3.0-only
/*
 *  PolyMC - Minecraft Launcher
 *  Copyright (c) 2022 flowln <flowlnlnln@gmail.com>
 *  Copyright (C) 2022 Sefa Eyeoglu <contact@scrumplex.net>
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
 *      Copyright 2013-2021 MultiMC Contributors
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

#include "ModrinthModel.h"
#include "Logging.h"

#include "Application.h"
#include "BuildConfig.h"
#include "Json.h"
#include "modplatform/modrinth/ModrinthExtraProjects.h"
#include "modplatform/modrinth/ModrinthAPI.h"
#include "net/Request.h"
#include "ui/widgets/ProjectItem.h"

#include <QDebug>
#include <QJsonParseError>
#include <QMessageBox>
#include <QNetworkRequest>
#include <QPointer>
#include <QSize>
#include <QUrl>

#include <utility>

#include "ui/pages/modplatform/LogoCache.h"

using namespace Qt::StringLiterals;

namespace Modrinth
{

ModpackListModel::ModpackListModel(ModrinthPage* parent)
    : QAbstractListModel(parent),
      m_parent(parent),
      m_logos(new LogoCache(
          u"ModrinthPacks"_s, parent->debugName() + u" Icon Download"_s,
          u"screenshot-placeholder"_s, LogoCache::Skip::EmptyUrl, this)),
      m_extra(new ModrinthExtraProjects(this))
{
    connect(m_logos, &LogoCache::logoLoaded, this,
            &ModpackListModel::onLogoLoaded);
    connect(m_extra, &ModrinthExtraProjects::projectsFound, this,
            &ModpackListModel::onExtraProjects);
}

ModpackListModel::~ModpackListModel()
{
    if (jobPtr && jobPtr->isRunning())
    {
        jobPtr->disconnect(this);
        jobPtr->abort();
    }
}

QString ModpackListModel::debugName() const
{
    return m_parent->debugName();
}

/******** Make data requests ********/

void ModpackListModel::fetchMore(const QModelIndex& parent)
{
    if (parent.isValid())
    {
        return;
    }
    if (nextSearchOffset == 0)
    {
        qCWarning(lcModPlatform) << "fetchMore with 0 offset is wrong...";
        return;
    }
    if (jobPtr && jobPtr->isRunning())
    {
        return;
    }
    performPaginatedSearch();
}

QVariant ModpackListModel::data(const QModelIndex& index, int role) const
{
    const int pos = index.row();
    if (pos >= modpacks.size() || pos < 0 || !index.isValid())
    {
        return {};
    }

    const Modrinth::Modpack& pack = modpacks.at(pos);
    switch (role)
    {
        case Qt::ToolTipRole:
        {
            if (pack.description.length() > 100)
            {
                // some magic to prevent to long tooltips and replace html
                // linebreaks
                QStringView edit = QStringView(pack.description).first(97);
                if (const qsizetype br = edit.lastIndexOf("<br>"_L1); br >= 0)
                {
                    edit = edit.first(br);
                }
                if (const qsizetype space = edit.lastIndexOf(u' '); space >= 0)
                {
                    edit = edit.first(space);
                }
                return QString(edit + "..."_L1);
            }
            return pack.description;
        }
        case Qt::DecorationRole:
        {
            return m_logos->icon(pack.iconName, pack.iconUrl.toString());
        }
        case Qt::UserRole:
        {
            return QVariant::fromValue(pack);
        }
        case Qt::SizeHintRole:
            return QSize(0, 58);
        // Custom data
        case static_cast<int>(UserDataTypes::TITLE):
            return pack.name;
        case static_cast<int>(UserDataTypes::DESCRIPTION):
            return pack.description;
        case static_cast<int>(UserDataTypes::SELECTED):
            return false;
        default:
            break;
    }

    return {};
}

bool ModpackListModel::setData(const QModelIndex& index, const QVariant& value,
                               int role)
{
    if (role != Qt::UserRole)
    {
        return false;
    }

    const int pos = index.row();
    if (pos >= modpacks.size() || pos < 0 || !index.isValid())
    {
        return false;
    }

    modpacks[pos] = value.value<Modrinth::Modpack>();
    Q_EMIT dataChanged(index, index, {role});

    return true;
}

void ModpackListModel::performPaginatedSearch()
{
    if (jobPtr && jobPtr->isRunning())
    {
        jobPtr->disconnect(this);
        jobPtr->abort();
    }
    searchState = None;

    // TODO: Move to standalone API
    NetJob* net_job =
        new NetJob(u"Modrinth::SearchModpack"_s, APPLICATION->network());
    const QString search_url =
        QString(m_parent->api().apiRoot() +
                u"/search?"
                "offset=%1&"
                "limit=%2&"
                "query=%3&"
                "index=%4&"
                "facets=[[\"project_type:modpack\"]]"_s)
            // Encode the search, and fill everything in at once: with chained
            // arg() calls, something like %4 in the search would get replaced
            // by the next one
            .arg(QString::number(nextSearchOffset),
                 QString::number(m_modpacks_per_page),
                 QString::fromUtf8(QUrl::toPercentEncoding(currentSearchTerm)),
                 currentSort);

    net_job->addNetAction(Net::Request::makeByteArray(QUrl(search_url)));

    QObject::connect(net_job, &NetJob::succeeded, this,
                     &ModpackListModel::onSearchSucceeded);
    QObject::connect(net_job, &NetJob::failed, this,
                     &ModpackListModel::searchRequestFailed);
    QObject::connect(net_job, &NetJob::aborted, this,
                     &ModpackListModel::searchRequestAborted);

    jobPtr.reset(net_job);
    jobPtr->start();

    if (nextSearchOffset == 0)
    {
        ModrinthExtraProjects::Filter filter;
        filter.project_type = u"modpack"_s;
        m_extra->search(m_parent->api(), currentSearchTerm, filter);
    }
}

bool ModpackListModel::isListed(const QString& id) const
{
    return m_listedIds.contains(id);
}

void ModpackListModel::onExtraProjects(QList<QJsonObject> projects)
{
    QList<Modrinth::Modpack> packs;
    for (const auto& project : std::as_const(projects))
    {
        Modrinth::Modpack pack;
        if (const auto res =
                Modrinth::loadIndexedPack(pack, project, &m_parent->api());
            !res)
        {
            qCWarning(lcModPlatform)
                << "Failed to parse Modrinth modpack:" << res.error();
            continue;
        }
        if (isListed(pack.id))
        {
            continue;
        }
        m_listedIds.insert(pack.id);

        const auto status = ModrinthExtraProjects::statusLabel(project);
        if (!status.isEmpty())
        {
            pack.description = u"[%1] %2"_s.arg(status, pack.description);
        }
        packs.append(pack);
    }

    if (packs.isEmpty())
    {
        return;
    }

    beginInsertRows(QModelIndex(), 0, packs.size() - 1);
    packs.reserve(packs.size() + modpacks.size());
    packs.append(modpacks);
    modpacks = std::move(packs);
    endInsertRows();
}

void ModpackListModel::onSearchSucceeded()
{
    auto job = std::move(jobPtr);
    const QByteArray response = job->takeResponse();
    job.reset();

    QJsonParseError parse_error{};

    QJsonDocument doc = QJsonDocument::fromJson(response, &parse_error);
    if (parse_error.error != QJsonParseError::NoError)
    {
        qCWarning(lcModPlatform) << "Error while parsing JSON response from " << debugName()
                   << " at " << parse_error.offset
                   << " reason: " << parse_error.errorString();
        qCWarning(lcModPlatform) << response;
        searchState = Finished;
        return;
    }

    searchRequestFinished(doc);
}

void ModpackListModel::refresh()
{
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
        m_listedIds.clear();
        endResetModel();
        searchState = None;
    }
    nextSearchOffset = 0;
    performPaginatedSearch();
}

static QString sortFromIndex(int index, bool& unhandled)
{
    switch (index)
    {
        case 0:
            return u"relevance"_s;
        case 1:
            return u"downloads"_s;
        case 2:
            return u"follows"_s;
        case 3:
            return u"newest"_s;
        case 4:
            return u"updated"_s;
        default:
            unhandled = true;
            qCWarning(lcModPlatform) << u"Unhandled case in sortFromIndex (%1)"_s
                              .arg(QString::number(index));
            break;
    }

    return {};
}

void ModpackListModel::searchWithTerm(const QString& term, const int sort)
{
    bool unhandled = false;
    const auto sort_str = sortFromIndex(sort, unhandled);
    if (unhandled)
    {
        return;
    }

    if (currentSearchTerm == term &&
        currentSearchTerm.isNull() == term.isNull() && currentSort == sort_str)
    {
        return;
    }

    currentSearchTerm = term;
    currentSort = sort_str;

    refresh();
}

QString ModpackListModel::logoPath(const QString& logo, const QString& url)
{
    return m_logos->path(logo, url);
}

QIcon ModpackListModel::cachedLogo(const QString& logo) const
{
    return m_logos ? m_logos->cachedIcon(logo) : QIcon();
}

/******** Request callbacks ********/

void ModpackListModel::onLogoLoaded(const QString& logo)
{
    for (int i = 0; i < modpacks.size(); i++)
    {
        if (modpacks[i].iconName == logo)
        {
            Q_EMIT dataChanged(createIndex(i, 0), createIndex(i, 0),
                             {Qt::DecorationRole});
        }
    }
    Q_EMIT logoLoaded(logo);
}

void ModpackListModel::searchRequestFinished(QJsonDocument& doc)
{
    jobPtr.reset();

    QList<Modrinth::Modpack> new_packs;

    const auto packs = doc.object().value("hits"_L1).toArray();
    for (const auto pack_raw : packs)
    {
        const auto pack_object = pack_raw.toObject();

        Modrinth::Modpack pack;
        if (const auto res =
                Modrinth::loadIndexedPack(pack, pack_object, &m_parent->api());
            !res)
        {
            qCWarning(lcModPlatform)
                << "Failed to parse Modrinth modpack:" << res.error();
            continue;
        }
        // Packs found besides the search may be in it too
        if (!isListed(pack.id))
        {
            m_listedIds.insert(pack.id);
            new_packs.append(pack);
        }
    }

    if (packs.size() < m_modpacks_per_page)
    {
        searchState = Finished;
    }
    else
    {
        nextSearchOffset += m_modpacks_per_page;
        searchState = CanPossiblyFetchMore;
    }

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

void ModpackListModel::searchRequestFailed(QString reason)
{
    qCWarning(lcModPlatform) << u"searchRequestFailed reason: %1"_s.arg(reason);

    bool network_error = false;
    bool api_outdated = false;
    if (jobPtr)
    {
        const auto failed_actions = jobPtr->getFailedActions();
        if (!failed_actions.isEmpty())
        {
            const auto* failed_action = failed_actions.at(0);
            if (failed_action->httpStatusCode() == 409)
            {
                api_outdated = true;
            }
            else if (failed_action->httpStatusCode() == 0)
            {
                network_error = true;
            }
        }
    }
    jobPtr.reset();

    const bool reset_requested = (searchState == ResetRequested);
    searchState = reset_requested ? None : Finished;

    const QPointer<ModpackListModel> guard(this);
    if (network_error)
    {
        // Network error
        QMessageBox::critical(
            m_parent, tr("Error"),
            tr("A network error occurred. Could not load modpacks."));
    }
    else if (api_outdated)
    {
        // 409 Gone, notify user to update
        QMessageBox::critical(
            m_parent, tr("Error"),
            //: %1 is the platform name, %2 is the launcher name
            tr("%1 API version too old!\nPlease update %2!")
                .arg(m_parent->displayName(), QString::fromUtf8(BuildConfig.LAUNCHER_NAME)));
    }

    if (!guard)
    {
        return;
    }

    if (reset_requested && searchState == None && !jobPtr)
    {
        beginResetModel();
        modpacks.clear();
        m_listedIds.clear();
        endResetModel();

        nextSearchOffset = 0;
        performPaginatedSearch();
    }
}

void ModpackListModel::searchRequestAborted()
{
    jobPtr.reset();

    // refresh() aborts the running search to start a new one
    if (searchState == ResetRequested)
    {
        beginResetModel();
        modpacks.clear();
        m_listedIds.clear();
        endResetModel();

        searchState = None;
        nextSearchOffset = 0;
        performPaginatedSearch();
    }
    else
    {
        searchState = Finished;
    }
}

}  // namespace Modrinth

/******** Helpers ********/

#include "moc_ModrinthModel.cpp"
