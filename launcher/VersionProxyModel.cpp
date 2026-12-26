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
#include <QSortFilterProxyModel>
#include <QPixmap>
#include <QPixmapCache>
#include <QSignalBlocker>
#include <meta/VersionList.h>

using namespace Qt::StringLiterals;

class VersionFilterModel : public QSortFilterProxyModel
{
    Q_OBJECT
public:
    VersionFilterModel(VersionProxyModel* parent)
        : QSortFilterProxyModel(parent)
    {
        m_parent = parent;
        setSortRole(BaseVersionList::SortRole);
        sort(0, Qt::DescendingOrder);
    }

    bool filterAcceptsRow(int row, const QModelIndex& parent) const override
    {
        const auto& filters = m_parent->filters();
        if (filters.isEmpty())
        {
            return true;
        }
        const QModelIndex index = sourceModel()->index(row, 0, parent);
        for (auto it = filters.cbegin(); it != filters.cend(); ++it)
        {
            const QVariant data = sourceModel()->data(index, it.key());
            const QString match = data.toString();
            if (!it.value()->accepts(match))
            {
                return false;
            }
        }
        return true;
    }

    void filterAboutToChange()
    {
#if QT_VERSION >= QT_VERSION_CHECK(6, 10, 0)
        beginFilterChange();
#endif
    }

    void filterChanged()
    {
#if QT_VERSION >= QT_VERSION_CHECK(6, 10, 0)
        endFilterChange(QSortFilterProxyModel::Direction::Rows);
#else
        invalidateFilter();
#endif
    }

private:
    VersionProxyModel* m_parent;
};

VersionProxyModel::VersionProxyModel(QObject* parent)
    : QAbstractProxyModel(parent)
{
    filterModel = new VersionFilterModel(this);
    connect(filterModel, &QAbstractItemModel::dataChanged, this,
            &VersionProxyModel::sourceDataChanged);
    connect(filterModel, &QAbstractItemModel::rowsAboutToBeInserted, this,
            &VersionProxyModel::sourceRowsAboutToBeInserted);
    connect(filterModel, &QAbstractItemModel::rowsInserted, this,
            &VersionProxyModel::sourceRowsInserted);
    connect(filterModel, &QAbstractItemModel::rowsAboutToBeRemoved, this,
            &VersionProxyModel::sourceRowsAboutToBeRemoved);
    connect(filterModel, &QAbstractItemModel::rowsRemoved, this,
            &VersionProxyModel::sourceRowsRemoved);
    connect(filterModel, &QAbstractItemModel::layoutAboutToBeChanged, this,
            &VersionProxyModel::sourceLayoutAboutToBeChanged);
    connect(filterModel, &QAbstractItemModel::layoutChanged, this,
            &VersionProxyModel::sourceLayoutChanged);
    connect(filterModel, &QAbstractItemModel::modelAboutToBeReset, this,
            &VersionProxyModel::sourceAboutToBeReset);
    connect(filterModel, &QAbstractItemModel::modelReset, this,
            &VersionProxyModel::sourceReset);

    QAbstractProxyModel::setSourceModel(filterModel);
}

