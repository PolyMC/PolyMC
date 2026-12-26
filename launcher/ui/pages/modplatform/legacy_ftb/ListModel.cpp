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

#include "ListModel.h"
#include "Logging.h"

#include <MMCStrings.h>
#include <Version.h>

#include <QColor>
#include <QDebug>

#include <BuildConfig.h>

#include "ui/pages/modplatform/LogoCache.h"

using namespace Qt::StringLiterals;

namespace LegacyFTB
{

namespace
{
QString logoUrl(const QString& logo)
{
    return QString(BuildConfig.LEGACY_FTB_CDN_BASE_URL + u"static/%1"_s).arg(logo);
}
}  // namespace

FilterModel::FilterModel(QObject* parent) : QSortFilterProxyModel(parent)
{
    currentSorting = Sorting::ByGameVersion;
    sortings.insert(tr("Sort by Name"), Sorting::ByName);
    sortings.insert(tr("Sort by Game Version"), Sorting::ByGameVersion);
}

bool FilterModel::lessThan(const QModelIndex& left,
                           const QModelIndex& right) const
{
    Modpack leftPack = sourceModel()->data(left, Qt::UserRole).value<Modpack>();
    Modpack rightPack =
        sourceModel()->data(right, Qt::UserRole).value<Modpack>();

    if (currentSorting == Sorting::ByGameVersion)
    {
        Version lv(leftPack.mcVersion);
        Version rv(rightPack.mcVersion);
        return lv < rv;
    }
    else if (currentSorting == Sorting::ByName)
    {
        return Strings::naturalCompare(leftPack.name, rightPack.name,
                                       Qt::CaseSensitive) > 0;
    }

    // UHM, some inavlid value set?!
    qCWarning(lcModPlatform) << "Invalid sorting set!";
    return false;
}

bool FilterModel::filterAcceptsRow(int /*sourceRow*/,
                                   const QModelIndex& /*sourceParent*/) const
{
    return true;
}

const QMap<QString, FilterModel::Sorting> FilterModel::getAvailableSortings()
{
    return sortings;
}

QString FilterModel::translateCurrentSorting()
{
    return sortings.key(currentSorting);
}

void FilterModel::setSorting(Sorting s)
{
    currentSorting = s;
    invalidate();
}

FilterModel::Sorting FilterModel::getCurrentSorting()
{
    return currentSorting;
}

ListModel::ListModel(QObject* parent)
    : QAbstractListModel(parent),
      m_logos(new LogoCache(u"FTBPacks"_s, u"FTB Icon Download for"_s,
                            u"screenshot-placeholder"_s, LogoCache::Skip::Nothing,
                            this))
{
    connect(m_logos, &LogoCache::logoLoaded, this, &ListModel::onLogoLoaded);
}

ListModel::~ListModel()
{
}

QString ListModel::translatePackType(PackType type) const
{
    switch (type)
    {
        case PackType::Public:
            return tr("Public Modpack");
        case PackType::ThirdParty:
            return tr("Third Party Modpack");
        case PackType::Private:
            return tr("Private Modpack");
    }
    qCWarning(lcModPlatform) << "Unknown FTB modpack type:" << int(type);
    return QString();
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
    int pos = index.row();
    if (pos >= modpacks.size() || pos < 0 || !index.isValid())
    {
        return {};
    }

    Modpack pack = modpacks.at(pos);
    if (role == Qt::DisplayRole)
    {
        return QString(pack.name + u"\n"_s + translatePackType(pack.type));
    }
    else if (role == Qt::ToolTipRole)
    {
        if (pack.description.length() > 100)
        {
            // some magic to prevent to long tooltips and replace html
            // linebreaks
            QString edit = pack.description.left(97);
            edit = edit.left(edit.lastIndexOf(u"<br>"_s))
                       .left(edit.lastIndexOf(u" "_s))
                       .append(u"..."_s);
            return edit;
        }
        return pack.description;
    }
    else if (role == Qt::DecorationRole)
    {
        return m_logos->icon(pack.logo, logoUrl(pack.logo));
    }
    else if (role == Qt::ForegroundRole)
    {
        if (pack.broken)
        {
            // FIXME: Hardcoded color
            return QColor(255, 0, 50);
        }
        else if (pack.bugged)
        {
            // FIXME: Hardcoded color
            // bugged pack, currently only indicates bugged xml
            return QColor(244, 229, 66);
        }
    }
    else if (role == Qt::UserRole)
    {
        QVariant v;
        v.setValue(pack);
        return v;
    }

    return QVariant();
}

void ListModel::fill(ModpackList newModpacks)
{
    beginResetModel();
    this->modpacks = newModpacks;
    endResetModel();
}

void ListModel::addPack(const Modpack& modpack)
{
    beginInsertRows(QModelIndex(), modpacks.size(), modpacks.size());
    this->modpacks.append(modpack);
    endInsertRows();
}

void ListModel::clear()
{
    beginResetModel();
    modpacks.clear();
    endResetModel();
}

Modpack ListModel::at(int row)
{
    return modpacks.at(row);
}

void ListModel::remove(int row)
{
    if (row < 0 || row >= modpacks.size())
    {
        qCWarning(lcModPlatform) << "Attempt to remove FTB modpacks with invalid row" << row;
        return;
    }
    beginRemoveRows(QModelIndex(), row, row);
    modpacks.removeAt(row);
    endRemoveRows();
}

void ListModel::onLogoLoaded(const QString& logo)
{
    for (int i = 0; i < modpacks.size(); i++)
    {
        if (modpacks[i].logo == logo)
        {
            Q_EMIT dataChanged(createIndex(i, 0), createIndex(i, 0),
                             {Qt::DecorationRole});
        }
    }
}

QString ListModel::logoPath(const QString& logo)
{
    return m_logos->path(logo, logoUrl(logo));
}

Qt::ItemFlags ListModel::flags(const QModelIndex& index) const
{
    return QAbstractListModel::flags(index);
}

}  // namespace LegacyFTB

#include "moc_ListModel.cpp"
