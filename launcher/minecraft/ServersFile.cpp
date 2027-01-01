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

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QObject>

#include <filesystem>
#include <system_error>
#include <utility>

#include "FileSystem.h"

using namespace Qt::StringLiterals;

namespace
{
std::filesystem::path serversFileToFsPath(const QString& path) noexcept
{
#ifdef Q_OS_WIN32
    return std::filesystem::path(
        QDir::toNativeSeparators(path).toStdWString());
#else
    return std::filesystem::path(QFile::encodeName(path).toStdString());
#endif
}

bool hasTrailingPathSeparator(QStringView path) noexcept
{
    return path.endsWith(u'/') || path.endsWith(u'\\');
}
}  // namespace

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

Result<ServersFile> ServersFile::load(const QString& filename,
                                      bool* can_backup_reset) noexcept
{
    if (can_backup_reset != nullptr)
    {
        *can_backup_reset = false;
    }

    if (filename.isEmpty())
    {
        return Unexpected(QObject::tr("servers.dat path is empty."));
    }
    if (hasTrailingPathSeparator(filename))
    {
        return Unexpected(
            QObject::tr("servers.dat path must refer to a file, not a "
                        "directory."));
    }

    ServersFile result;
    const QString clean_filename = QDir::cleanPath(filename);
    const QFileInfo file_info(clean_filename);
    const bool is_junction = file_info.isJunction();
    if (is_junction)
    {
        if (can_backup_reset != nullptr)
        {
            *can_backup_reset = true;
        }
        return Unexpected(
            QObject::tr("servers.dat is a directory, not a file."));
    }

    const std::filesystem::path fs_path = serversFileToFsPath(clean_filename);
    std::error_code link_ec;
    const auto link_status = std::filesystem::symlink_status(fs_path, link_ec);
    if (link_status.type() == std::filesystem::file_type::not_found)
    {
        const QString parent_path = file_info.path();
        if (!parent_path.isEmpty() && parent_path != clean_filename)
        {
            const bool parent_is_junction = QFileInfo(parent_path).isJunction();
            const std::filesystem::path parent_fs_path =
                serversFileToFsPath(parent_path);
            std::error_code parent_link_ec;
            const auto parent_link_status = std::filesystem::symlink_status(
                parent_fs_path, parent_link_ec);
            if (!parent_is_junction &&
                parent_link_status.type() ==
                    std::filesystem::file_type::not_found)
            {
                return result;
            }
            if (!parent_is_junction && parent_link_ec)
            {
                return Unexpected(
                    QObject::tr("Unable to inspect game folder: %1")
                        .arg(QString::fromStdString(parent_link_ec.message())));
            }
            std::error_code parent_ec;
            const auto parent_status =
                std::filesystem::status(parent_fs_path, parent_ec);
            if (parent_status.type() == std::filesystem::file_type::not_found)
            {
                return Unexpected(
                    QObject::tr("Game folder path is a broken symbolic link."));
            }
            if (parent_ec)
            {
                return Unexpected(
                    QObject::tr("Unable to access game folder: %1")
                        .arg(QString::fromStdString(parent_ec.message())));
            }
            if (parent_status.type() != std::filesystem::file_type::directory)
            {
                return Unexpected(
                    QObject::tr("Game folder path is not a directory."));
            }
        }
        return result;
    }
    if (link_ec)
    {
        return Unexpected(
            QObject::tr("Unable to inspect servers.dat: %1")
                .arg(QString::fromStdString(link_ec.message())));
    }

    if (can_backup_reset != nullptr)
    {
        *can_backup_reset = true;
    }

    std::error_code target_ec;
    const auto target_status = std::filesystem::status(fs_path, target_ec);
    if (target_status.type() == std::filesystem::file_type::not_found)
    {
        return Unexpected(
            QObject::tr("servers.dat is a broken symbolic link."));
    }
    if (target_ec)
    {
        return Unexpected(
            QObject::tr("Unable to access servers.dat: %1")
                .arg(QString::fromStdString(target_ec.message())));
    }
    if (target_status.type() == std::filesystem::file_type::directory)
    {
        return Unexpected(
            QObject::tr("servers.dat is a directory, not a file."));
    }
    if (target_status.type() != std::filesystem::file_type::regular)
    {
        return Unexpected(QObject::tr("servers.dat is not a regular file."));
    }

    const auto input = FS::read(clean_filename);
    if (!input)
    {
        return Unexpected(
            QObject::tr("Failed to read servers.dat: %1").arg(input.error()));
    }

    auto parsed = NBT::parse(input.value());
    if (!parsed)
    {
        return Unexpected(
            QObject::tr("Failed to parse servers.dat: %1").arg(parsed.error()));
    }
    if (!parsed.value().m_name.isEmpty())
    {
        return Unexpected(QObject::tr(
            "Unexpected non-empty root compound name in servers.dat."));
    }

    result.m_root_nbt = std::move(parsed.value().m_compound);

    const NBT::Tag* list_tag = result.m_root_nbt.find("servers");
    if (!list_tag)
    {
        return Unexpected(
            QObject::tr("Missing 'servers' list in servers.dat."));
    }
    const NBT::List* servers_list =
        list_tag->type() == NBT::TagType::List ? list_tag->asList() : nullptr;
    if (!servers_list)
    {
        return Unexpected(
            QObject::tr("Invalid 'servers' tag type in servers.dat."));
    }
    if (servers_list->m_elements.empty())
    {
        if (servers_list->m_element_type != NBT::TagType::End &&
            servers_list->m_element_type != NBT::TagType::Compound)
        {
            return Unexpected(QObject::tr(
                "Invalid 'servers' list element type in servers.dat."));
        }
        if (can_backup_reset != nullptr)
        {
            *can_backup_reset = false;
        }
        return result;
    }
    if (servers_list->m_element_type != NBT::TagType::Compound)
    {
        return Unexpected(QObject::tr(
            "Invalid 'servers' list element type in servers.dat."));
    }

    result.m_servers.reserve(
        static_cast<qsizetype>(servers_list->m_elements.size()));
    for (const auto& entry : servers_list->m_elements)
    {
        const auto* server_tag = entry.asCompound();
        if (!server_tag)
        {
            return Unexpected(
                QObject::tr("Invalid server entry in servers.dat."));
        }
        result.m_servers.append(ServerEntry::fromNbt(*server_tag));
    }

    if (can_backup_reset != nullptr)
    {
        *can_backup_reset = false;
    }
    return result;
}

