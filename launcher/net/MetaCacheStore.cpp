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

#include "MetaCacheStore.h"
#include "BitCast.h"
#include "FileSystem.h"
#include "Logging.h"

#include <QDebug>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonParseError>

#include <zlib.h>

#include <algorithm>
#include <bit>
#include <cstring>
#include <limits>
#include <string>
#include <type_traits>
#include <utility>

using namespace Qt::StringLiterals;

namespace
{

constexpr char k_magic[8] = {'P', 'M', 'C', 'M', 'C', 'H', '\0', '\0'};
constexpr uint32_t k_binary_version = 2;
constexpr size_t k_header_size = 24;
constexpr size_t k_record_size = 60;
constexpr uint8_t k_known_flags = 0x03U;
constexpr char k_hex_digits[] = "0123456789abcdef";

std::string_view toView(const QByteArray& bytes) noexcept
{
    return std::string_view(bytes.constData(),
                            static_cast<size_t>(bytes.size()));
}

template <typename T>
constexpr T byteSwap(T value) noexcept
{
    static_assert(std::is_unsigned_v<T>);
    if constexpr (sizeof(T) == 1)
    {
        return value;
    }
    else if constexpr (sizeof(T) == 2)
    {
        return static_cast<T>((value >> 8) | (value << 8));
    }
    else if constexpr (sizeof(T) == 4)
    {
        return ((value & 0x000000FFU) << 24) | ((value & 0x0000FF00U) << 8) |
               ((value & 0x00FF0000U) >> 8) | ((value & 0xFF000000U) >> 24);
    }
    else
    {
        static_assert(sizeof(T) == 8);
        return ((value & 0x00000000000000FFULL) << 56) |
               ((value & 0x000000000000FF00ULL) << 40) |
               ((value & 0x0000000000FF0000ULL) << 24) |
               ((value & 0x00000000FF000000ULL) << 8) |
               ((value & 0x000000FF00000000ULL) >> 8) |
               ((value & 0x0000FF0000000000ULL) >> 24) |
               ((value & 0x00FF000000000000ULL) >> 40) |
               ((value & 0xFF00000000000000ULL) >> 56);
    }
}

class BinaryReader
{
public:
    BinaryReader(const char* data, size_t size) noexcept
        : m_data(data), m_size(size)
    {
    }

    [[nodiscard]] size_t offset() const noexcept
    {
        return m_pos;
    }

    [[nodiscard]] size_t remaining() const noexcept
    {
        return m_size - m_pos;
    }

    bool readBytes(void* dst, size_t size) noexcept
    {
        if (size > remaining())
        {
            return false;
        }
        if (size > 0)
        {
            std::memcpy(dst, m_data + m_pos, size);
            m_pos += size;
        }
        return true;
    }

    bool readView(size_t size, std::string_view& out) noexcept
    {
        if (size > remaining())
        {
            return false;
        }
        out = std::string_view(m_data + m_pos, size);
        m_pos += size;
        return true;
    }

    bool skip(size_t size) noexcept
    {
        if (size > remaining())
        {
            return false;
        }
        m_pos += size;
        return true;
    }

    template <typename T>
    bool readLE(T& out) noexcept
    {
        static_assert(std::is_integral_v<T>);
        using Unsigned = std::make_unsigned_t<T>;
        Unsigned raw = 0;
        if (!readBytes(&raw, sizeof(raw)))
        {
            return false;
        }
        if constexpr (std::endian::native != std::endian::little &&
                      sizeof(T) > 1)
        {
            raw = byteSwap(raw);
        }
        out = bitCast<T>(raw);
        return true;
    }

private:
    const char* m_data = nullptr;
    size_t m_size = 0;
    size_t m_pos = 0;
};

class BinaryWriter
{
public:
    explicit BinaryWriter(QByteArray& out) noexcept : m_out(out) {}

    [[nodiscard]] size_t offset() const noexcept
    {
        return static_cast<size_t>(m_out.size());
    }

    void writeBytes(const void* src, size_t size)
    {
        if (size > 0)
        {
            m_out.append(bitCast<const char*>(src),
                         static_cast<qsizetype>(size));
        }
    }

    void writeView(std::string_view view)
    {
        if (!view.empty())
        {
            m_out.append(view.data(), static_cast<qsizetype>(view.size()));
        }
    }

