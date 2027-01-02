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

#include <QApplication>
#include <QColor>
#include <QDebug>
#include <QPalette>

#include <BuildConfig.h>

#include "ui/pages/modplatform/LogoCache.h"
#include "ui/themes/ThemeUtils.h"

using namespace Qt::StringLiterals;

namespace LegacyFTB
{

namespace
{
QString logoUrl(const QString& logo)
{
    return QString(QString::fromUtf8(BuildConfig.LEGACY_FTB_CDN_BASE_URL) + u"static/%1"_s).arg(logo);
}
}  // namespace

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
    const int row = index.row();
    if (row >= modpacks.size() || row < 0 || !index.isValid())
    {
        return {};
    }

    const Modpack& pack = modpacks.at(row);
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
            QStringView tooltip = QStringView(pack.description).first(97);
            if (const qsizetype br = tooltip.lastIndexOf("<br>"_L1); br >= 0)
            {
                tooltip = tooltip.first(br);
            }
            if (const qsizetype space = tooltip.lastIndexOf(u' '); space >= 0)
            {
                tooltip = tooltip.first(space);
            }
            return QString(tooltip + "..."_L1);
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
            const QColor base = QApplication::palette().color(QPalette::Base);
            return ThemeUtils::ensureContrast(QColor(255, 0, 50), base, 4.5);
        }
        else if (pack.bugged)
        {
            // bugged pack, currently only indicates bugged xml
            const QColor base = QApplication::palette().color(QPalette::Base);
            return ThemeUtils::ensureContrast(QColor(200, 160, 0), base, 4.5);
        }
    }
    else if (role == Qt::UserRole)
    {
        QVariant result;
        result.setValue(pack);
        return result;
    }

    return QVariant();
}

void ListModel::fill(const ModpackList& packs)
{
    beginResetModel();
    this->modpacks = packs;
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

Modpack ListModel::at(int row) const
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