QVariant VersionProxyModel::headerData(int section, Qt::Orientation orientation,
                                       int role) const
{
    if (section < 0 || section >= m_columns.size())
    {
        return QVariant();
    }
    if (orientation != Qt::Horizontal)
    {
        return QVariant();
    }
    const auto column = m_columns[section];
    if (role == Qt::DisplayRole)
    {
        switch (column)
        {
            case Name:
                return tr("Version");
            case ParentVersion:
                return tr("Minecraft");  // FIXME: this should come from
                                         // metadata
            case Branch:
                return tr("Branch");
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
            case ParentVersion:
                return tr("Minecraft version");  // FIXME: this should come from
                                                 // metadata
            case Branch:
                return tr("The version's branch");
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
    return QVariant();
}

QVariant VersionProxyModel::data(const QModelIndex& index, int role) const
{
    if (!index.isValid() || index.column() < 0 ||
        index.column() >= m_columns.size())
    {
        return QVariant();
    }
    const auto column = m_columns[index.column()];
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
                    if (version == m_currentVersion)
                    {
                        return tr("%1 (installed)").arg(version);
                    }
                    return version;
                }
                case ParentVersion:
                    return sourceModel()->data(
                        source_index, BaseVersionList::ParentVersionRole);
                case Branch:
                    return sourceModel()->data(source_index,
                                               BaseVersionList::BranchRole);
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
                        ->data(source_index, Meta::VersionList::TimeRole)
                        .toDate();
                default:
                    return QVariant();
            }
        }
        case Qt::ToolTipRole:
        {
            switch (column)
            {
                case Name:
                {
                    if (hasRecommended)
                    {
                        auto value = sourceModel()->data(
                            source_index, BaseVersionList::RecommendedRole);
                        if (value.toBool())
                        {
                            return tr("Recommended");
                        }
                        else if (hasLatest)
                        {
                            value = sourceModel()->data(
                                source_index, BaseVersionList::LatestRole);
                            if (value.toBool())
                            {
                                return tr("Latest");
                            }
                        }
                        else if (index.row() == 0)
                        {
                            return tr("Latest");
                        }
                    }
                    [[fallthrough]];
                }
                default:
                {
                    return sourceModel()->data(source_index,
                                               BaseVersionList::VersionIdRole);
                }
            }
        }
        case Qt::DecorationRole:
        {
            switch (column)
            {
                case Name:
                {
                    if (hasRecommended)
                    {
                        auto value = sourceModel()->data(
                            source_index, BaseVersionList::RecommendedRole);
                        if (value.toBool())
                        {
                            return APPLICATION->getThemedIcon(u"star"_s);
                        }
                        else if (hasLatest)
                        {
                            value = sourceModel()->data(
                                source_index, BaseVersionList::LatestRole);
                            if (value.toBool())
                            {
                                return APPLICATION->getThemedIcon(u"bug"_s);
                            }
                        }
                        else if (index.row() == 0)
                        {
                            return APPLICATION->getThemedIcon(u"bug"_s);
                        }
                        QPixmap pixmap;
                        QPixmapCache::find(u"placeholder"_s, &pixmap);
                        if (!pixmap)
                        {
                            QPixmap placeholder(16, 16);
                            placeholder.fill(Qt::transparent);
                            QPixmapCache::insert(u"placeholder"_s, placeholder);
                            return placeholder;
                        }
                        return pixmap;
                    }
                    [[fallthrough]];
                }
                default:
                {
                    return QVariant();
                }
            }
        }
        default:
        {
            if (roles.contains((BaseVersionList::ModelRoles)role))
            {
                return sourceModel()->data(source_index, role);
            }
            return QVariant();
        }
    }
}

QModelIndex VersionProxyModel::parent(const QModelIndex& /*child*/) const
{
    return QModelIndex();
}

QModelIndex VersionProxyModel::mapFromSource(const QModelIndex& source) const
{
    if (source.isValid())
    {
        return index(source.row(), 0);
    }
    return QModelIndex();
}

QModelIndex VersionProxyModel::mapToSource(const QModelIndex& proxy) const
{
    if (proxy.isValid())
    {
        return sourceModel()->index(proxy.row(), 0);
    }
    return QModelIndex();
}

QModelIndex VersionProxyModel::index(int row, int column,
                                     const QModelIndex& parent) const
{
    // no trees here... shoo
    if (parent.isValid())
    {
        return QModelIndex();
    }
    if (row < 0 || row >= sourceModel()->rowCount())
    {
        return QModelIndex();
    }
    if (column < 0 || column >= columnCount())
    {
        return QModelIndex();
    }
    return QAbstractItemModel::createIndex(row, column);
}

int VersionProxyModel::columnCount(const QModelIndex& parent) const
{
    return parent.isValid() ? 0 : m_columns.size();
}

int VersionProxyModel::rowCount(const QModelIndex& parent) const
{
    if (parent.isValid())
    {
        return 0;
    }
    return sourceModel()->rowCount();
}

void VersionProxyModel::sourceDataChanged(const QModelIndex& first,
                                          const QModelIndex& last)
{
    if (first.parent() != last.parent() || m_columns.isEmpty())
    {
        return;
    }

    // whole row is getting changed
    const QModelIndex top_left = createIndex(first.row(), 0);
    const QModelIndex bottom_right = createIndex(last.row(), columnCount() - 1);
    Q_EMIT dataChanged(top_left, bottom_right);
}

void VersionProxyModel::setSourceModel(QAbstractItemModel* model)
{
    auto* version_list = qobject_cast<BaseVersionList*>(model);
    beginResetModel();

    m_columns.clear();
    hasRecommended = false;
    hasLatest = false;
    if (!version_list)
    {
        roles.clear();
        {
            QSignalBlocker blocker(filterModel);
            filterModel->setSourceModel(version_list);
        }
        endResetModel();
        return;
    }

    roles = version_list->providesRoles();
    if (roles.contains(BaseVersionList::VersionRole))
    {
        m_columns.push_back(Name);
    }
    /*
    if(roles.contains(BaseVersionList::ParentVersionRole))
    {
        m_columns.push_back(ParentVersion);
    }
    */
    if (roles.contains(BaseVersionList::ArchitectureRole))
    {
        m_columns.push_back(Architecture);
    }
    if (roles.contains(BaseVersionList::PathRole))
    {
        m_columns.push_back(Path);
    }
    if (roles.contains(Meta::VersionList::TimeRole))
    {
        m_columns.push_back(Time);
    }
    if (roles.contains(BaseVersionList::BranchRole))
    {
        m_columns.push_back(Branch);
    }
    if (roles.contains(BaseVersionList::TypeRole))
    {
        m_columns.push_back(Type);
    }
    if (roles.contains(BaseVersionList::RecommendedRole))
    {
        hasRecommended = true;
    }
    if (roles.contains(BaseVersionList::LatestRole))
    {
        hasLatest = true;
    }
    {
        QSignalBlocker blocker(filterModel);
        filterModel->setSourceModel(version_list);
    }

    endResetModel();
}

