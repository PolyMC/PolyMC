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

#include "TexturePackFolderModel.h"

#include <QDir>
#include <QFileInfo>

#include "minecraft/mod/TexturePack.h"
#include "minecraft/mod/tasks/BasicFolderLoadTask.h"
#include "minecraft/mod/tasks/LocalTexturePackParseTask.h"

TexturePackFolderModel::TexturePackFolderModel(const QString& dir)
    : ResourceFolderModel(QDir(dir))
{
}

namespace
{
Resource* createTexturePack(const QFileInfo& entry)
{
    return new TexturePack(entry);
}
}  // namespace

Task* TexturePackFolderModel::createUpdateTask()
{
    return new BasicFolderLoadTask(m_dir, createTexturePack);
}

Task* TexturePackFolderModel::createParseTask(Resource& resource)
{
    return new LocalTexturePackParseTask(m_next_resolution_ticket,
                                         resource.type(), resource.fileinfo());
}

void TexturePackFolderModel::onParseSucceeded(int ticket, QString id)
{
    const auto task_it = m_active_parse_tasks.find(ticket);
    if (task_it == m_active_parse_tasks.end())
    {
        return;
    }

    const auto row_it = m_resources_index.constFind(id);
    if (row_it == m_resources_index.constEnd())
    {
        return;
    }
    const int row = row_it.value();

    auto* parse_task =
        static_cast<LocalTexturePackParseTask*>(task_it->second.get());
    Q_ASSERT(parse_task->token() == ticket);

    auto* pack = static_cast<TexturePack*>(m_resources[row].get());
    TexturePackUtils::applyResult(*pack, parse_task->takeResult());
    Q_EMIT dataChanged(index(row), index(row, columnCount(QModelIndex()) - 1));
}

#include "moc_TexturePackFolderModel.cpp"
