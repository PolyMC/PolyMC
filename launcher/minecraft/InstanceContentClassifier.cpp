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

#include "InstanceContentClassifier.h"

#include <QByteArray>
#include <QDir>
#include <QFile>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonParseError>
#include <QString>
#include <QStringView>

#include "ArchiveReader.h"
#include "MMCZip.h"

using namespace Qt::StringLiterals;

namespace
{
constexpr int64_t k_max_manifest_inspect_bytes = 1024 * 1024;

QString stripDisabledSuffix(const QString& name)
{
    constexpr QLatin1StringView disabled_suffix(".disabled");
    if (name.endsWith(disabled_suffix, Qt::CaseInsensitive))
    {
        return name.chopped(disabled_suffix.size());
    }
    return name;
}

bool isIgnoredWrapperFolder(QStringView folder) noexcept
{
    return folder.compare("assets"_L1, Qt::CaseInsensitive) == 0 ||
           folder.compare("data"_L1, Qt::CaseInsensitive) == 0 ||
           folder.compare("META-INF"_L1, Qt::CaseInsensitive) == 0;
}

bool isCurseForgeModpackManifest(const QByteArray& data)
{
    QJsonParseError error;
    const QJsonDocument document = QJsonDocument::fromJson(data, &error);
    if (error.error != QJsonParseError::NoError || !document.isObject())
    {
        return false;
    }

    const QJsonObject root = document.object();
    if (root.value("manifestType"_L1).toString() == "minecraftModpack"_L1)
    {
        return true;
    }
    return root.value("minecraft"_L1).isObject() &&
           root.value("files"_L1).isArray();
}

bool fileMatchesCurseForgeManifest(const QString& path)
{
    const QFileInfo info(path);
    if (!info.isFile() || info.size() > k_max_manifest_inspect_bytes)
    {
        return false;
    }

    QFile file(path);
    if (!file.open(QIODevice::ReadOnly))
    {
        return false;
    }
    return isCurseForgeModpackManifest(file.readAll());
}

bool isModMetadataFile(QStringView name) noexcept
{
    return name.compare("fabric.mod.json"_L1, Qt::CaseInsensitive) == 0 ||
           name.compare("quilt.mod.json"_L1, Qt::CaseInsensitive) == 0 ||
           name.compare("mcmod.info"_L1, Qt::CaseInsensitive) == 0 ||
           name.compare("litemod.json"_L1, Qt::CaseInsensitive) == 0 ||
           name.compare("forgeversion.properties"_L1, Qt::CaseInsensitive) == 0;
}

bool isModpackMarkerFile(QStringView name) noexcept
{
    return name.compare("modrinth.index.json"_L1, Qt::CaseInsensitive) == 0 ||
           name.compare("mmc-pack.json"_L1, Qt::CaseInsensitive) == 0 ||
           name.compare("instance.cfg"_L1, Qt::CaseInsensitive) == 0;
}

bool isLegacyTextureMarkerFile(QStringView name) noexcept
{
    return name.compare("pack.txt"_L1, Qt::CaseInsensitive) == 0 ||
           name.compare("terrain.png"_L1, Qt::CaseInsensitive) == 0 ||
           name.compare("pack.json"_L1, Qt::CaseInsensitive) == 0 ||
           name.compare("manifest.json.txt"_L1, Qt::CaseInsensitive) == 0;
}

InstanceContentType classifyDirectory(const QFileInfo& info)
{
    const QDir dir(info.filePath());

    if (QFileInfo(dir.filePath(u"level.dat"_s)).isFile())
    {
        return InstanceContentType::World;
    }

    const QStringList mod_markers = {
        u"fabric.mod.json"_s,          u"quilt.mod.json"_s,
        u"mcmod.info"_s,               u"litemod.json"_s,
        u"forgeversion.properties"_s,  u"META-INF/mods.toml"_s,
        u"META-INF/neoforge.mods.toml"_s};
    for (const QString& marker : mod_markers)
    {
        if (QFileInfo(dir.filePath(marker)).isFile())
        {
            return InstanceContentType::Mod;
        }
    }

    if (QFileInfo(dir.filePath(u"modrinth.index.json"_s)).isFile() ||
        QFileInfo(dir.filePath(u"mmc-pack.json"_s)).isFile() ||
        QFileInfo(dir.filePath(u"instance.cfg"_s)).isFile() ||
        fileMatchesCurseForgeManifest(dir.filePath(u"manifest.json"_s)))
    {
        return InstanceContentType::Modpack;
    }

    const bool has_assets = QFileInfo(dir.filePath(u"assets"_s)).isDir();
    const bool has_data = QFileInfo(dir.filePath(u"data"_s)).isDir();
    const bool has_shaders = QFileInfo(dir.filePath(u"shaders"_s)).isDir();

    if (has_shaders && !has_assets && !has_data)
    {
        return InstanceContentType::ShaderPack;
    }

    if (QFileInfo(dir.filePath(u"pack.mcmeta"_s)).isFile())
    {
        if (!has_assets && has_data)
        {
            return InstanceContentType::DataPack;
        }
        return InstanceContentType::ResourcePack;
    }

    const QStringList texture_markers = {
        u"pack.txt"_s, u"terrain.png"_s, u"gui/items.png"_s, u"pack.json"_s,
        u"manifest.json"_s, u"manifest.json.txt"_s};
    for (const QString& marker : texture_markers)
    {
        if (QFileInfo(dir.filePath(marker)).isFile())
        {
            return InstanceContentType::TexturePack;
        }
    }

    return InstanceContentType::Unknown;
}

InstanceContentType classifyZipArchive(const QFileInfo& info)
{
    Archive::Reader reader;
    if (!reader.open(info.filePath(), Archive::ReadMode::ZipOnly))
    {
        return InstanceContentType::Unknown;
    }

    bool has_modpack = false;
    bool has_mod_meta = false;
    bool has_world_level = false;
    bool has_shader_root = false;
    bool has_pack_mcmeta = false;
    bool has_root_assets = false;
    bool has_root_data = false;
    bool has_legacy_texture = false;
    bool has_class_file = false;

    Archive::EntryInfo entry;
    while (true)
    {
        const auto step = reader.nextEntry(entry);
        if (step != Archive::Reader::StepStatus::Entry)
        {
            break;
        }

        if (entry.m_is_symlink || entry.m_is_hardlink)
        {
            if (!reader.skipEntry())
            {
                break;
            }
            continue;
        }

        QString normalized = entry.m_name;
        normalized.replace(u'\\', u'/');
        while (normalized.startsWith(u'/'))
        {
            normalized.remove(0, 1);
        }
        while (normalized.endsWith(u'/'))
        {
            normalized.chop(1);
        }

        if (normalized.isEmpty())
        {
            if (!reader.skipEntry())
            {
                break;
            }
            continue;
        }

        bool consumed_entry_data = false;
        const QStringView view(normalized);
        const qsizetype first_slash = view.indexOf(u'/');

        if (!entry.m_is_directory &&
            view.endsWith(".class"_L1, Qt::CaseInsensitive))
        {
            has_class_file = true;
        }

        if (first_slash < 0)
        {
            if (entry.m_is_directory)
            {
                if (view.compare("assets"_L1, Qt::CaseInsensitive) == 0)
                {
                    has_root_assets = true;
                }
                else if (view.compare("data"_L1, Qt::CaseInsensitive) == 0)
                {
                    has_root_data = true;
                }
                else if (view.compare("shaders"_L1, Qt::CaseInsensitive) == 0)
                {
                    has_shader_root = true;
                }
            }
            else if (isModpackMarkerFile(view))
            {
                has_modpack = true;
            }
            else if (view.compare("manifest.json"_L1, Qt::CaseInsensitive) == 0)
            {
                if (entry.m_size <= k_max_manifest_inspect_bytes)
                {
                    consumed_entry_data = true;
                    auto data = reader.readEntryData();
                    if (data && isCurseForgeModpackManifest(data.value()))
                    {
                        has_modpack = true;
                    }
                    else
                    {
                        has_legacy_texture = true;
                    }
                }
            }
            else if (isModMetadataFile(view))
            {
                has_mod_meta = true;
            }
            else if (view.compare("level.dat"_L1, Qt::CaseInsensitive) == 0)
            {
                has_world_level = true;
            }
            else if (view.compare("pack.mcmeta"_L1, Qt::CaseInsensitive) == 0)
            {
                has_pack_mcmeta = true;
            }
            else if (isLegacyTextureMarkerFile(view))
            {
                has_legacy_texture = true;
            }
        }
        else
        {
            const QStringView first = view.first(first_slash);
            const QStringView rest = view.sliced(first_slash + 1);
            const qsizetype second_slash = rest.indexOf(u'/');

            if (first.compare("assets"_L1, Qt::CaseInsensitive) == 0)
            {
                has_root_assets = true;
            }
            else if (first.compare("data"_L1, Qt::CaseInsensitive) == 0)
            {
                has_root_data = true;
            }
            else if (first.compare("shaders"_L1, Qt::CaseInsensitive) == 0)
            {
                has_shader_root = true;
            }
            else if (first.compare("META-INF"_L1, Qt::CaseInsensitive) == 0)
            {
                if (!entry.m_is_directory &&
                    (rest.compare("mods.toml"_L1, Qt::CaseInsensitive) == 0 ||
                     rest.compare("neoforge.mods.toml"_L1,
                                  Qt::CaseInsensitive) == 0))
                {
                    has_mod_meta = true;
                }
            }
            else if (first.compare("gui"_L1, Qt::CaseInsensitive) == 0 &&
                     !entry.m_is_directory &&
                     rest.compare("items.png"_L1, Qt::CaseInsensitive) == 0)
            {
                has_legacy_texture = true;
            }

            if (second_slash < 0)
            {
                if (entry.m_is_directory)
                {
                    if (!isIgnoredWrapperFolder(first) &&
                        rest.compare("shaders"_L1, Qt::CaseInsensitive) == 0)
                    {
                        has_shader_root = true;
                    }
                }
                else if (!isIgnoredWrapperFolder(first))
                {
                    if (isModpackMarkerFile(rest))
                    {
                        has_modpack = true;
                    }
                    else if (rest.compare("manifest.json"_L1,
                                          Qt::CaseInsensitive) == 0)
                    {
                        if (entry.m_size <= k_max_manifest_inspect_bytes)
                        {
                            consumed_entry_data = true;
                            auto data = reader.readEntryData();
                            if (data &&
                                isCurseForgeModpackManifest(data.value()))
                            {
                                has_modpack = true;
                            }
                        }
                    }
                    else if (rest.compare("level.dat"_L1,
                                          Qt::CaseInsensitive) == 0)
                    {
                        has_world_level = true;
                    }
                }
            }
            else if (!isIgnoredWrapperFolder(first))
            {
                const QStringView second = rest.first(second_slash);
                const QStringView tail = rest.sliced(second_slash + 1);
                if (second.compare("shaders"_L1, Qt::CaseInsensitive) == 0)
                {
                    has_shader_root = true;
                }
                else if (!entry.m_is_directory && tail.indexOf(u'/') < 0 &&
                         tail.compare("level.dat"_L1, Qt::CaseInsensitive) == 0)
                {
                    has_world_level = true;
                }
            }
        }

        if (!consumed_entry_data && !reader.skipEntry())
        {
            break;
        }
    }

    if (has_modpack)
    {
        return InstanceContentType::Modpack;
    }
    if (has_mod_meta)
    {
        return InstanceContentType::Mod;
    }
    if (has_world_level)
    {
        return InstanceContentType::World;
    }
    if (has_shader_root && !has_root_assets && !has_root_data)
    {
        return InstanceContentType::ShaderPack;
    }
    if (has_pack_mcmeta)
    {
        if (!has_root_assets && has_root_data)
        {
            return InstanceContentType::DataPack;
        }
        return InstanceContentType::ResourcePack;
    }
    if (has_legacy_texture)
    {
        return InstanceContentType::TexturePack;
    }
    if (has_class_file)
    {
        return InstanceContentType::Mod;
    }
    return InstanceContentType::Unknown;
}
}  // namespace