QModelIndex VersionProxyModel::getRecommended() const
{
    if (!roles.contains(BaseVersionList::RecommendedRole))
    {
        return index(0, 0);
    }
    int recommended = 0;
    for (int i = 0; i < rowCount(); i++)
    {
        const auto value = sourceModel()->data(
            mapToSource(index(i, 0)), BaseVersionList::RecommendedRole);
        if (value.toBool())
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
        const auto value = sourceModel()->data(mapToSource(index(i, 0)),
                                               BaseVersionList::VersionRole);
        if (value.toString() == version)
        {
            return index(i, 0);
        }
    }
    return QModelIndex();
}

void VersionProxyModel::clearFilters()
{
    filterModel->filterAboutToChange();
    m_filters.clear();
    filterModel->filterChanged();
}

void VersionProxyModel::setFilter(const BaseVersionList::ModelRoles column,
                                  Filter* filter)
{
    filterModel->filterAboutToChange();
    if (filter)
    {
        m_filters[column].reset(filter);
    }
    else
    {
        m_filters.remove(column);
    }
    filterModel->filterChanged();
}

const VersionProxyModel::FilterMap& VersionProxyModel::filters() const
{
    return m_filters;
}

void VersionProxyModel::sourceAboutToBeReset()
{
    beginResetModel();
}

void VersionProxyModel::sourceReset()
{
    endResetModel();
}

void VersionProxyModel::sourceRowsAboutToBeInserted(const QModelIndex& parent,
                                                    int first, int last)
{
    beginInsertRows(parent, first, last);
}

void VersionProxyModel::sourceRowsInserted(const QModelIndex& /*parent*/,
                                           int /*first*/, int /*last*/)
{
    endInsertRows();
}

void VersionProxyModel::sourceRowsAboutToBeRemoved(const QModelIndex& parent,
                                                   int first, int last)
{
    beginRemoveRows(parent, first, last);
}

void VersionProxyModel::sourceRowsRemoved(const QModelIndex& /*parent*/,
                                          int /*first*/, int /*last*/)
{
    endRemoveRows();
}

void VersionProxyModel::sourceLayoutAboutToBeChanged(
    const QList<QPersistentModelIndex>& /*parents*/,
    QAbstractItemModel::LayoutChangeHint hint)
{
    Q_EMIT layoutAboutToBeChanged({}, hint);
    m_layoutChangePersistentIndexes.clear();
    m_layoutChangeSourceIndexes.clear();
    const auto persistent_indexes = persistentIndexList();
    m_layoutChangePersistentIndexes.reserve(persistent_indexes.size());
    m_layoutChangeSourceIndexes.reserve(persistent_indexes.size());
    for (const QModelIndex& proxy_persistent_index : persistent_indexes)
    {
        m_layoutChangePersistentIndexes.append(proxy_persistent_index);
        m_layoutChangeSourceIndexes.append(
            QPersistentModelIndex(mapToSource(proxy_persistent_index)));
    }
}

void VersionProxyModel::sourceLayoutChanged(
    const QList<QPersistentModelIndex>& /*parents*/,
    QAbstractItemModel::LayoutChangeHint hint)
{
    QModelIndexList updated_indexes;
    updated_indexes.reserve(m_layoutChangePersistentIndexes.size());
    for (int i = 0; i < m_layoutChangePersistentIndexes.size(); ++i)
    {
        const QModelIndex& old_proxy_index =
            m_layoutChangePersistentIndexes.at(i);
        const QPersistentModelIndex& source_index =
            m_layoutChangeSourceIndexes.at(i);
        if (source_index.isValid())
        {
            updated_indexes.append(
                index(source_index.row(), old_proxy_index.column()));
        }
        else
        {
            updated_indexes.append(QModelIndex());
        }
    }
    changePersistentIndexList(m_layoutChangePersistentIndexes, updated_indexes);
    m_layoutChangePersistentIndexes.clear();
    m_layoutChangeSourceIndexes.clear();
    Q_EMIT layoutChanged({}, hint);
}

void VersionProxyModel::setCurrentVersion(const QString& version)
{
    if (m_currentVersion == version)
    {
        return;
    }
    m_currentVersion = version;
    const int rows = rowCount();
    const int name_column = static_cast<int>(m_columns.indexOf(Name));
    if (rows > 0 && name_column >= 0)
    {
        Q_EMIT dataChanged(index(0, name_column), index(rows - 1, name_column),
                           {Qt::DisplayRole});
    }
}

#include "VersionProxyModel.moc"

#include "moc_VersionProxyModel.cpp"
