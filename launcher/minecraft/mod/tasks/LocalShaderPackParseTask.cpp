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
 *
 * This file incorporates work covered by the following copyright and
 * permission notice:
 *
 *      Prism Launcher - Minecraft Launcher
 *      Copyright (C) 2022 Rachel Powers <508861+Ryex@users.noreply.github.com>
 */

#include "LocalShaderPackParseTask.h"
#include "Logging.h"

#include "ArchiveReader.h"
#include "FileSystem.h"

using namespace Qt::StringLiterals;

namespace ShaderPackUtils
{

bool process(ResourceType type, const QFileInfo& info, ShaderPackFormat& out)
{
    switch (type)
    {
        case ResourceType::FOLDER:
            return processFolder(info, out);
        case ResourceType::ZIPFILE:
            return processZIP(info, out);
        default:
            qCWarning(lcModParse) << "Invalid type for shader pack parse task!";
            return false;
    }
}

bool processFolder(const QFileInfo& info, ShaderPackFormat& out)
{
    const QFileInfo shaders_dir_info(
        FS::pathCombine(info.filePath(), u"shaders"_s));
    if (!shaders_dir_info.exists() || !shaders_dir_info.isDir())
    {
        out = ShaderPackFormat::INVALID;
        return false;
    }
    out = ShaderPackFormat::VALID;
    return true;
}

bool processZIP(const QFileInfo& info, ShaderPackFormat& out)
{
    out = ShaderPackFormat::INVALID;

    Archive::Reader reader;
    if (!reader.open(info.filePath(), Archive::ReadMode::ZipOnly))
    {
        return false;
    }

    Archive::EntryInfo entry;
    while (true)
    {
        const auto step = reader.nextEntry(entry);
        if (step != Archive::Reader::StepStatus::Entry)
        {
            break;
        }

        QString name = entry.m_name;
        name.replace(u'\\', u'/');
        while (name.startsWith(u'/'))
        {
            name.remove(0, 1);
        }

        // Shader packs either have shaders/ at archive root or nested one
        // directory deep (e.g. GitHub source zip downloads).
        const bool is_shader_entry =
            name.compare("shaders"_L1, Qt::CaseInsensitive) == 0 ||
            name.startsWith("shaders/"_L1, Qt::CaseInsensitive) ||
            name.contains("/shaders/"_L1, Qt::CaseInsensitive) ||
            name.endsWith("/shaders"_L1, Qt::CaseInsensitive);
        if (is_shader_entry)
        {
            out = ShaderPackFormat::VALID;
            return true;
        }
        if (!reader.skipEntry())
        {
            break;
        }
    }

    return false;
}

bool process(ShaderPack& pack)
{
    ShaderPackFormat format = ShaderPackFormat::INVALID;
    const bool ok = process(pack.type(), pack.fileinfo(), format);
    pack.setPackFormat(format);
    return ok;
}

bool processZIP(ShaderPack& pack)
{
    Q_ASSERT(pack.type() == ResourceType::ZIPFILE);
    ShaderPackFormat format = ShaderPackFormat::INVALID;
    const bool ok = processZIP(pack.fileinfo(), format);
    pack.setPackFormat(format);
    return ok;
}

bool processFolder(ShaderPack& pack)
{
    Q_ASSERT(pack.type() == ResourceType::FOLDER);
    ShaderPackFormat format = ShaderPackFormat::INVALID;
    const bool ok = processFolder(pack.fileinfo(), format);
    pack.setPackFormat(format);
    return ok;
}

bool validate(const QFileInfo& file)
{
    ShaderPack pack(file);
    return process(pack) && pack.valid();
}

}  // namespace ShaderPackUtils

LocalShaderPackParseTask::LocalShaderPackParseTask(int token, ResourceType type,
                                                   const QFileInfo& info)
    : Task(nullptr), m_token(token), m_type(type), m_file_info(info)
{
}

bool LocalShaderPackParseTask::abort()
{
    m_aborted.store(true);
    return true;
}

void LocalShaderPackParseTask::executeTask()
{
    if (!ShaderPackUtils::process(m_type, m_file_info, m_result))
    {
        emitFailed(u"Not a valid shader pack"_s);
        return;
    }

    if (m_aborted)
    {
        emitAborted();
    }
    else
    {
        emitSucceeded();
    }
}

#include "moc_LocalShaderPackParseTask.cpp"
