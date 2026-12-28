// SPDX-License-Identifier: GPL-3.0-only
/*
 *  PolyMC - Minecraft Launcher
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
 */

#include "PackFilterProxyModel.h"

#include <utility>

PackFilterProxyModel::PackFilterProxyModel(QList<SortOption> sortings,
                                           MatchFn matcher, QObject* parent)
    : QSortFilterProxyModel(parent),
      m_sortings(std::move(sortings)),
      m_matcher(matcher)
{
}

QStringList PackFilterProxyModel::sortLabels() const
{
    QStringList labels;
    labels.reserve(m_sortings.size());
    for (const SortOption& opt : m_sortings)
    {
        labels.append(opt.label);
    }
    return labels;
}

void PackFilterProxyModel::setSorting(int index)
{
    if (index < 0 || index >= m_sortings.size())
    {
        return;
    }
    m_sorting = index;
    invalidate();
}

void PackFilterProxyModel::setSearchTerm(const QString& term)
{
    m_search_term = term.trimmed();
    invalidate();
}

bool PackFilterProxyModel::filterAcceptsRow(int row,
                                            const QModelIndex& parent) const
{
    if (!m_matcher || m_search_term.isEmpty())
    {
        return true;
    }
    return m_matcher(sourceModel()->index(row, 0, parent), m_search_term);
}

bool PackFilterProxyModel::lessThan(const QModelIndex& left,
                                    const QModelIndex& right) const
{
    if (m_sorting < 0 || m_sorting >= m_sortings.size() ||
        !m_sortings[m_sorting].less_than)
    {
        return false;
    }
    return m_sortings[m_sorting].less_than(left, right);
}

#include "moc_PackFilterProxyModel.cpp"
