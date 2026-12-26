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
 */

#include "LocalModUpdateTask.h"
#include "Logging.h"

#include "FileSystem.h"
#include "minecraft/mod/MetadataHandler.h"

#include <QDebug>
#include <QFile>

using namespace Qt::StringLiterals;

#ifdef Q_OS_WIN32
#include <windows.h>
#endif

namespace
{
bool matchesProject(const Metadata::ModStruct& meta,
                    const ModPlatform::IndexedPack& mod)
{
    return meta.isValid() && meta.project_id == mod.addonId &&
           meta.provider == mod.provider && meta.api_url == mod.apiUrl;
}
}  // namespace

LocalModUpdateTask::LocalModUpdateTask(QDir index_dir,
                                       ModPlatform::IndexedPack& mod,
                                       ModPlatform::IndexedVersion& mod_version)
    : m_index_dir(index_dir), m_mod(mod), m_mod_version(mod_version)
{
}

void LocalModUpdateTask::executeTask()
{
    setStatus(tr("Updating mod index"));

    // Ensure a '.index' folder exists in the mods folder, and create it if it
    // does not
    if (!FS::ensureFolderPathExists(m_index_dir.path()))
    {
        emitFailed(tr("Unable to create index for mod %1!").arg(m_mod.name));
        return;
    }

#ifdef Q_OS_WIN32
    SetFileAttributesW(
        m_index_dir.path().toStdWString().c_str(),
        FILE_ATTRIBUTE_HIDDEN | FILE_ATTRIBUTE_NOT_CONTENT_INDEXED);
#endif

    Metadata::ModStruct old_metadata;
    if (!m_mod.slug.isEmpty() &&
        QFile::exists(m_index_dir.absoluteFilePath(m_mod.slug + u".pw.toml"_s)))
    {
        old_metadata = Metadata::get(m_index_dir, m_mod.slug);
    }
    if (!matchesProject(old_metadata, m_mod))
    {
        old_metadata = Metadata::get(m_index_dir, m_mod.addonId);

        // The same ID on another provider or Modrinth-compatible source is
        // a different project, so it isn't the old version of this one
        if (!matchesProject(old_metadata, m_mod))
        {
            old_metadata = {};
        }
    }
    if (old_metadata.isValid())
    {
        Q_EMIT hasOldMod(old_metadata.name, old_metadata.filename);
        if (m_mod.slug.isEmpty())
        {
            m_mod.slug = old_metadata.slug;
        }
    }

    auto pw_mod = Metadata::create(m_index_dir, m_mod, m_mod_version);
    if (pw_mod.isValid())
    {
        Metadata::update(m_index_dir, pw_mod);
        emitSucceeded();
    }
    else
    {
        qCCritical(lcModParse) << "Tried to update an invalid mod!";
        emitFailed(tr("Invalid metadata"));
    }
}

bool LocalModUpdateTask::abort()
{
    emitAborted();
    return true;
}

#include "moc_LocalModUpdateTask.cpp"
