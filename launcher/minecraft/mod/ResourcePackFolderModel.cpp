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

#include "ResourcePackFolderModel.h"

#include <QDir>
#include <QFileInfo>

#include "Application.h"
#include "minecraft/mod/tasks/BasicFolderLoadTask.h"
#include "minecraft/mod/tasks/LocalResourcePackParseTask.h"

using namespace Qt::StringLiterals;

ResourcePackFolderModel::ResourcePackFolderModel(const QString& dir)
    : ResourceFolderModel(QDir(dir), true)
{
    m_column_sort_keys = {SortType::ENABLED,     SortType::NAME,
                          SortType::PACK_FORMAT, SortType::DATE,
                          SortType::PROVIDER,    SortType::DO_UPDATES};
}

QString ResourcePackFolderModel::packFormatToolTip() const
{
    //: The string being explained by this is in the format: ID
    //: (Lower version - Upper version)
    return tr(
        "The resource pack format ID, as well as the Minecraft "
        "versions it was designed for.");
}

QVariant ResourcePackFolderModel::data(const QModelIndex& index, int role) const
{
    if (!validateIndex(index))
    {
        return {};
    }

    const int row = index.row();
    const int column = index.column();
    const ResourcePack& pack = resourceAt<ResourcePack>(row);

    switch (role)
    {
        case Qt::DisplayRole:
            switch (column)
            {
                case NameColumn:
                    return pack.name();
                case PackFormatColumn:
                    return pack.toString();
                case DateColumn:
                    return pack.dateTimeChanged();
                case UpdateColumn:
                    return updateCheckText(row);
                default:
                    return {};
            }

        case Qt::ToolTipRole:
            if (column == PackFormatColumn)
            {
                if (isUpdateLocked(row))
                {
                    return tr("Update checks are disabled for this pack");
                }
                return packFormatToolTip();
            }
            if (column == SourceColumn && pack.metadata())
            {
                return sourceToolTip(row);
            }
            if (column == UpdateColumn)
            {
                return updateCheckToolTip(row);
            }
            return pack.internal_id();

        case Qt::DecorationRole:
            if (column == PackFormatColumn && isUpdateLocked(row))
            {
                return APPLICATION->getThemedIcon(u"status-locked"_s);
            }
            if (column == SourceColumn)
            {
                return sourceIcon(row);
            }
            return {};

        case Qt::CheckStateRole:
            if (column == ActiveColumn)
            {
                return pack.enabled() ? Qt::Checked : Qt::Unchecked;
            }
            return {};
        default:
            return {};
    }
}

QVariant ResourcePackFolderModel::headerData(int section,
                                             Qt::Orientation /*orientation*/,
                                             int role) const
{
    switch (role)
    {
        case Qt::DisplayRole:
            switch (section)
            {
                case ActiveColumn:
                    return QString();
                case NameColumn:
                    return tr("Name");
                case PackFormatColumn:
                    return tr("Pack Format");
                case DateColumn:
                    return tr("Last changed");
                case SourceColumn:
                    return QString();
                case UpdateColumn:
                    return tr("Update checks");
                default:
                    return {};
            }

        case Qt::ToolTipRole:
            switch (section)
            {
                case ActiveColumn:
                    return tr(
                        "Is the resource pack enabled? (Only valid for ZIPs)");
                case NameColumn:
                    return tr("The name of the resource pack.");
                case PackFormatColumn:
                    return packFormatToolTip();
                case DateColumn:
                    return tr(
                        "The date and time this resource pack was last changed "
                        "(or added).");
                case SourceColumn:
                    return tr("The source of the resource pack.");
                case UpdateColumn:
                    return tr("Are update checks enabled?");
                default:
                    return {};
            }
        default:
            return {};
    }
}

int ResourcePackFolderModel::columnCount(const QModelIndex& /*parent*/) const
{
    return NUM_COLUMNS;
}

namespace
{
Resource* createResourcePack(const QFileInfo& entry)
{
    return new ResourcePack(entry);
}
Resource* createResourcePackFromMetadata(const QDir& dir,
                                         const Metadata::ModStruct& metadata)
{
    return new ResourcePack(dir, metadata);
}
}  // namespace

Task* ResourcePackFolderModel::createUpdateTask()
{
    auto* task = new BasicFolderLoadTask(
        m_dir, indexDir(), m_is_indexed, m_first_folder_load,
        createResourcePack, createResourcePackFromMetadata);
    m_first_folder_load = false;
    return task;
}

Task* ResourcePackFolderModel::createParseTask(Resource& resource, int ticket)
{
    return new LocalResourcePackParseTask(ticket, resource.type(),
                                          resource.fileinfo());
}

void ResourcePackFolderModel::applyParseResult(Resource& resource, Task& task)
{
    auto& parse_task = static_cast<LocalResourcePackParseTask&>(task);
    ResourcePackUtils::applyResult(static_cast<ResourcePack&>(resource),
                                   parse_task.takeResult());
}

#include "moc_ResourcePackFolderModel.cpp"
