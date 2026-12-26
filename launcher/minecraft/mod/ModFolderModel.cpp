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

#include "ModFolderModel.h"

#include <QChar>
#include <QSet>
#include <QString>
#include <utility>

#include "Application.h"
#include "minecraft/mod/tasks/LocalModParseTask.h"
#include "minecraft/mod/tasks/ModFolderLoadTask.h"
#include "modplatform/ModIndex.h"
#include "modplatform/modrinth/ModrinthSource.h"

using namespace Qt::StringLiterals;

ModFolderModel::ModFolderModel(const QString& dir, bool indexed)
    : ResourceFolderModel(QDir(dir)), m_is_indexed(indexed)
{
    m_column_sort_keys = {SortType::ENABLED,  SortType::NAME,
                          SortType::VERSION,  SortType::DATE,
                          SortType::PROVIDER, SortType::DO_UPDATES};
}

QVariant ModFolderModel::data(const QModelIndex& index, int role) const
{
    if (!validateIndex(index))
    {
        return {};
    }

    const int row = index.row();
    const int column = index.column();

    switch (role)
    {
        case Qt::DisplayRole:
            switch (column)
            {
                case NameColumn:
                    return m_resources[row]->name();
                case VersionColumn:
                {
                    switch (m_resources[row]->type())
                    {
                        case ResourceType::FOLDER:
                            return tr("Folder");
                        case ResourceType::SINGLEFILE:
                            return tr("File");
                        default:
                            break;
                    }
                    return at(row)->version();
                }
                case DateColumn:
                    return m_resources[row]->dateTimeChanged();
                case ModUpdateColumn:
                    if (at(row)->metadata() &&
                        at(row)->metadata()->hasDoUpdates() &&
                        at(row)->metadata()->do_updates == "true"_L1)
                    {
                        return QChar(11123);
                    }
                    else if (!at(row)->metadata())
                    {
                        return QChar(11198);
                    }
                    return QString();
                default:
                    return QVariant();
            }

        case Qt::ToolTipRole:
            if (column == VersionColumn && isUpdateLocked(row))
            {
                return tr("Update checks are disabled for this mod");
            }
            if (column == SourceColumn && at(row)->metadata())
            {
                return sourceToolTip(row);
            }
            return m_resources[row]->internal_id();

        // Like Prism Launcher, show a lock next to the version of mods that
        // don't update, such as the mods of a modpack
        case Qt::DecorationRole:
            if (column == VersionColumn && isUpdateLocked(row))
            {
                return APPLICATION->getThemedIcon(u"status-locked"_s);
            }
            if (column == SourceColumn)
            {
                return sourceIcon(row);
            }
            return QVariant();

        case Qt::CheckStateRole:
            switch (column)
            {
                case ActiveColumn:
                    return at(row)->enabled() ? Qt::Checked : Qt::Unchecked;
                default:
                    return QVariant();
            }
        default:
            return QVariant();
    }
}

bool ModFolderModel::isUpdateLocked(int row) const
{
    const auto metadata = at(row)->metadata();
    return metadata && metadata->do_updates == "false"_L1;
}

QVariant ModFolderModel::sourceIcon(int row) const
{
    const auto metadata = at(row)->metadata();
    if (!metadata)
    {
        return {};
    }
    if (metadata->provider == ModPlatform::Provider::FLAME)
    {
        return APPLICATION->getThemedIcon(u"flame"_s);
    }

    auto source = Modrinth::findSource(metadata->api_url);
    if (!source)
    {
        source = Modrinth::Source();
        source->api_url = metadata->api_url;
    }
    return Modrinth::sourceIcon(*source);
}

QString ModFolderModel::sourceToolTip(int row) const
{
    const auto metadata = at(row)->metadata();
    if (metadata->provider == ModPlatform::Provider::MODRINTH &&
        !Modrinth::findSource(metadata->api_url))
    {
        return tr("%1 (not in your Modrinth sources)").arg(at(row)->provider());
    }
    return at(row)->provider();
}

QVariant ModFolderModel::headerData(int section,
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
                case SourceColumn:
                case ModUpdateColumn:
                    return QString();
                case NameColumn:
                    return tr("Name");
                case VersionColumn:
                    return tr("Version");
                case DateColumn:
                    return tr("Last changed");
                default:
                    return QVariant();
            }

        case Qt::ToolTipRole:
            switch (section)
            {
                case ActiveColumn:
                    return tr("Is the mod enabled?");
                case SourceColumn:
                    return tr("The source of the mod.");
                case ModUpdateColumn:
                    return tr("Are update checks enabled?");
                case NameColumn:
                    return tr("The name of the mod.");
                case VersionColumn:
                    return tr("The version of the mod.");
                case DateColumn:
                    return tr(
                        "The date and time this mod was last changed (or "
                        "added).");
                default:
                    return QVariant();
            }
        default:
            return QVariant();
    }
}

int ModFolderModel::columnCount(const QModelIndex& /*parent*/) const
{
    return NUM_COLUMNS;
}

