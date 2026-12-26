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

#include "AtlFilterModel.h"
#include "Logging.h"

#include <QDebug>

#include <modplatform/atlauncher/ATLPackIndex.h>
#include <Version.h>
#include <MMCStrings.h>

using namespace Qt::StringLiterals;

namespace Atl
{

FilterModel::FilterModel(QObject* parent) : QSortFilterProxyModel(parent)
{
    currentSorting = Sorting::ByPopularity;
    sortings.insert(tr("Sort by Popularity"), Sorting::ByPopularity);
    sortings.insert(tr("Sort by Name"), Sorting::ByName);
    sortings.insert(tr("Sort by Game Version"), Sorting::ByGameVersion);

    searchTerm = u""_s;
}

const QMap<QString, FilterModel::Sorting> FilterModel::getAvailableSortings()
    const
{
    return sortings;
}

QString FilterModel::translateCurrentSorting() const
{
    return sortings.key(currentSorting);
}

void FilterModel::setSorting(Sorting sorting)
{
    currentSorting = sorting;
    invalidate();
}

FilterModel::Sorting FilterModel::getCurrentSorting() const
{
    return currentSorting;
}

void FilterModel::setSearchTerm(const QString& term)
{
    searchTerm = term.trimmed();
    invalidate();
}

bool FilterModel::filterAcceptsRow(int row, const QModelIndex& parent) const
{
    if (searchTerm.isEmpty())
    {
        return true;
    }

    const QModelIndex index = sourceModel()->index(row, 0, parent);
    const auto pack = sourceModel()
                          ->data(index, Qt::UserRole)
                          .value<ATLauncher::IndexedPack>();
    return pack.name.contains(searchTerm, Qt::CaseInsensitive);
}

bool FilterModel::lessThan(const QModelIndex& left,
                           const QModelIndex& right) const
{
    const auto left_pack = sourceModel()
                               ->data(left, Qt::UserRole)
                               .value<ATLauncher::IndexedPack>();
    const auto right_pack = sourceModel()
                                ->data(right, Qt::UserRole)
                                .value<ATLauncher::IndexedPack>();

    if (currentSorting == ByPopularity)
    {
        return left_pack.position > right_pack.position;
    }
    else if (currentSorting == ByGameVersion)
    {
        const Version left_version(left_pack.versions.at(0).minecraft);
        const Version right_version(right_pack.versions.at(0).minecraft);
        return left_version < right_version;
    }
    else if (currentSorting == ByName)
    {
        return Strings::naturalCompare(left_pack.name, right_pack.name,
                                       Qt::CaseSensitive) > 0;
    }

    // Invalid sorting set, somehow...
    qCWarning(lcModPlatform) << "Invalid sorting set!";
    return false;
}

}  // namespace Atl

#include "moc_AtlFilterModel.cpp"
