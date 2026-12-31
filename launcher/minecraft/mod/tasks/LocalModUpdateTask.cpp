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
bool matchesProject(const Metadata::ModStruct& metadata,
                    const ModPlatform::IndexedPack& mod)
{
    return metadata.isValid() && metadata.project_id == mod.addonId &&
           metadata.provider == mod.provider && metadata.api_url == mod.apiUrl;
}
}  // namespace

LocalModUpdateTask::LocalModUpdateTask(QDir dir, ModPlatform::IndexedPack mod,
                                       ModPlatform::IndexedVersion version)
    : m_index_dir(std::move(dir)),
      m_mod(std::move(mod)),
      m_mod_version(std::move(version))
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
    const QString initial_slug_file =
        m_mod.slug.endsWith(".pw.toml"_L1) ? m_mod.slug
                                           : m_mod.slug + u".pw.toml"_s;
    if (!m_mod.slug.isEmpty() && FS::isSafeFileName(initial_slug_file) &&
        FS::isPathInside(m_index_dir.absolutePath(),
                         m_index_dir.absoluteFilePath(initial_slug_file),
                         false) &&
        QFile::exists(m_index_dir.absoluteFilePath(initial_slug_file)))
    {
        if (auto res = Metadata::get(m_index_dir, m_mod.slug); res)
        {
            old_metadata = std::move(res).value();
        }
        else
        {
            qCWarning(lcModParse) << res.error();
        }
    }
    if (!matchesProject(old_metadata, m_mod))
    {
        if (auto found = Metadata::get(m_index_dir, m_mod.addonId); found)
        {
            old_metadata = std::move(*found);
        }
        else
        {
            old_metadata = {};
        }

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

    auto packwiz_mod = Metadata::create(m_index_dir, m_mod, m_mod_version);
    if (!packwiz_mod)
    {
        qCCritical(lcModParse) << packwiz_mod.error();
        emitFailed(packwiz_mod.error());
        return;
    }

    const auto& mod_metadata = packwiz_mod.value();
    const QString index_name =
        mod_metadata.slug.endsWith(".pw.toml"_L1)
            ? mod_metadata.slug
            : mod_metadata.slug + u".pw.toml"_s;
    const QString index_path = m_index_dir.absoluteFilePath(index_name);
    if (!FS::isSafeFileName(index_name) ||
        !FS::isPathInside(m_index_dir.absolutePath(), index_path, false))
    {
        qCCritical(lcModParse)
            << "Refusing unsafe metadata file name:" << index_name;
        emitFailed(
            tr("Invalid metadata file name: %1").arg(mod_metadata.slug));
        return;
    }

    if (const auto res = Metadata::update(m_index_dir, mod_metadata); !res)
    {
        qCCritical(lcModParse) << res.error();
        emitFailed(res.error());
        return;
    }
    emitSucceeded();
}

bool LocalModUpdateTask::abort()
{
    emitAborted();
    return true;
}

#include "moc_LocalModUpdateTask.cpp"
