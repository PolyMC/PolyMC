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

#include "ShaderPackFolderModel.h"

#include <QDir>
#include <QFileInfo>

#include "Application.h"
#include "minecraft/mod/tasks/BasicFolderLoadTask.h"
#include "minecraft/mod/tasks/LocalShaderPackParseTask.h"

using namespace Qt::StringLiterals;

ShaderPackFolderModel::ShaderPackFolderModel(const QString& dir)
    : ResourceFolderModel(QDir(dir), true)
{
    m_column_sort_keys = {SortType::ENABLED, SortType::NAME, SortType::DATE,
                          SortType::PROVIDER, SortType::DO_UPDATES};
}

QVariant ShaderPackFolderModel::data(const QModelIndex& index, int role) const
{
    if (!validateIndex(index))
    {
        return {};
    }

    const int row = index.row();
    const int column = index.column();
    const ShaderPack& pack = resourceAt<ShaderPack>(row);

    switch (role)
    {
        case Qt::DisplayRole:
            switch (column)
            {
                case NameColumn:
                    return pack.name();
                case DateColumn:
                    return pack.dateTimeChanged();
                case UpdateColumn:
                    return updateCheckText(row);
                default:
                    return {};
            }

        case Qt::ToolTipRole:
            if (column == NameColumn && isUpdateLocked(row))
            {
                return tr("Update checks are disabled for this shader pack");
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
            if (column == NameColumn && isUpdateLocked(row))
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

QVariant ShaderPackFolderModel::headerData(int section,
                                           Qt::Orientation /*orientation*/,
                                           int role) const
{
    switch (role)
    {
        case Qt::DisplayRole:
            switch (section)
            {
                case ActiveColumn:
                case SourceColumn:
                    return QString();
                case UpdateColumn:
                    return tr("Update checks");
                case NameColumn:
                    return tr("Name");
                case DateColumn:
                    return tr("Last changed");
                default:
                    return {};
            }

        case Qt::ToolTipRole:
            switch (section)
            {
                case ActiveColumn:
                    return tr("Is the shader pack enabled?");
                case NameColumn:
                    return tr("The name of the shader pack.");
                case DateColumn:
                    return tr(
                        "The date and time this shader pack was last changed "
                        "(or added).");
                case SourceColumn:
                    return tr("The source of the shader pack.");
                case UpdateColumn:
                    return tr("Are update checks enabled?");
                default:
                    return {};
            }
        default:
            return {};
    }
}

int ShaderPackFolderModel::columnCount(const QModelIndex& /*parent*/) const
{
    return NUM_COLUMNS;
}

namespace
{
Resource* createShaderPack(const QFileInfo& entry)
{
    return new ShaderPack(entry);
}
Resource* createShaderPackFromMetadata(const QDir& dir,
                                       const Metadata::ModStruct& metadata)
{
    return new ShaderPack(dir, metadata);
}
}  // namespace

Task* ShaderPackFolderModel::createUpdateTask()
{
    auto* task = new BasicFolderLoadTask(
        m_dir, indexDir(), m_is_indexed, m_first_folder_load, createShaderPack,
        createShaderPackFromMetadata);
    m_first_folder_load = false;
    return task;
}

Task* ShaderPackFolderModel::createParseTask(Resource& resource, int ticket)
{
    return new LocalShaderPackParseTask(ticket, resource.type(),
                                        resource.fileinfo());
}

void ShaderPackFolderModel::applyParseResult(Resource& resource, Task& task)
{
    const auto& parse_task = static_cast<const LocalShaderPackParseTask&>(task);
    static_cast<ShaderPack&>(resource).setPackFormat(parse_task.result());
}

#include "moc_ShaderPackFolderModel.cpp"