    template <typename T>
    void writeLE(T value)
    {
        static_assert(std::is_integral_v<T>);
        using Unsigned = std::make_unsigned_t<T>;
        Unsigned raw = bitCast<Unsigned>(value);
        if constexpr (std::endian::native != std::endian::little &&
                      sizeof(T) > 1)
        {
            raw = byteSwap(raw);
        }
        writeBytes(&raw, sizeof(raw));
    }

    template <typename T>
    void patchLE(size_t offset, T value) noexcept
    {
        static_assert(std::is_integral_v<T>);
        using Unsigned = std::make_unsigned_t<T>;
        Unsigned raw = bitCast<Unsigned>(value);
        if constexpr (std::endian::native != std::endian::little &&
                      sizeof(T) > 1)
        {
            raw = byteSwap(raw);
        }
        std::memcpy(m_out.data() + offset, &raw, sizeof(raw));
    }

private:
    QByteArray& m_out;
};

uint32_t computeCrc32(const char* data, size_t size) noexcept
{
    uLong crc = crc32(0L, Z_NULL, 0);
    constexpr size_t k_chunk = 1U << 30;
    size_t pos = 0;
    while (pos < size)
    {
        const size_t step = (std::min)(size - pos, k_chunk);
        crc = crc32(crc, bitCast<const Bytef*>(data + pos),
                    static_cast<uInt>(step));
        pos += step;
    }
    return static_cast<uint32_t>(crc);
}

int hexNibble(char ch) noexcept
{
    if (ch >= '0' && ch <= '9')
    {
        return ch - '0';
    }
    if (ch >= 'a' && ch <= 'f')
    {
        return 10 + (ch - 'a');
    }
    if (ch >= 'A' && ch <= 'F')
    {
        return 10 + (ch - 'A');
    }
    return -1;
}

bool parseHexMd5(std::string_view hex, std::array<uint8_t, 16>& out) noexcept
{
    if (hex.size() != 32)
    {
        return false;
    }
    for (size_t i = 0; i < 16; ++i)
    {
        const int hi = hexNibble(hex[i * 2]);
        const int lo = hexNibble(hex[i * 2 + 1]);
        if (hi < 0 || lo < 0)
        {
            return false;
        }
        out[i] = static_cast<uint8_t>((hi << 4) | lo);
    }
    return true;
}

QByteArray hexMd5ToByteArray(const std::array<uint8_t, 16>& md5)
{
    char buf[32];
    for (size_t i = 0; i < 16; ++i)
    {
        buf[i * 2] = k_hex_digits[md5[i] >> 4];
        buf[i * 2 + 1] = k_hex_digits[md5[i] & 0x0FU];
    }
    return QByteArray(buf, 32);
}

bool appendEntryStrings(std::vector<char>& arena, std::string_view path,
                        std::string_view etag, std::string_view remote,
                        uint32_t& dataoff, uint16_t& pathlen,
                        uint16_t& etaglen, uint16_t& remotelen)
{
    constexpr size_t k_max_u16 = (std::numeric_limits<uint16_t>::max)();
    constexpr size_t k_max_u32 = (std::numeric_limits<uint32_t>::max)();

    if (path.size() > k_max_u16 || etag.size() > k_max_u16 ||
        remote.size() > k_max_u16)
    {
        return false;
    }
    const size_t total = path.size() + etag.size() + remote.size();
    if (arena.size() > k_max_u32 - total)
    {
        return false;
    }

    dataoff = static_cast<uint32_t>(arena.size());
    pathlen = static_cast<uint16_t>(path.size());
    etaglen = static_cast<uint16_t>(etag.size());
    remotelen = static_cast<uint16_t>(remote.size());

    arena.insert(arena.end(), path.begin(), path.end());
    arena.insert(arena.end(), etag.begin(), etag.end());
    arena.insert(arena.end(), remote.begin(), remote.end());
    return true;
}

void writeRecord(BinaryWriter& writer, qint64 changed, qint64 validated,
                 qint64 age, qint64 maxage,
                 const std::array<uint8_t, 16>& md5, uint32_t dataoff,
                 uint16_t pathlen, uint16_t etaglen, uint16_t remotelen,
                 uint8_t flags)
{
    writer.writeLE<int64_t>(changed);
    writer.writeLE<int64_t>(validated);
    writer.writeLE<int64_t>(age);
    writer.writeLE<int64_t>(maxage);
    writer.writeBytes(md5.data(), md5.size());
    writer.writeLE<uint32_t>(dataoff);
    writer.writeLE<uint16_t>(pathlen);
    writer.writeLE<uint16_t>(etaglen);
    writer.writeLE<uint16_t>(remotelen);
    writer.writeLE<uint8_t>(flags);
    writer.writeLE<uint8_t>(0);
}

struct ColdPathLess
{
    bool operator()(const std::pair<size_t, std::string_view>& first,
                    const std::pair<size_t, std::string_view>& second)
        const noexcept
    {
        return first.second < second.second;
    }
};

struct ActiveEntryRef
{
    std::string m_path;
    const MetaEntry* m_entry = nullptr;
};

struct ActivePathLess
{
    bool operator()(const ActiveEntryRef& first,
                    const ActiveEntryRef& second) const noexcept
    {
        return first.m_path < second.m_path;
    }
};

bool looksLikeJsonObject(const QByteArray& raw) noexcept
{
    for (const char ch : raw)
    {
        if (ch == ' ' || ch == '\t' || ch == '\r' || ch == '\n')
        {
            continue;
        }
        return ch == '{';
    }
    return false;
}

}  // namespace

