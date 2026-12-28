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

#pragma once

#include <QList>
#include <QSortFilterProxyModel>
#include <QString>
#include <QStringList>

class PackFilterProxyModel : public QSortFilterProxyModel
{
    Q_OBJECT

public:
    using MatchFn = bool (*)(const QModelIndex& index, const QString& term);
    using LessThanFn = bool (*)(const QModelIndex& left,
                                const QModelIndex& right);

    struct SortOption
    {
        QString label;
        LessThanFn less_than = nullptr;
    };

    explicit PackFilterProxyModel(QList<SortOption> sortings,
                                  MatchFn matcher = nullptr,
                                  QObject* parent = nullptr);

    QStringList sortLabels() const;
    int currentSorting() const noexcept
    {
        return m_sorting;
    }
    void setSorting(int index);
    void setSearchTerm(const QString& term);

protected:
    bool filterAcceptsRow(int row, const QModelIndex& parent) const override;
    bool lessThan(const QModelIndex& left,
                  const QModelIndex& right) const override;

private:
    QList<SortOption> m_sortings;
    MatchFn m_matcher = nullptr;
    int m_sorting = 0;
    QString m_search_term;
};