Result<> ServersFile::save(const QString& filename,
                           const ServersFile& file) noexcept
{
    if (filename.isEmpty())
    {
        return Unexpected(QObject::tr("servers.dat path is empty."));
    }
    if (hasTrailingPathSeparator(filename))
    {
        return Unexpected(
            QObject::tr("servers.dat path must refer to a file, not a "
                        "directory."));
    }

    const QString clean_filename = QDir::cleanPath(filename);
    const QFileInfo file_info(clean_filename);
    if (file_info.isJunction())
    {
        return Unexpected(
            QObject::tr("servers.dat is a directory, not a file."));
    }

    const std::filesystem::path fs_path = serversFileToFsPath(clean_filename);
    std::error_code link_ec;
    const auto link_status = std::filesystem::symlink_status(fs_path, link_ec);
    if (link_status.type() == std::filesystem::file_type::not_found)
    {
        const QString parent_path = file_info.path();
        if (!parent_path.isEmpty() && parent_path != clean_filename)
        {
            const bool parent_is_junction = QFileInfo(parent_path).isJunction();
            const std::filesystem::path parent_fs_path =
                serversFileToFsPath(parent_path);
            std::error_code parent_link_ec;
            const auto parent_link_status = std::filesystem::symlink_status(
                parent_fs_path, parent_link_ec);
            if (!parent_is_junction &&
                parent_link_status.type() !=
                    std::filesystem::file_type::not_found &&
                parent_link_ec)
            {
                return Unexpected(
                    QObject::tr("Unable to inspect game folder: %1")
                        .arg(QString::fromStdString(parent_link_ec.message())));
            }
            if (parent_is_junction ||
                parent_link_status.type() !=
                    std::filesystem::file_type::not_found)
            {
                std::error_code parent_ec;
                const auto parent_status =
                    std::filesystem::status(parent_fs_path, parent_ec);
                if (parent_status.type() ==
                    std::filesystem::file_type::not_found)
                {
                    return Unexpected(QObject::tr(
                        "Game folder path is a broken symbolic link."));
                }
                if (parent_ec)
                {
                    return Unexpected(
                        QObject::tr("Unable to access game folder: %1")
                            .arg(QString::fromStdString(parent_ec.message())));
                }
                if (parent_status.type() !=
                    std::filesystem::file_type::directory)
                {
                    return Unexpected(
                        QObject::tr("Game folder path is not a directory."));
                }
            }
        }
    }
    else if (link_ec)
    {
        return Unexpected(
            QObject::tr("Unable to inspect servers.dat: %1")
                .arg(QString::fromStdString(link_ec.message())));
    }
    else
    {
        std::error_code target_ec;
        const auto target_status = std::filesystem::status(fs_path, target_ec);
        if (target_status.type() == std::filesystem::file_type::not_found)
        {
            return Unexpected(
                QObject::tr("servers.dat is a broken symbolic link."));
        }
        if (target_ec)
        {
            return Unexpected(
                QObject::tr("Unable to access servers.dat: %1")
                    .arg(QString::fromStdString(target_ec.message())));
        }
        if (target_status.type() == std::filesystem::file_type::directory)
        {
            return Unexpected(
                QObject::tr("servers.dat is a directory, not a file."));
        }
        if (target_status.type() != std::filesystem::file_type::regular)
        {
            return Unexpected(
                QObject::tr("servers.dat is not a regular file."));
        }
    }

    if (!FS::ensureFilePathExists(clean_filename))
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

    if (const auto res = FS::write(clean_filename, bytes.value()); !res)
    {
        return Unexpected(
            u"Failed to write servers.dat: %1"_s.arg(res.error()));
    }

    return {};
}