void MetaCacheStore::addBase(const QString& base, const QString& root)
{
    if (m_entries.contains(base))
    {
        return;
    }
    m_entries[base].m_base_path = root;
}

bool MetaCacheStore::hasBase(const QString& base) const
{
    return m_entries.contains(base);
}

QString MetaCacheStore::basePath(const QString& base) const
{
    const auto it = m_entries.constFind(base);
    if (it != m_entries.cend())
    {
        return it->m_base_path;
    }
    return {};
}

std::string_view MetaCacheStore::arenaSlice(uint32_t offset,
                                            uint16_t length) const noexcept
{
    if (length == 0)
    {
        return {};
    }
    return std::string_view(m_arena.data() + offset, length);
}

std::string_view MetaCacheStore::pathSlice(const ColdEntry& cold) const noexcept
{
    return arenaSlice(cold.m_data_off, cold.m_path_len);
}

const MetaCacheStore::ColdEntry* MetaCacheStore::findCold(
    const EntryMap& group, std::string_view path) const noexcept
{
    size_t low = 0;
    size_t high = group.m_cold.size();
    while (low < high)
    {
        const size_t mid = low + ((high - low) / 2);
        const auto& candidate = group.m_cold[mid];
        const int cmp = pathSlice(candidate).compare(path);
        if (cmp < 0)
        {
            low = mid + 1;
        }
        else if (cmp > 0)
        {
            high = mid;
        }
        else
        {
            return &candidate;
        }
    }
    return nullptr;
}

MetaEntryPtr MetaCacheStore::hydrateCold(const QString& base,
                                         const EntryMap& group,
                                         const QString& path,
                                         const ColdEntry& cold) const
{
    auto entry = std::make_shared<MetaEntry>(MetaEntry::PrivateTag{});
    entry->m_base_id = base;
    entry->m_base_path = group.m_base_path;
    entry->m_relative_path = path;
    if ((cold.m_flags & ColdEntry::HasMd5) != 0)
    {
        entry->m_md5sum = hexMd5ToByteArray(cold.m_md5);
    }

    const uint32_t etag_off = cold.m_data_off + cold.m_path_len;
    const std::string_view etag = arenaSlice(etag_off, cold.m_etag_len);
    if (!etag.empty())
    {
        entry->m_etag =
            QByteArray(etag.data(), static_cast<qsizetype>(etag.size()));
    }

    const uint32_t remote_off = etag_off + cold.m_etag_len;
    const std::string_view remote =
        arenaSlice(remote_off, cold.m_remote_changed_len);
    if (!remote.empty())
    {
        entry->m_remote_changed_timestamp =
            QByteArray(remote.data(), static_cast<qsizetype>(remote.size()));
    }

    entry->m_local_changed_timestamp = cold.m_local_changed;
    entry->m_local_validated_timestamp = cold.m_local_validated;
    entry->m_is_eternal = (cold.m_flags & ColdEntry::Eternal) != 0;
    if (!entry->m_is_eternal)
    {
        entry->m_current_age = cold.m_current_age;
        entry->m_max_age = cold.m_max_age;
    }
    entry->m_stale = false;
    return entry;
}

