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

#include "ServersFile.h"

#include <QFileInfo>
#include <QObject>

#include <utility>

#include "FileSystem.h"

using namespace Qt::StringLiterals;

ServerEntry::ServerEntry() : m_name(QObject::tr("Minecraft Server"))
{
}

ServerEntry::ServerEntry(QString name, QString address)
    : m_name(std::move(name)), m_address(std::move(address))
{
}

ServerEntry::ServerEntry(const ServerEntry& other)
    : m_name(other.m_name),
      m_address(other.m_address),
      m_accepts_textures(other.m_accepts_textures),
      m_icon(other.m_icon),
      m_raw_nbt(other.m_raw_nbt.clone())
{
}

ServerEntry& ServerEntry::operator=(const ServerEntry& other)
{
    if (this != &other)
    {
        m_name = other.m_name;
        m_address = other.m_address;
        m_accepts_textures = other.m_accepts_textures;
        m_icon = other.m_icon;
        m_raw_nbt = other.m_raw_nbt.clone();
    }
    return *this;
}

ServerEntry ServerEntry::fromNbt(const NBT::Compound& compound)
{
    ServerEntry entry;
    entry.m_name.clear();
    entry.m_raw_nbt = compound.clone();

    if (const auto* ip = compound.find("ip", NBT::TagType::String))
    {
        entry.m_address = ip->asString();
    }

    if (const auto* name = compound.find("name", NBT::TagType::String))
    {
        entry.m_name = name->asString();
    }

    if (const auto* icon = compound.find("icon", NBT::TagType::String))
    {
        entry.m_icon = QByteArray::fromBase64(icon->asBytes());
    }

    if (const auto* accept = compound.find("acceptTextures", NBT::TagType::Byte))
    {
        entry.m_accepts_textures = accept->asByte() != 0
                                       ? AcceptsTextures::ALWAYS
                                       : AcceptsTextures::NEVER;
    }

    return entry;
}

NBT::Compound ServerEntry::toNbt() const
{
    NBT::Compound server = m_raw_nbt.clone();
    const auto* existing_name = server.find("name", NBT::TagType::String);
    if (!existing_name || existing_name->asString() != m_name)
    {
        server.set("name", NBT::Tag::makeString(m_name.trimmed()));
    }
    const auto* existing_ip = server.find("ip", NBT::TagType::String);
    if (!existing_ip || existing_ip->asString() != m_address)
    {
        server.set("ip", NBT::Tag::makeString(m_address.trimmed()));
    }
    if (!m_icon.isEmpty())
    {
        server.set("icon", NBT::Tag::makeString(m_icon.toBase64()));
    }
    else
    {
        server.remove("icon");
    }
    if (m_accepts_textures != AcceptsTextures::ASK)
    {
        server.set(
            "acceptTextures",
            NBT::Tag::makeByte(m_accepts_textures == AcceptsTextures::ALWAYS
                                   ? 1
                                   : 0));
    }
    else
    {
        server.remove("acceptTextures");
    }
    return server;
}

ServersFile::ServersFile(const ServersFile& other)
    : m_servers(other.m_servers), m_root_nbt(other.m_root_nbt.clone())
{
}

ServersFile& ServersFile::operator=(const ServersFile& other)
{
    if (this != &other)
    {
        m_servers = other.m_servers;
        m_root_nbt = other.m_root_nbt.clone();
    }
    return *this;
}

QString ServersFile::pathForGameRoot(const QString& game_root)
{
    return QFileInfo(FS::pathCombine(game_root, u"servers.dat"_s)).filePath();
}

Result<ServersFile> ServersFile::load(const QString& filename) noexcept
{
    ServersFile result;
    if (!QFileInfo::exists(filename))
    {
        return result;
    }

    const auto input = FS::read(filename);
    if (!input)
    {
        return Unexpected(
            u"Failed to read servers.dat: %1"_s.arg(input.error()));
    }

    auto parsed = NBT::parse(input.value());
    if (!parsed)
    {
        return Unexpected(
            u"Failed to parse servers.dat: %1"_s.arg(parsed.error()));
    }
    if (!parsed.value().m_name.isEmpty())
    {
        return Unexpected(u"Invalid root tag name in servers.dat"_s);
    }

    result.m_root_nbt = std::move(parsed.value().m_compound);

    if (const NBT::Tag* list_tag = result.m_root_nbt.find("servers"))
    {
        const NBT::List* servers_list =
            list_tag->type() == NBT::TagType::List ? list_tag->asList()
                                                   : nullptr;
        if (!servers_list)
        {
            return Unexpected(u"Invalid 'servers' tag in servers.dat"_s);
        }
        if (!servers_list->m_elements.empty() &&
            servers_list->m_element_type != NBT::TagType::Compound)
        {
            return Unexpected(
                u"Invalid 'servers' list element type in servers.dat"_s);
        }
        result.m_servers.reserve(
            static_cast<qsizetype>(servers_list->m_elements.size()));
        for (const auto& entry : servers_list->m_elements)
        {
            if (const auto* server_tag = entry.asCompound())
            {
                result.m_servers.append(ServerEntry::fromNbt(*server_tag));
            }
        }
    }

    return result;
}

Result<> ServersFile::save(const QString& filename,
                           const ServersFile& file) noexcept
{
    if (!FS::ensureFilePathExists(filename))
    {
        return Unexpected(
            u"Failed to create parent directory for servers.dat"_s);
    }

    NBT::Compound out = file.m_root_nbt.clone();
    NBT::List list;
    for (const auto& server : file.m_servers)
    {
        list.append(NBT::Tag::makeCompound(server.toNbt()));
    }
    out.set("servers", NBT::Tag::makeList(std::move(list)));

    auto bytes = NBT::serialize(out);
    if (!bytes)
    {
        return Unexpected(
            u"Failed to serialize servers.dat: %1"_s.arg(bytes.error()));
    }

    if (const auto res = FS::write(filename, bytes.value()); !res)
    {
        return Unexpected(
            u"Failed to write servers.dat: %1"_s.arg(res.error()));
    }

    return {};
}
