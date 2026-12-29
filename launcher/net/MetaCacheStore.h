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

#include "HttpMetaCache.h"

#include <QByteArray>
#include <QHash>
#include <QMap>
#include <QString>

#include <array>
#include <cstddef>
#include <cstdint>
#include <string_view>
#include <vector>

class QJsonObject;

class MetaCacheStore
{
public:
    enum class LoadStatus
    {
        Ok,
        Migrated,
        Damaged,
        UnsupportedVersion,
    };

    void addBase(const QString& base, const QString& root);
    [[nodiscard]] bool hasBase(const QString& base) const;
    [[nodiscard]] QString basePath(const QString& base) const;

    [[nodiscard]] MetaEntryPtr get(const QString& base,
                                   const QString& path) const;
    void put(const QString& base, const QString& path, MetaEntryPtr entry);
    void disown(const QString& base, const QString& path);
    bool clearBase(const QString& base, QString& root);

    [[nodiscard]] LoadStatus load(const QByteArray& raw);
    [[nodiscard]] QByteArray serialize(qsizetype& basecount,
                                       size_t& entrycount) const;

private:
    class BinaryReader;
    class BinaryWriter;
    struct Wire;

    struct ColdEntry
    {
        enum Flag : uint8_t
        {
            Eternal = 1U << 0,
            HasMd5 = 1U << 1
        };

        qint64 m_local_changed = 0;
        qint64 m_local_validated = 0;
        qint64 m_current_age = 0;
        qint64 m_max_age = 0;
        std::array<uint8_t, 16> m_md5{};
        uint32_t m_data_off = 0;
        uint16_t m_path_len = 0;
        uint16_t m_etag_len = 0;
        uint16_t m_remote_changed_len = 0;
        uint8_t m_flags = 0;
    };

    struct EntryStrings
    {
        std::string_view m_path;
        std::string_view m_etag;
        std::string_view m_remote;
    };

    struct EntryMap
    {
        QString m_base_path;
        std::vector<ColdEntry> m_cold;
        // Entries touched during this session (nullptr = tombstoned/evicted)
        mutable QHash<QString, MetaEntryPtr> m_active;
    };

    [[nodiscard]] std::string_view arenaSlice(uint32_t offset,
                                              uint16_t length) const noexcept;
    [[nodiscard]] std::string_view pathSlice(
        const ColdEntry& cold) const noexcept;
    [[nodiscard]] EntryStrings entryStrings(
        const ColdEntry& cold) const noexcept;
    [[nodiscard]] const ColdEntry* findCold(
        const EntryMap& group, std::string_view path) const noexcept;
    [[nodiscard]] MetaEntryPtr hydrateCold(const QString& base,
                                           const EntryMap& group,
                                           const QString& path,
                                           const ColdEntry& cold) const;
    [[nodiscard]] static ColdEntry packMetaEntry(
        const MetaEntry& entry) noexcept;
    [[nodiscard]] static ColdEntry parseLegacyEntry(const QJsonObject& obj);
    [[nodiscard]] static bool appendStrings(std::vector<char>& arena,
                                            const EntryStrings& strings,
                                            ColdEntry& target);
    [[nodiscard]] static bool writeEntry(BinaryWriter& writer,
                                         std::vector<char>& arena,
                                         ColdEntry entry,
                                         const EntryStrings& strings);

    void clearLoadedData();
    [[nodiscard]] LoadStatus loadBinary(const QByteArray& raw);
    [[nodiscard]] bool loadBinarySection(BinaryReader& sections,
                                         size_t arenasize);
    [[nodiscard]] LoadStatus loadLegacyJson(const QByteArray& raw);
    void sortAndDeduplicateCold();
    [[nodiscard]] uint32_t serializeBase(const QString& base,
                                         const EntryMap& group,
                                         BinaryWriter& writer,
                                         std::vector<char>& arena) const;

    std::vector<char> m_arena;
    QMap<QString, EntryMap> m_entries;
};