MetaEntryPtr MetaCacheStore::get(const QString& base,
                                 const QString& path) const
{
    const auto base_it = m_entries.constFind(base);
    if (base_it == m_entries.cend())
    {
        return {};
    }

    const auto active_it = base_it->m_active.constFind(path);
    if (active_it != base_it->m_active.cend())
    {
        return active_it.value();
    }

    if (base_it->m_cold.empty())
    {
        return {};
    }

    const QByteArray utf8_path = path.toUtf8();
    const ColdEntry* cold = findCold(*base_it, toView(utf8_path));
    if (!cold)
    {
        return {};
    }

    auto hydrated = hydrateCold(base_it.key(), *base_it, path, *cold);
    base_it->m_active.insert(path, hydrated);
    return hydrated;
}

void MetaCacheStore::put(const QString& base, const QString& path,
                         MetaEntryPtr entry)
{
    m_entries[base].m_active[path] = std::move(entry);
}

void MetaCacheStore::disown(const QString& base, const QString& path)
{
    const auto it = m_entries.find(base);
    if (it == m_entries.end())
    {
        return;
    }
    const QByteArray utf8_path = path.toUtf8();
    if (findCold(*it, toView(utf8_path)))
    {
        it->m_active[path] = nullptr;
    }
    else
    {
        it->m_active.remove(path);
    }
}

bool MetaCacheStore::clearBase(const QString& base, QString& root)
{
    const auto it = m_entries.find(base);
    if (it == m_entries.end())
    {
        return false;
    }
    it->m_cold.clear();
    it->m_active.clear();
    root = it->m_base_path;
    return true;
}

void MetaCacheStore::clearLoadedData()
{
    m_arena.clear();
    m_arena.shrink_to_fit();
    for (auto it = m_entries.begin(); it != m_entries.end(); ++it)
    {
        it->m_cold.clear();
        it->m_cold.shrink_to_fit();
        it->m_active.clear();
    }
}

MetaCacheStore::LoadStatus MetaCacheStore::load(const QByteArray& raw)
{
    clearLoadedData();
    if (raw.size() >= static_cast<qsizetype>(sizeof(k_magic)) &&
        std::memcmp(raw.constData(), k_magic, sizeof(k_magic)) == 0)
    {
        return loadBinary(raw);
    }
    if (looksLikeJsonObject(raw))
    {
        return loadLegacyJson(raw);
    }
    return LoadStatus::Damaged;
}

