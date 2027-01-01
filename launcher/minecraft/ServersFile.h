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

#pragma once

#include <QByteArray>
#include <QList>
#include <QString>

#include "NBT.h"
#include "Result.h"

struct ServerEntry
{
    enum class AcceptsTextures : int
    {
        ASK = 0,
        ALWAYS = 1,
        NEVER = 2
    };

    ServerEntry();
    ServerEntry(QString name, QString address);
    ServerEntry(const ServerEntry& other);
    ServerEntry& operator=(const ServerEntry& other);
    ServerEntry(ServerEntry&& other) noexcept = default;
    ServerEntry& operator=(ServerEntry&& other) noexcept = default;
    ~ServerEntry() = default;

    [[nodiscard]] static ServerEntry fromNbt(const NBT::Compound& compound);
    [[nodiscard]] NBT::Compound toNbt() const;

    QString m_name;
    QString m_address;
    AcceptsTextures m_accepts_textures = AcceptsTextures::ASK;
    QByteArray m_icon;
    // Preserves unknown per-server NBT fields across round-trips.
    NBT::Compound m_raw_nbt;
};

struct ServersFile
{
    ServersFile() = default;
    ServersFile(const ServersFile& other);
    ServersFile& operator=(const ServersFile& other);
    ServersFile(ServersFile&& other) noexcept = default;
    ServersFile& operator=(ServersFile&& other) noexcept = default;
    ~ServersFile() = default;

    QList<ServerEntry> m_servers;
    // Preserves unknown top-level NBT fields in servers.dat across saves.
    NBT::Compound m_root_nbt;

    [[nodiscard]] static QString pathForGameRoot(const QString& game_root);
    [[nodiscard]] static Result<ServersFile> load(
        const QString& filename, bool* can_backup_reset = nullptr) noexcept;
    [[nodiscard]] static Result<> save(const QString& filename,
                                       const ServersFile& file) noexcept;
};
