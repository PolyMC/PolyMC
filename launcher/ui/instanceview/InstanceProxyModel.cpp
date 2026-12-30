/* Copyright 2013-2021 MultiMC Contributors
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

#include "InstanceProxyModel.h"

#include "InstanceList.h"
#include "InstanceView.h"
#include "Application.h"
#include "minecraft/MinecraftInstance.h"
#include <icons/IconList.h>
#include <settings/SettingsObject.h>

#include <QLocale>
#include <QVariant>

using namespace Qt::StringLiterals;

InstanceProxyModel::InstanceProxyModel(QObject* parent)
    : QSortFilterProxyModel(parent)
{
    m_naturalSort.setNumericMode(true);
    m_naturalSort.setCaseSensitivity(Qt::CaseSensitivity::CaseInsensitive);
    // FIXME: use loaded translation as source of locale instead, hook this up
    // to translation changes
    m_naturalSort.setLocale(QLocale::system());
    m_sortByLastLaunch =
        (APPLICATION->settings()->get(u"InstSortMode"_s).toString() ==
         "LastLaunch"_L1);
    connect(APPLICATION->settings().get(), &SettingsObject::settingChanged,
            this, &InstanceProxyModel::onSettingChanged);
    setDynamicSortFilter(true);
}

void InstanceProxyModel::onSettingChanged(const QString& id,
                                          const QVariant& value)
{
    if (id == "InstSortMode"_L1)
    {
        m_sortByLastLaunch = (value.toString() == "LastLaunch"_L1);
        invalidate();
        sort(0);
    }
}

void InstanceProxyModel::setSearchTerm(const QString& term)
{
    const QString trimmed = term.trimmed();
    if (trimmed == searchTerm)
    {
        return;
    }
#if QT_VERSION >= QT_VERSION_CHECK(6, 10, 0)
    beginFilterChange();
    searchTerm = trimmed;
    endFilterChange(QSortFilterProxyModel::Direction::Rows);
#else
    searchTerm = trimmed;
    invalidateFilter();
#endif
}

QVariant InstanceProxyModel::data(const QModelIndex& index, int role) const
{
    QVariant data = QSortFilterProxyModel::data(index, role);
    if (role == Qt::DecorationRole)
    {
        return QVariant(APPLICATION->icons()->getIcon(data.toString()));
    }
    return data;
}

bool InstanceProxyModel::lessThan(const QModelIndex& left,
                                  const QModelIndex& right) const
{
    const QString left_category =
        left.data(InstanceViewRoles::GroupRole).toString();
    const QString right_category =
        right.data(InstanceViewRoles::GroupRole).toString();
    if (left_category == right_category)
    {
        return subSortLessThan(left, right);
    }
    else
    {
        // FIXME: real group sorting happens in
        // InstanceView::updateGeometries(), see LocaleString
        const int result = left_category.localeAwareCompare(right_category);
        if (result == 0)
        {
            return subSortLessThan(left, right);
        }
        return result < 0;
    }
}

bool InstanceProxyModel::subSortLessThan(const QModelIndex& left,
                                         const QModelIndex& right) const
{
    const auto* left_instance =
        static_cast<const MinecraftInstance*>(left.internalPointer());
    const auto* right_instance =
        static_cast<const MinecraftInstance*>(right.internalPointer());
    if (m_sortByLastLaunch)
    {
        return left_instance->lastLaunch() > right_instance->lastLaunch();
    }
    else
    {
        return m_naturalSort.compare(left_instance->name(),
                                     right_instance->name()) < 0;
    }
}

bool InstanceProxyModel::filterAcceptsRow(int row,
                                          const QModelIndex& parent) const
{
    if (searchTerm.isEmpty())
    {
        return true;
    }

    const QModelIndex index = sourceModel()->index(row, 0, parent);

    const auto name = index.data().toString();
    const auto group = index.data(InstanceList::GroupRole).toString();
    const auto id = index.data(InstanceList::InstanceIDRole).toString();

    // average javascript code:
    return name.contains(searchTerm, Qt::CaseInsensitive) ||
           group.contains(searchTerm, Qt::CaseInsensitive) ||
           id.contains(searchTerm, Qt::CaseInsensitive);
}

#include "moc_InstanceProxyModel.cpp"