MetaCacheStore::LoadStatus MetaCacheStore::loadBinary(const QByteArray& raw)
{
    const size_t total_size = static_cast<size_t>(raw.size());
    if (total_size < k_header_size)
    {
        return LoadStatus::Damaged;
    }

    BinaryReader header(raw.constData(), total_size);
    if (!header.skip(sizeof(k_magic)))
    {
        return LoadStatus::Damaged;
    }

    uint32_t version = 0;
    uint32_t base_count = 0;
    uint32_t arena_size = 0;
    uint32_t expected_crc = 0;
    if (!header.readLE(version) || !header.readLE(base_count) ||
        !header.readLE(arena_size) || !header.readLE(expected_crc))
    {
        return LoadStatus::Damaged;
    }

    if (version != k_binary_version)
    {
        return LoadStatus::UnsupportedVersion;
    }

    const size_t payload_size = total_size - k_header_size;
    if (arena_size > payload_size)
    {
        return LoadStatus::Damaged;
    }

    const uint32_t actual_crc =
        computeCrc32(raw.constData() + k_header_size, payload_size);
    if (actual_crc != expected_crc)
    {
        return LoadStatus::Damaged;
    }

    const size_t sections_size = payload_size - arena_size;
    const char* arena_ptr = raw.constData() + k_header_size + sections_size;
    BinaryReader sections(raw.constData() + k_header_size, sections_size);

    m_arena.assign(arena_ptr, arena_ptr + arena_size);

    for (uint32_t b = 0; b < base_count; ++b)
    {
        uint16_t base_len = 0;
        uint32_t entry_count = 0;
        std::string_view base_view;
        if (!sections.readLE(base_len) || !sections.readLE(entry_count) ||
            !sections.readView(base_len, base_view))
        {
            clearLoadedData();
            return LoadStatus::Damaged;
        }
        if (entry_count > sections.remaining() / k_record_size)
        {
            clearLoadedData();
            return LoadStatus::Damaged;
        }

        const QString base_key = QString::fromUtf8(
            base_view.data(), static_cast<qsizetype>(base_view.size()));
        const auto base_it = m_entries.find(base_key);
        if (base_it == m_entries.end())
        {
            if (!sections.skip(static_cast<size_t>(entry_count) *
                               k_record_size))
            {
                clearLoadedData();
                return LoadStatus::Damaged;
            }
            continue;
        }
        if (!base_it->m_cold.empty())
        {
            clearLoadedData();
            return LoadStatus::Damaged;
        }

        auto& cold_list = base_it->m_cold;
        cold_list.reserve(entry_count);

        bool has_prev = false;
        std::string_view prev_path;
        for (uint32_t i = 0; i < entry_count; ++i)
        {
            ColdEntry entry;
            int64_t changed = 0;
            int64_t validated = 0;
            int64_t age = 0;
            int64_t max_age = 0;
            uint8_t reserved = 0;

            if (!sections.readLE(changed) || !sections.readLE(validated) ||
                !sections.readLE(age) || !sections.readLE(max_age) ||
                !sections.readBytes(entry.m_md5.data(), entry.m_md5.size()) ||
                !sections.readLE(entry.m_data_off) ||
                !sections.readLE(entry.m_path_len) ||
                !sections.readLE(entry.m_etag_len) ||
                !sections.readLE(entry.m_remote_changed_len) ||
                !sections.readLE(entry.m_flags) || !sections.readLE(reserved))
            {
                clearLoadedData();
                return LoadStatus::Damaged;
            }

            if ((entry.m_flags & ~k_known_flags) != 0 || reserved != 0)
            {
                clearLoadedData();
                return LoadStatus::Damaged;
            }

            const size_t span = static_cast<size_t>(entry.m_path_len) +
                                static_cast<size_t>(entry.m_etag_len) +
                                static_cast<size_t>(entry.m_remote_changed_len);
            if (entry.m_data_off > arena_size ||
                span > arena_size - entry.m_data_off)
            {
                clearLoadedData();
                return LoadStatus::Damaged;
            }

            const std::string_view path_view = pathSlice(entry);
            if (has_prev && path_view <= prev_path)
            {
                clearLoadedData();
                return LoadStatus::Damaged;
            }
            has_prev = true;
            prev_path = path_view;

            const QString qpath = QString::fromUtf8(
                path_view.data(), static_cast<qsizetype>(path_view.size()));
            if (!FS::isSafeRelativePath(qpath))
            {
                qCWarning(lcNet)
                    << "Ignoring unsafe cached path in metacache index:"
                    << qpath;
                continue;
            }

            entry.m_local_changed = changed;
            entry.m_local_validated = validated;
            if ((entry.m_flags & ColdEntry::Eternal) == 0)
            {
                entry.m_current_age = age;
                entry.m_max_age = max_age;
            }
            cold_list.push_back(entry);
        }
    }

    if (sections.remaining() != 0)
    {
        clearLoadedData();
        return LoadStatus::Damaged;
    }

    return LoadStatus::Ok;
}

