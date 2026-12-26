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

#include <QString>
#include <QVariant>

#include "ResourceFolderModel.h"
#include "ShaderPack.h"

class ShaderPackFolderModel : public ResourceFolderModel
{
    Q_OBJECT

public:
    enum Columns
    {
        ActiveColumn = 0,
        NameColumn,
        DateColumn,
        SourceColumn,
        UpdateColumn,
        NUM_COLUMNS
    };

    explicit ShaderPackFolderModel(const QString& dir);

    [[nodiscard]] QVariant data(const QModelIndex& index,
                                int role = Qt::DisplayRole) const override;
    [[nodiscard]] QVariant headerData(
        int section, Qt::Orientation orientation,
        int role = Qt::DisplayRole) const override;
    [[nodiscard]] int columnCount(const QModelIndex& parent) const override;

    [[nodiscard]] Task* createUpdateTask() override;
    [[nodiscard]] Task* createParseTask(Resource& resource,
                                        int ticket) override;

protected:
    void applyParseResult(Resource& resource, Task& task) override;
};