bool isCandidateInstanceDrop(const QFileInfo& info)
{
    if (!info.exists())
    {
        return false;
    }
    if (info.isDir())
    {
        return true;
    }
    if (!info.isFile())
    {
        return false;
    }

    const QString name = stripDisabledSuffix(info.fileName());
    return name.endsWith(".jar"_L1, Qt::CaseInsensitive) ||
           name.endsWith(".zip"_L1, Qt::CaseInsensitive) ||
           name.endsWith(".litemod"_L1, Qt::CaseInsensitive) ||
           name.endsWith(".mrpack"_L1, Qt::CaseInsensitive);
}

InstanceContentType classifyInstanceContent(const QFileInfo& info)
{
    if (!info.exists())
    {
        return InstanceContentType::Unknown;
    }
    if (info.isDir())
    {
        return classifyDirectory(info);
    }
    if (!info.isFile())
    {
        return InstanceContentType::Unknown;
    }

    const QString name = stripDisabledSuffix(info.fileName());
    if (name.endsWith(".mrpack"_L1, Qt::CaseInsensitive))
    {
        return InstanceContentType::Modpack;
    }
    if (name.endsWith(".jar"_L1, Qt::CaseInsensitive) ||
        name.endsWith(".litemod"_L1, Qt::CaseInsensitive))
    {
        return MMCZip::canOpenArchive(info.filePath())
                   ? InstanceContentType::Mod
                   : InstanceContentType::Unknown;
    }
    if (name.endsWith(".zip"_L1, Qt::CaseInsensitive))
    {
        return classifyZipArchive(info);
    }
    return InstanceContentType::Unknown;
}