MetaCacheStore::LoadStatus MetaCacheStore::loadLegacyJson(const QByteArray& raw)
{
    QJsonParseError err;
    const QJsonDocument doc = QJsonDocument::fromJson(raw, &err);
    if (err.error != QJsonParseError::NoError || !doc.isObject())
    {
        return LoadStatus::Damaged;
    }

    const QJsonObject root = doc.object();
    const QJsonValue version_val = root.value("version"_L1);
    if (!version_val.isString() || version_val.toString() != "1"_L1)
    {
        return LoadStatus::UnsupportedVersion;
    }

    m_arena.reserve(static_cast<size_t>(raw.size()) / 3);
    const QJsonArray entries = root.value("entries"_L1).toArray();
    for (const QJsonValue& value : entries)
    {
        if (!value.isObject())
        {
            continue;
        }
        const QJsonObject obj = value.toObject();
        const QString base = obj.value("base"_L1).toString();
        const auto base_it = m_entries.find(base);
        if (base_it == m_entries.end())
        {
            continue;
        }

        const QString path = obj.value("path"_L1).toString();
        if (!FS::isSafeRelativePath(path))
        {
            qCWarning(lcNet)
                << "Ignoring unsafe cached path in metacache index:" << path;
            continue;
        }

        const QByteArray path_utf8 = path.toUtf8();
        const QByteArray etag_utf8 = obj.value("etag"_L1).toString().toUtf8();
        const QByteArray remote_utf8 =
            obj.value("remote_changed_timestamp"_L1).toString().toUtf8();
        const QByteArray md5_utf8 = obj.value("md5sum"_L1).toString().toUtf8();

        ColdEntry cold;
        cold.m_local_changed =
            static_cast<qint64>(obj.value("last_changed_timestamp"_L1).toDouble());
        cold.m_local_validated = static_cast<qint64>(
            obj.value("last_validated_timestamp"_L1).toDouble());
        if (obj.value("eternal"_L1).toBool())
        {
            cold.m_flags |= ColdEntry::Eternal;
        }
        else
        {
            cold.m_current_age =
                static_cast<qint64>(obj.value("current_age"_L1).toDouble());
            cold.m_max_age =
                static_cast<qint64>(obj.value("max_age"_L1).toDouble());
        }
        if (!md5_utf8.isEmpty() && parseHexMd5(toView(md5_utf8), cold.m_md5))
        {
            cold.m_flags |= ColdEntry::HasMd5;
        }

        if (!appendEntryStrings(m_arena, toView(path_utf8), toView(etag_utf8),
                                toView(remote_utf8), cold.m_data_off,
                                cold.m_path_len, cold.m_etag_len,
                                cold.m_remote_changed_len))
        {
            continue;
        }
        base_it->m_cold.push_back(cold);
    }

    sortAndDeduplicateCold();
    return LoadStatus::Migrated;
}

void MetaCacheStore::sortAndDeduplicateCold()
{
    std::vector<std::pair<size_t, std::string_view>> order;
    for (auto it = m_entries.begin(); it != m_entries.end(); ++it)
    {
        auto& cold = it->m_cold;
        if (cold.size() <= 1)
        {
            cold.shrink_to_fit();
            continue;
        }
        order.clear();
        order.reserve(cold.size());
        for (size_t i = 0; i < cold.size(); ++i)
        {
            order.emplace_back(i, pathSlice(cold[i]));
        }
        std::stable_sort(order.begin(), order.end(), ColdPathLess{});

        std::vector<ColdEntry> sorted;
        sorted.reserve(cold.size());
        for (size_t i = 0; i < order.size(); ++i)
        {
            if (i + 1 < order.size() && order[i].second == order[i + 1].second)
            {
                continue;
            }
            sorted.push_back(cold[order[i].first]);
        }
        sorted.shrink_to_fit();
        cold.swap(sorted);
    }
    m_arena.shrink_to_fit();
}