Task* ModFolderModel::createUpdateTask()
{
    auto index_dir = indexDir();
    auto* task = new ModFolderLoadTask(dir(), index_dir, m_is_indexed,
                                       m_first_folder_load);
    m_first_folder_load = false;
    return task;
}

Task* ModFolderModel::createParseTask(Resource& resource)
{
    return new LocalModParseTask(m_next_resolution_ticket, resource.type(),
                                 resource.fileinfo());
}

bool ModFolderModel::uninstallMod(const QString& filename, bool preserve)
{
    for (auto* mod : allMods())
    {
        if (mod->fileinfo().fileName() == filename)
        {
            auto index_dir = indexDir();
            mod->destroy(index_dir, preserve);

            update();

            return true;
        }
    }

    return false;
}

bool ModFolderModel::deleteMods(const QModelIndexList& indexes)
{
    if (!m_can_interact)
    {
        return false;
    }

    if (indexes.isEmpty())
    {
        return true;
    }

    for (const auto& model_index : indexes)
    {
        if (!validateIndex(model_index) || model_index.column() != 0)
        {
            continue;
        }
        auto* mod = at(model_index.row());
        auto index_dir = indexDir();
        mod->destroy(index_dir);
    }

    update();

    return true;
}

bool ModFolderModel::isValid() const
{
    return m_dir.exists() && m_dir.isReadable();
}

bool ModFolderModel::startWatching()
{
    // Remove orphaned metadata next time
    m_first_folder_load = true;
    return ResourceFolderModel::startWatching(
        {m_dir.absolutePath(), indexDir().absolutePath()});
}

bool ModFolderModel::stopWatching()
{
    return ResourceFolderModel::stopWatching(
        {m_dir.absolutePath(), indexDir().absolutePath()});
}

QList<Mod*> ModFolderModel::selectedMods(const QModelIndexList& indexes)
{
    QList<Mod*> selected_mods;
    for (const auto& model_index : indexes)
    {
        if (!validateIndex(model_index) || model_index.column() != 0)
        {
            continue;
        }

        selected_mods.push_back(at(model_index.row()));
    }
    return selected_mods;
}

QList<Mod*> ModFolderModel::allMods()
{
    QList<Mod*> mods;

    for (const auto& resource : std::as_const(m_resources))
    {
        mods.append(static_cast<Mod*>(resource.get()));
    }

    return mods;
}

static bool metadataEqual(const Metadata::ModStruct* a,
                          const Metadata::ModStruct* b)
{
    if (a == b)
    {
        return true;
    }
    if (!a || !b)
    {
        return false;
    }
    return a->slug == b->slug && a->name == b->name &&
           a->filename == b->filename && a->side == b->side &&
           a->mode == b->mode && a->url == b->url &&
           a->hash_format == b->hash_format && a->hash == b->hash &&
           a->provider == b->provider && a->file_id == b->file_id &&
           a->project_id == b->project_id && a->api_url == b->api_url &&
           a->do_updates == b->do_updates;
}

bool ModFolderModel::updateUnchangedResource(Resource* current,
                                             Resource* updated)
{
    auto* current_mod = static_cast<Mod*>(current);
    const auto* updated_mod = static_cast<const Mod*>(updated);

    const bool metadata_changed = !metadataEqual(current_mod->metadata().get(),
                                                 updated_mod->metadata().get());
    const bool status_changed = current_mod->status() != updated_mod->status();
    if (!metadata_changed && !status_changed)
    {
        return false;
    }

    auto new_metadata = updated_mod->metadata();
    current_mod->setMetadata(std::move(new_metadata));
    current_mod->setStatus(updated_mod->status());
    return true;
}

void ModFolderModel::onUpdateSucceeded()
{
    const auto update_results =
        static_cast<ModFolderLoadTask*>(m_current_update_task.get())->result();

    auto& new_mods = update_results->mods;

    const auto current_list = m_resources_index.keys();
    const QSet<QString> current_set(current_list.begin(), current_list.end());

    QSet<QString> new_set;
    for (const auto& entry : new_mods)
    {
        new_set.insert(entry.first);
    }

    applyUpdates(current_set, new_set, new_mods);
}

void ModFolderModel::onParseSucceeded(int ticket, QString id)
{
    const auto task_it = m_active_parse_tasks.find(ticket);
    if (task_it == m_active_parse_tasks.end())
    {
        return;
    }

    // Don't use operator[], it would add an entry pointing at row 0 for a mod
    // that was removed meanwhile
    const auto row_it = m_resources_index.constFind(id);
    if (row_it == m_resources_index.constEnd())
    {
        return;
    }
    const int row = row_it.value();

    auto* parse_task = static_cast<LocalModParseTask*>(task_it->second.get());

    Q_ASSERT(parse_task->token() == ticket);

    at(row)->finishResolvingWithDetails(std::move(parse_task->result()->details));

    Q_EMIT dataChanged(index(row), index(row, columnCount(QModelIndex()) - 1));
}

#include "moc_ModFolderModel.cpp"
