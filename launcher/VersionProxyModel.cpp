// SPDX-License-Identifier: GPL-3.0-only
/*
 *  PolyMC - Minecraft Launcher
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

#include "VersionProxyModel.h"

#include "Application.h"

#include <QDate>
#include <QPixmap>
#include <QPixmapCache>

using namespace Qt::StringLiterals;

VersionProxyModel::VersionProxyModel(QObject* parent)
    : QSortFilterProxyModel(parent)
{
    setSortRole(BaseVersionList::SortRole);
    sort(0, Qt::DescendingOrder);
}

bool VersionProxyModel::filterAcceptsRow(int row,
                                         const QModelIndex& parent) const
{
    if (m_filters.isEmpty())
    {
        return true;
    }
    const QModelIndex idx = sourceModel()->index(row, 0, parent);
    for (auto it = m_filters.cbegin(); it != m_filters.cend(); ++it)
    {
        const QString match = sourceModel()->data(idx, it.key()).toString();
        if (!it.value().accepts(match))
        {
            return false;
        }
    }
    return true;
}

QVariant VersionProxyModel::headerData(int section, Qt::Orientation orientation,
                                       int role) const
{
    if (section < 0 || section >= m_columns.size() ||
        orientation != Qt::Horizontal)
    {
        return {};
    }
    const Column column = m_columns[section];
    if (role == Qt::DisplayRole)
    {
        switch (column)
        {
            case Name:
                return tr("Version");
            case Type:
                return tr("Type");
            case Architecture:
                return tr("Architecture");
            case Path:
                return tr("Path");
            case Time:
                return tr("Released");
        }
    }
    else if (role == Qt::ToolTipRole)
    {
        switch (column)
        {
            case Name:
                return tr("The name of the version.");
            case Type:
                return tr("The version's type");
            case Architecture:
                return tr("CPU Architecture");
            case Path:
                return tr("Filesystem path to this version");
            case Time:
                return tr("Release date of this version");
        }
    }
    return {};
}

QVariant VersionProxyModel::data(const QModelIndex& index, int role) const
{
    if (!index.isValid() || index.column() < 0 ||
        index.column() >= m_columns.size())
    {
        return {};
    }
    const Column column = m_columns[index.column()];
    const QModelIndex source_index = mapToSource(index);
    switch (role)
    {
        case Qt::DisplayRole:
        {
            switch (column)
            {
                case Name:
                {
                    const QString version =
                        sourceModel()
                            ->data(source_index, BaseVersionList::VersionRole)
                            .toString();
                    if (version == m_current_version)
                    {
                        return tr("%1 (installed)").arg(version);
                    }
                    return version;
                }
                case Type:
                    return sourceModel()->data(source_index,
                                               BaseVersionList::TypeRole);
                case Architecture:
                    return sourceModel()->data(
                        source_index, BaseVersionList::ArchitectureRole);
                case Path:
                    return sourceModel()->data(source_index,
                                               BaseVersionList::PathRole);
                case Time:
                    return sourceModel()
                        ->data(source_index, BaseVersionList::TimeRole)
                        .toDate();
            }
            return {};
        }
        case Qt::ToolTipRole:
        {
            if (column == Name && m_has_recommended)
            {
                if (sourceModel()
                        ->data(source_index, BaseVersionList::RecommendedRole)
                        .toBool())
                {
                    return tr("Recommended");
                }
                if (index.row() == 0)
                {
                    return tr("Latest");
                }
            }
            return sourceModel()->data(source_index,
                                       BaseVersionList::VersionIdRole);
        }
        case Qt::DecorationRole:
        {
            if (column != Name || !m_has_recommended)
            {
                return {};
            }
            if (sourceModel()
                    ->data(source_index, BaseVersionList::RecommendedRole)
                    .toBool())
            {
                return APPLICATION->getThemedIcon(u"star"_s);
            }
            if (index.row() == 0)
            {
                return APPLICATION->getThemedIcon(u"bug"_s);
            }
            QPixmap pixmap;
            if (!QPixmapCache::find(u"placeholder"_s, &pixmap))
            {
                QPixmap placeholder(16, 16);
                placeholder.fill(Qt::transparent);
                QPixmapCache::insert(u"placeholder"_s, placeholder);
                return placeholder;
            }
            return pixmap;
        }
        default:
        {
            if (m_roles.contains(role))
            {
                return sourceModel()->data(source_index, role);
            }
            return {};
        }
    }
}

void VersionProxyModel::setSourceModel(QAbstractItemModel* model)
{
    auto* version_list = qobject_cast<BaseVersionList*>(model);
    m_columns.clear();
    m_roles.clear();
    m_has_recommended = false;

    if (version_list)
    {
        m_roles = version_list->providesRoles();
        if (m_roles.contains(BaseVersionList::VersionRole))
        {
            m_columns.push_back(Name);
        }
        if (m_roles.contains(BaseVersionList::ArchitectureRole))
        {
            m_columns.push_back(Architecture);
        }
        if (m_roles.contains(BaseVersionList::PathRole))
        {
            m_columns.push_back(Path);
        }
        if (m_roles.contains(BaseVersionList::TimeRole))
        {
            m_columns.push_back(Time);
        }
        if (m_roles.contains(BaseVersionList::TypeRole))
        {
            m_columns.push_back(Type);
        }
        m_has_recommended = m_roles.contains(BaseVersionList::RecommendedRole);
    }

    QSortFilterProxyModel::setSourceModel(version_list);
}

QModelIndex VersionProxyModel::getRecommended() const
{
    if (!m_has_recommended)
    {
        return index(0, 0);
    }
    int recommended = 0;
    const int rows = rowCount();
    for (int i = 0; i < rows; i++)
    {
        if (sourceModel()
                ->data(mapToSource(index(i, 0)),
                       BaseVersionList::RecommendedRole)
                .toBool())
        {
            recommended = i;
        }
    }
    return index(recommended, 0);
}

QModelIndex VersionProxyModel::getVersion(const QString& version) const
{
    const int rows = rowCount();
    for (int i = 0; i < rows; i++)
    {
        if (sourceModel()
                ->data(mapToSource(index(i, 0)), BaseVersionList::VersionRole)
                .toString() == version)
        {
            return index(i, 0);
        }
    }
    return {};
}

void VersionProxyModel::clearFilters()
{
#if QT_VERSION >= QT_VERSION_CHECK(6, 10, 0)
    beginFilterChange();
    m_filters.clear();
    endFilterChange(QSortFilterProxyModel::Direction::Rows);
#else
    m_filters.clear();
    invalidateFilter();
#endif
}

void VersionProxyModel::setFilter(BaseVersionList::ModelRoles column,
                                  VersionFilter filter)
{
#if QT_VERSION >= QT_VERSION_CHECK(6, 10, 0)
    beginFilterChange();
    m_filters.insert(column, std::move(filter));
    endFilterChange(QSortFilterProxyModel::Direction::Rows);
#else
    m_filters.insert(column, std::move(filter));
    invalidateFilter();
#endif
}

void VersionProxyModel::setCurrentVersion(const QString& version)
{
    if (m_current_version == version)
    {
        return;
    }
    m_current_version = version;
    const int rows = rowCount();
    const int name_column = static_cast<int>(m_columns.indexOf(Name));
    if (rows > 0 && name_column >= 0)
    {
        Q_EMIT dataChanged(index(0, name_column), index(rows - 1, name_column),
                           {Qt::DisplayRole});
    }
}

#include "moc_VersionProxyModel.cpp"