QByteArray MetaCacheStore::serialize(qsizetype& basecount,
                                     size_t& entrycount) const
{
    basecount = m_entries.size();
    size_t estimated_entries = 0;
    for (const auto& group : m_entries)
    {
        estimated_entries +=
            group.m_cold.size() + static_cast<size_t>(group.m_active.size());
    }

    QByteArray out;
    out.reserve(static_cast<qsizetype>(
        k_header_size + static_cast<size_t>(m_entries.size()) * 32 +
        estimated_entries * k_record_size + m_arena.size() + 64));

    BinaryWriter writer(out);
    writer.writeBytes(k_magic, sizeof(k_magic));
    writer.writeLE<uint32_t>(k_binary_version);
    writer.writeLE<uint32_t>(0);  // patched: written base count
    writer.writeLE<uint32_t>(0);  // patched: arena size
    writer.writeLE<uint32_t>(0);  // patched: crc32

    std::vector<char> out_arena;
    out_arena.reserve(m_arena.size());

    uint32_t written_bases = 0;
    entrycount = 0;
    std::vector<ActiveEntryRef> active_sorted;

    for (auto base_it = m_entries.cbegin(); base_it != m_entries.cend();
         ++base_it)
    {
        const EntryMap& group = base_it.value();
        if (group.m_cold.empty() && group.m_active.isEmpty())
        {
            continue;
        }

        const QByteArray base_utf8 = base_it.key().toUtf8();
        if (static_cast<size_t>(base_utf8.size()) >
            (std::numeric_limits<uint16_t>::max)())
        {
            continue;
        }

        active_sorted.clear();
        active_sorted.reserve(static_cast<size_t>(group.m_active.size()));
        for (auto act_it = group.m_active.cbegin();
             act_it != group.m_active.cend(); ++act_it)
        {
            const QByteArray utf8 = act_it.key().toUtf8();
            active_sorted.push_back(
                {std::string(utf8.constData(), static_cast<size_t>(utf8.size())),
                 act_it.value().get()});
        }
        std::sort(active_sorted.begin(), active_sorted.end(), ActivePathLess{});

        const size_t section_start = writer.offset();
        writer.writeLE<uint16_t>(static_cast<uint16_t>(base_utf8.size()));
        const size_t count_offset = writer.offset();
        writer.writeLE<uint32_t>(0);
        writer.writeView(toView(base_utf8));

        uint32_t group_count = 0;
        size_t cold_idx = 0;
        size_t act_idx = 0;
        while (cold_idx < group.m_cold.size() || act_idx < active_sorted.size())
        {
            int cmp = 0;
            if (cold_idx == group.m_cold.size())
            {
                cmp = 1;
            }
            else if (act_idx == active_sorted.size())
            {
                cmp = -1;
            }
            else
            {
                cmp = pathSlice(group.m_cold[cold_idx])
                          .compare(active_sorted[act_idx].m_path);
            }

            if (cmp < 0)
            {
                const ColdEntry& cold = group.m_cold[cold_idx++];
                const uint32_t etag_off = cold.m_data_off + cold.m_path_len;
                const uint32_t remote_off = etag_off + cold.m_etag_len;
                uint32_t new_off = 0;
                uint16_t path_len = 0;
                uint16_t etag_len = 0;
                uint16_t remote_len = 0;
                if (!appendEntryStrings(
                        out_arena, pathSlice(cold),
                        arenaSlice(etag_off, cold.m_etag_len),
                        arenaSlice(remote_off, cold.m_remote_changed_len),
                        new_off, path_len, etag_len, remote_len))
                {
                    continue;
                }
                writeRecord(writer, cold.m_local_changed,
                            cold.m_local_validated, cold.m_current_age,
                            cold.m_max_age, cold.m_md5, new_off, path_len,
                            etag_len, remote_len, cold.m_flags);
                ++group_count;
                continue;
            }

            if (cmp == 0)
            {
                ++cold_idx;
            }
            const ActiveEntryRef& active = active_sorted[act_idx++];
            const MetaEntry* entry = active.m_entry;
            if (!entry || entry->m_stale)
            {
                continue;
            }

            uint32_t new_off = 0;
            uint16_t path_len = 0;
            uint16_t etag_len = 0;
            uint16_t remote_len = 0;
            if (!appendEntryStrings(
                    out_arena, active.m_path, toView(entry->m_etag),
                    toView(entry->m_remote_changed_timestamp), new_off,
                    path_len, etag_len, remote_len))
            {
                continue;
            }

            std::array<uint8_t, 16> md5_bytes{};
            uint8_t flags = 0;
            if (entry->m_is_eternal)
            {
                flags |= ColdEntry::Eternal;
            }
            if (!entry->m_md5sum.isEmpty() &&
                parseHexMd5(toView(entry->m_md5sum), md5_bytes))
            {
                flags |= ColdEntry::HasMd5;
            }

            writeRecord(writer, entry->m_local_changed_timestamp,
                        entry->m_local_validated_timestamp,
                        entry->m_is_eternal ? 0 : entry->m_current_age,
                        entry->m_is_eternal ? 0 : entry->m_max_age, md5_bytes,
                        new_off, path_len, etag_len, remote_len, flags);
            ++group_count;
        }

        if (group_count == 0)
        {
            out.truncate(static_cast<qsizetype>(section_start));
            continue;
        }

        writer.patchLE<uint32_t>(count_offset, group_count);
        ++written_bases;
        entrycount += group_count;
    }

    writer.writeBytes(out_arena.data(), out_arena.size());

    writer.patchLE<uint32_t>(12, written_bases);
    writer.patchLE<uint32_t>(16, static_cast<uint32_t>(out_arena.size()));

    const uint32_t crc =
        computeCrc32(out.constData() + k_header_size,
                     static_cast<size_t>(out.size()) - k_header_size);
    writer.patchLE<uint32_t>(20, crc);

    return out;
}
