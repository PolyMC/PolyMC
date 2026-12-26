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

#include "FtbFilterModel.h"
#include "Logging.h"

#include <QDebug>

#include "modplatform/ftb/FTBPackManifest.h"
#include <MMCStrings.h>

namespace Ftb
{

FilterModel::FilterModel(QObject* parent) : QSortFilterProxyModel(parent)
{
    currentSorting = Sorting::ByPlays;
    sortings.insert(tr("Sort by Plays"), Sorting::ByPlays);
    sortings.insert(tr("Sort by Installs"), Sorting::ByInstalls);
    sortings.insert(tr("Sort by Name"), Sorting::ByName);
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

    const auto index = sourceModel()->index(row, 0, parent);
    const auto pack =
        sourceModel()->data(index, Qt::UserRole).value<FTB::Modpack>();
    return pack.name.contains(searchTerm, Qt::CaseInsensitive);
}

bool FilterModel::lessThan(const QModelIndex& left,
                           const QModelIndex& right) const
{
    const FTB::Modpack left_pack =
        sourceModel()->data(left, Qt::UserRole).value<FTB::Modpack>();
    const FTB::Modpack right_pack =
        sourceModel()->data(right, Qt::UserRole).value<FTB::Modpack>();

    if (currentSorting == ByPlays)
    {
        return left_pack.plays < right_pack.plays;
    }
    else if (currentSorting == ByInstalls)
    {
        return left_pack.installs < right_pack.installs;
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

}  // namespace Ftb

#include "moc_FtbFilterModel.cpp"
