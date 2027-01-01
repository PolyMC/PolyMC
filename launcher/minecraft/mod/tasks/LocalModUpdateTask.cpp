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

#include <utility>

using namespace Qt::StringLiterals;

#ifdef Q_OS_WIN32
#include <windows.h>
#endif

namespace
{
bool modUpdateMatchesProject(const Metadata::ModStruct& metadata,
                             const ModPlatform::IndexedPack& mod)
{
    return metadata.isValid() && metadata.project_id == mod.addonId &&
           metadata.provider == mod.provider && metadata.api_url == mod.apiUrl;
}

QString stripPackwizSuffix(QString slug)
{
    if (slug.endsWith(".pw.toml"_L1, Qt::CaseInsensitive))
    {
        slug.chop(8);
    }
    return slug;
}
}  // namespace

LocalModUpdateTask::LocalModUpdateTask(QDir dir, ModPlatform::IndexedPack mod,
                                       ModPlatform::IndexedVersion version)
    : m_index_dir(std::move(dir)),
      m_mod(std::move(mod)),
      m_mod_version(std::move(version))
{
}

std::optional<Metadata::ModStruct> LocalModUpdateTask::findExisting(
    const QDir& dir, const ModPlatform::IndexedPack& mod)
{
    if (!dir.exists())
    {
        return std::nullopt;
    }

    if (!mod.slug.isEmpty())
    {
        const QString index_name =
            mod.slug.endsWith(".pw.toml"_L1, Qt::CaseInsensitive)
                ? mod.slug
                : mod.slug + u".pw.toml"_s;
        if (Packwiz::getRealIndexName(dir, index_name, true))
        {
            if (auto res = Metadata::get(dir, mod.slug); res)
            {
                if (modUpdateMatchesProject(res.value(), mod))
                {
                    return std::move(res).value();
                }
            }
            else
            {
                qCWarning(lcModParse) << res.error();
            }
        }
    }

    if (!mod.addonId.isNull())
    {
        const auto index_files =
            dir.entryList({u"*.pw.toml"_s}, QDir::Filter::Files);
        for (const auto& file_name : index_files)
        {
            auto res = Metadata::get(dir, file_name);
            if (res && modUpdateMatchesProject(res.value(), mod))
            {
                return std::move(res).value();
            }
        }
    }

    return std::nullopt;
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

    const auto old_metadata = findExisting(m_index_dir, m_mod);
    if (old_metadata)
    {
        Q_EMIT hasOldMod(old_metadata->name, old_metadata->filename);
        if (m_mod.slug.isEmpty())
        {
            m_mod.slug = old_metadata->slug;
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
        mod_metadata.slug.endsWith(".pw.toml"_L1, Qt::CaseInsensitive)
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

    if (old_metadata &&
        QString::compare(stripPackwizSuffix(old_metadata->slug),
                         stripPackwizSuffix(packwiz_mod.value().slug),
                         Qt::CaseInsensitive) != 0)
    {
        if (const auto res = Metadata::remove(m_index_dir, old_metadata->slug);
            !res)
        {
            qCWarning(lcModParse) << res.error();
        }
    }

    emitSucceeded();
}

bool LocalModUpdateTask::abort()
{
    emitAborted();
    return true;
}

#include "moc_LocalModUpdateTask.cpp"
