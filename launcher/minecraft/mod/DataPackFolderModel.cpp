// SPDX-License-Identifier: GPL-3.0-only
/*
 *  PolyMC - Minecraft Launcher
 *  Copyright (c) 2026 crueter <crueter@crueter.xyz>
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

#include "DataPackFolderModel.h"

#include <QFileInfo>

#include "minecraft/mod/tasks/BasicFolderLoadTask.h"

DataPackFolderModel::DataPackFolderModel(const QString& dir)
    : ResourcePackFolderModel(dir)
{
}

QString DataPackFolderModel::packFormatToolTip() const
{
    //: The string being explained by this is in the format: ID
    //: (Lower version - Upper version)
    return tr(
        "The data pack format ID, as well as the Minecraft "
        "versions it was designed for.");
}

QVariant DataPackFolderModel::headerData(int section,
                                         Qt::Orientation orientation,
                                         int role) const
{
    if (role == Qt::ToolTipRole)
    {
        switch (section)
        {
            case ActiveColumn:
                return tr("Is the data pack enabled? (Only valid for ZIPs)");
            case NameColumn:
                return tr("The name of the data pack.");
            case PackFormatColumn:
                return packFormatToolTip();
            case DateColumn:
                return tr(
                    "The date and time this data pack was last changed (or "
                    "added).");
            case SourceColumn:
                return tr("The source of the data pack.");
            case UpdateColumn:
                return tr("Are update checks enabled?");
            default:
                return {};
        }
    }
    return ResourcePackFolderModel::headerData(section, orientation, role);
}

namespace
{
Resource* createDataPack(const QFileInfo& entry)
{
    return new DataPack(entry);
}
Resource* createDataPackFromMetadata(const QDir& dir,
                                     const Metadata::ModStruct& metadata)
{
    return new DataPack(dir, metadata);
}
}  // namespace

Task* DataPackFolderModel::createUpdateTask()
{
    auto* task = new BasicFolderLoadTask(
        m_dir, indexDir(), m_is_indexed, m_first_folder_load, createDataPack,
        createDataPackFromMetadata);
    m_first_folder_load = false;
    return task;
}

#include "moc_DataPackFolderModel.cpp"
