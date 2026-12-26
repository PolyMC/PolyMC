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

Task* TexturePackFolderModel::createParseTask(Resource& resource, int ticket)
{
    return new LocalTexturePackParseTask(ticket, resource.type(),
                                         resource.fileinfo());
}

void TexturePackFolderModel::applyParseResult(Resource& resource, Task& task)
{
    auto& parse_task = static_cast<LocalTexturePackParseTask&>(task);
    TexturePackUtils::applyResult(static_cast<TexturePack&>(resource),
                                  parse_task.takeResult());
}

#include "moc_TexturePackFolderModel.cpp"
