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
#include "MinMax.h"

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

// Cold cache. This contributes to significant memory savings
// If we do binary serialization anywhere else, this will be
// broken out into a proper Stream -> BitStream class structure.

namespace
{

constexpr std::array<char, 8> k_magic = {'P', 'M', 'C',  'M',
                                         'C', 'H', '\0', '\0'};
constexpr uint32_t k_binary_version = 2;
constexpr uint8_t k_known_flags = 0x03U;
constexpr char k_hex_digits[] = "0123456789abcdef";

std::string_view toView(const QByteArray& bytes) noexcept
{
    return std::string_view(bytes.constData(),
                            static_cast<size_t>(bytes.size()));
}

uint32_t computeCrc32(const char* data, size_t size) noexcept
{
    uLong crc = crc32(0L, Z_NULL, 0);
    constexpr size_t k_chunk = 1U << 30;
    size_t pos = 0;
    while (pos < size)
    {
        const size_t remaining = size - pos;
        const size_t step = PMC_MIN(remaining, k_chunk);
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

struct ColdPathLess
{
    bool operator()(
        const std::pair<size_t, std::string_view>& first,
        const std::pair<size_t, std::string_view>& second) const noexcept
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

class MetaCacheStore::BinaryReader
{
public:
    BinaryReader(const char* data, size_t size) noexcept
        : m_data(data), m_size(size)
    {
    }

    [[nodiscard]] size_t remaining() const noexcept
    {
        return m_size - m_pos;
    }

    template <typename T>
    bool read(T& out) noexcept
    {
        static_assert(std::is_trivially_copyable_v<T>);
        static_assert(std::has_unique_object_representations_v<T>);
        if (sizeof(T) > remaining())
        {
            return false;
        }
        std::memcpy(&out, m_data + m_pos, sizeof(T));
        m_pos += sizeof(T);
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

private:
    const char* m_data = nullptr;
    size_t m_size = 0;
    size_t m_pos = 0;
};

class MetaCacheStore::BinaryWriter
{
public:
    explicit BinaryWriter(QByteArray& out) noexcept : m_out(out)
    {
    }

    [[nodiscard]] size_t offset() const noexcept
    {
        return static_cast<size_t>(m_out.size());
    }

    void truncate(size_t size)
    {
        m_out.truncate(static_cast<qsizetype>(size));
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
        writeBytes(view.data(), view.size());
    }

    template <typename T>
    void write(const T& value)
    {
        static_assert(std::is_trivially_copyable_v<T>);
        static_assert(std::has_unique_object_representations_v<T>);
        writeBytes(&value, sizeof(T));
    }

    template <typename T>
    void patch(size_t offset, const T& value) noexcept
    {
        static_assert(std::is_trivially_copyable_v<T>);
        static_assert(std::has_unique_object_representations_v<T>);
        Q_ASSERT(offset <= static_cast<size_t>(m_out.size()) &&
                 sizeof(T) <= static_cast<size_t>(m_out.size()) - offset);
        std::memcpy(m_out.data() + offset, &value, sizeof(T));
    }

private:
    QByteArray& m_out;
};

// Wire format V1:
//   [FileHeader]
//   [SectionHeader + base UTF-8 + DiskRecord[entry_count]] * base_count
//   [string arena bytes (arena_size)]
// CRC32 covers all bytes following FileHeader.
struct MetaCacheStore::Wire
{
    template <typename T>
    struct LittleEndian
    {
        static_assert(std::is_integral_v<T>);
        static_assert(sizeof(T) >= 2);
        using Unsigned = std::make_unsigned_t<T>;

        std::array<uint8_t, sizeof(T)> m_bytes{};

        constexpr LittleEndian() noexcept = default;
        constexpr LittleEndian(const LittleEndian&) noexcept = default;
        constexpr LittleEndian& operator=(const LittleEndian&) noexcept =
            default;

        explicit constexpr LittleEndian(T value) noexcept
        {
            *this = value;
        }

        constexpr LittleEndian& operator=(T value) noexcept
        {
            const Unsigned raw = bitCast<Unsigned>(value);
            if constexpr (std::endian::native == std::endian::little)
            {
                m_bytes = bitCast<std::array<uint8_t, sizeof(T)>>(raw);
            }
            else
            {
                for (size_t i = 0; i < sizeof(T); ++i)
                {
                    m_bytes[i] = static_cast<uint8_t>((raw >> (i * 8)) & 0xFFU);
                }
            }
            return *this;
        }

        [[nodiscard]] constexpr T value() const noexcept
        {
            Unsigned raw = 0;
            if constexpr (std::endian::native == std::endian::little)
            {
                raw = bitCast<Unsigned>(m_bytes);
            }
            else
            {
                for (size_t i = 0; i < sizeof(T); ++i)
                {
                    raw |= static_cast<Unsigned>(m_bytes[i]) << (i * 8);
                }
            }
            return bitCast<T>(raw);
        }
    };

    using LeU16 = LittleEndian<uint16_t>;
    using LeU32 = LittleEndian<uint32_t>;
    using LeI64 = LittleEndian<int64_t>;

    struct FileHeader
    {
        std::array<char, 8> m_magic{};
        LeU32 m_version;
        LeU32 m_base_count;
        LeU32 m_arena_size;
        LeU32 m_crc32;
    };
    static_assert(sizeof(FileHeader) == 24);
    static_assert(std::is_trivially_copyable_v<FileHeader>);
    static_assert(std::has_unique_object_representations_v<FileHeader>);

    struct SectionHeader
    {
        LeU16 m_base_len;
        LeU16 m_reserved;
        LeU32 m_entry_count;
    };
    static_assert(sizeof(SectionHeader) == 8);
    static_assert(std::is_trivially_copyable_v<SectionHeader>);
    static_assert(std::has_unique_object_representations_v<SectionHeader>);

    struct DiskRecord
    {
        LeI64 m_local_changed;
        LeI64 m_local_validated;
        LeI64 m_current_age;
        LeI64 m_max_age;
        std::array<uint8_t, 16> m_md5{};
        LeU32 m_data_off;
        LeU16 m_path_len;
        LeU16 m_etag_len;
        LeU16 m_remote_changed_len;
        uint8_t m_flags = 0;
        uint8_t m_reserved = 0;

        [[nodiscard]] bool isValid(size_t arenasize) const noexcept
        {
            if ((m_flags & ~k_known_flags) != 0 || m_reserved != 0)
            {
                return false;
            }
            const uint32_t off = m_data_off.value();
            const size_t span =
                static_cast<size_t>(m_path_len.value()) +
                static_cast<size_t>(m_etag_len.value()) +
                static_cast<size_t>(m_remote_changed_len.value());
            return off <= arenasize && span <= arenasize - off;
        }

        [[nodiscard]] ColdEntry toCold() const noexcept
        {
            ColdEntry out;
            out.m_local_changed = m_local_changed.value();
            out.m_local_validated = m_local_validated.value();
            out.m_md5 = m_md5;
            out.m_data_off = m_data_off.value();
            out.m_path_len = m_path_len.value();
            out.m_etag_len = m_etag_len.value();
            out.m_remote_changed_len = m_remote_changed_len.value();
            out.m_flags = m_flags;
            if ((out.m_flags & ColdEntry::Eternal) == 0)
            {
                out.m_current_age = m_current_age.value();
                out.m_max_age = m_max_age.value();
            }
            return out;
        }

        [[nodiscard]] static DiskRecord fromCold(const ColdEntry& cold) noexcept
        {
            DiskRecord out{};
            out.m_local_changed = cold.m_local_changed;
            out.m_local_validated = cold.m_local_validated;
            out.m_current_age = cold.m_current_age;
            out.m_max_age = cold.m_max_age;
            out.m_md5 = cold.m_md5;
            out.m_data_off = cold.m_data_off;
            out.m_path_len = cold.m_path_len;
            out.m_etag_len = cold.m_etag_len;
            out.m_remote_changed_len = cold.m_remote_changed_len;
            out.m_flags = cold.m_flags;
            out.m_reserved = 0;
            return out;
        }
    };
    static_assert(sizeof(DiskRecord) == 60);
    static_assert(std::is_trivially_copyable_v<DiskRecord>);
    static_assert(std::has_unique_object_representations_v<DiskRecord>);
};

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

MetaCacheStore::EntryStrings MetaCacheStore::entryStrings(
    const ColdEntry& cold) const noexcept
{
    const uint32_t etag_off = cold.m_data_off + cold.m_path_len;
    const uint32_t remote_off = etag_off + cold.m_etag_len;
    return {
        arenaSlice(cold.m_data_off, cold.m_path_len),
        arenaSlice(etag_off, cold.m_etag_len),
        arenaSlice(remote_off, cold.m_remote_changed_len),
    };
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

    const EntryStrings strings = entryStrings(cold);
    if (!strings.m_etag.empty())
    {
        entry->m_etag =
            QByteArray(strings.m_etag.data(),
                       static_cast<qsizetype>(strings.m_etag.size()));
    }
    if (!strings.m_remote.empty())
    {
        entry->m_remote_changed_timestamp =
            QByteArray(strings.m_remote.data(),
                       static_cast<qsizetype>(strings.m_remote.size()));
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

MetaCacheStore::ColdEntry MetaCacheStore::packMetaEntry(
    const MetaEntry& entry) noexcept
{
    ColdEntry cold;
    cold.m_local_changed = entry.m_local_changed_timestamp;
    cold.m_local_validated = entry.m_local_validated_timestamp;
    if (entry.m_is_eternal)
    {
        cold.m_flags |= ColdEntry::Eternal;
    }
    else
    {
        cold.m_current_age = entry.m_current_age;
        cold.m_max_age = entry.m_max_age;
    }
    if (!entry.m_md5sum.isEmpty() &&
        parseHexMd5(toView(entry.m_md5sum), cold.m_md5))
    {
        cold.m_flags |= ColdEntry::HasMd5;
    }
    return cold;
}

MetaCacheStore::ColdEntry MetaCacheStore::parseLegacyEntry(
    const QJsonObject& obj)
{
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

    const QByteArray md5_utf8 = obj.value("md5sum"_L1).toString().toUtf8();
    if (!md5_utf8.isEmpty() && parseHexMd5(toView(md5_utf8), cold.m_md5))
    {
        cold.m_flags |= ColdEntry::HasMd5;
    }
    return cold;
}

bool MetaCacheStore::appendStrings(std::vector<char>& arena,
                                   const EntryStrings& strings,
                                   ColdEntry& target)
{
    constexpr size_t k_max_u16 = std::numeric_limits<uint16_t>::max();
    constexpr size_t k_max_u32 = std::numeric_limits<uint32_t>::max();

    if (strings.m_path.size() > k_max_u16 ||
        strings.m_etag.size() > k_max_u16 ||
        strings.m_remote.size() > k_max_u16)
    {
        return false;
    }
    const size_t total =
        strings.m_path.size() + strings.m_etag.size() + strings.m_remote.size();
    if (arena.size() > k_max_u32 - total)
    {
        return false;
    }

    target.m_data_off = static_cast<uint32_t>(arena.size());
    target.m_path_len = static_cast<uint16_t>(strings.m_path.size());
    target.m_etag_len = static_cast<uint16_t>(strings.m_etag.size());
    target.m_remote_changed_len =
        static_cast<uint16_t>(strings.m_remote.size());

    arena.insert(arena.end(), strings.m_path.begin(), strings.m_path.end());
    arena.insert(arena.end(), strings.m_etag.begin(), strings.m_etag.end());
    arena.insert(arena.end(), strings.m_remote.begin(), strings.m_remote.end());
    return true;
}

bool MetaCacheStore::writeEntry(BinaryWriter& writer, std::vector<char>& arena,
                                ColdEntry entry, const EntryStrings& strings)
{
    if (!appendStrings(arena, strings, entry))
    {
        return false;
    }
    writer.write(Wire::DiskRecord::fromCold(entry));
    return true;
}

MetaEntryPtr MetaCacheStore::get(const QString& base, const QString& path) const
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
    if (raw.size() >= static_cast<qsizetype>(k_magic.size()) &&
        std::memcmp(raw.constData(), k_magic.data(), k_magic.size()) == 0)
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
    BinaryReader reader(raw.constData(), static_cast<size_t>(raw.size()));
    Wire::FileHeader header{};
    if (!reader.read(header) || header.m_magic != k_magic)
    {
        return LoadStatus::Damaged;
    }
    if (header.m_version.value() != k_binary_version)
    {
        return LoadStatus::UnsupportedVersion;
    }

    const size_t payload_size = reader.remaining();
    const uint32_t arena_size = header.m_arena_size.value();
    if (arena_size > payload_size)
    {
        return LoadStatus::Damaged;
    }

    const char* payload_ptr = raw.constData() + sizeof(Wire::FileHeader);
    if (computeCrc32(payload_ptr, payload_size) != header.m_crc32.value())
    {
        return LoadStatus::Damaged;
    }

    const size_t sections_size = payload_size - arena_size;
    const char* arena_ptr = payload_ptr + sections_size;
    m_arena.assign(arena_ptr, arena_ptr + arena_size);

    BinaryReader sections(payload_ptr, sections_size);
    const uint32_t base_count = header.m_base_count.value();
    for (uint32_t i = 0; i < base_count; ++i)
    {
        if (!loadBinarySection(sections, arena_size))
        {
            clearLoadedData();
            return LoadStatus::Damaged;
        }
    }

    if (sections.remaining() != 0)
    {
        clearLoadedData();
        return LoadStatus::Damaged;
    }

    return LoadStatus::Ok;
}

bool MetaCacheStore::loadBinarySection(BinaryReader& sections, size_t arenasize)
{
    Wire::SectionHeader header{};
    if (!sections.read(header) || header.m_reserved.value() != 0)
    {
        return false;
    }

    const uint16_t base_len = header.m_base_len.value();
    const uint32_t entry_count = header.m_entry_count.value();

    std::string_view base_view;
    if (!sections.readView(base_len, base_view))
    {
        return false;
    }
    if (entry_count > sections.remaining() / sizeof(Wire::DiskRecord))
    {
        return false;
    }

    const QString base_key = QString::fromUtf8(
        base_view.data(), static_cast<qsizetype>(base_view.size()));
    const auto base_it = m_entries.find(base_key);
    if (base_it == m_entries.end())
    {
        return sections.skip(static_cast<size_t>(entry_count) *
                             sizeof(Wire::DiskRecord));
    }
    if (!base_it->m_cold.empty())
    {
        return false;
    }

    auto& cold_list = base_it->m_cold;
    cold_list.reserve(entry_count);

    bool has_prev = false;
    std::string_view prev_path;
    for (uint32_t i = 0; i < entry_count; ++i)
    {
        Wire::DiskRecord disk{};
        if (!sections.read(disk) || !disk.isValid(arenasize))
        {
            return false;
        }

        const ColdEntry entry = disk.toCold();
        const std::string_view path_view = pathSlice(entry);
        if (has_prev && path_view <= prev_path)
        {
            return false;
        }
        has_prev = true;
        prev_path = path_view;

        const QString qpath = QString::fromUtf8(
            path_view.data(), static_cast<qsizetype>(path_view.size()));
        if (!FS::isSafeRelativePath(qpath))
        {
            qCWarning(lcNet)
                << "Ignoring unsafe cached path in metacache index:" << qpath;
            continue;
        }
        cold_list.push_back(entry);
    }

    return true;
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
        const auto base_it = m_entries.find(obj.value("base"_L1).toString());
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

        ColdEntry cold = parseLegacyEntry(obj);
        const QByteArray path_utf8 = path.toUtf8();
        const QByteArray etag_utf8 = obj.value("etag"_L1).toString().toUtf8();
        const QByteArray remote_utf8 =
            obj.value("remote_changed_timestamp"_L1).toString().toUtf8();
        const EntryStrings strings{
            toView(path_utf8),
            toView(etag_utf8),
            toView(remote_utf8),
        };
        if (!appendStrings(m_arena, strings, cold))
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

uint32_t MetaCacheStore::serializeBase(const QString& base,
                                       const EntryMap& group,
                                       BinaryWriter& writer,
                                       std::vector<char>& arena) const
{
    if (group.m_cold.empty() && group.m_active.isEmpty())
    {
        return 0;
    }

    const QByteArray base_utf8 = base.toUtf8();
    if (static_cast<size_t>(base_utf8.size()) >
        std::numeric_limits<uint16_t>::max())
    {
        return 0;
    }

    std::vector<ActiveEntryRef> active_sorted;
    active_sorted.reserve(static_cast<size_t>(group.m_active.size()));
    for (auto it = group.m_active.cbegin(); it != group.m_active.cend(); ++it)
    {
        const QByteArray utf8 = it.key().toUtf8();
        active_sorted.push_back(
            {std::string(utf8.constData(), static_cast<size_t>(utf8.size())),
             it.value().get()});
    }
    std::sort(active_sorted.begin(), active_sorted.end(), ActivePathLess{});

    const size_t section_offset = writer.offset();
    Wire::SectionHeader section{};
    section.m_base_len = static_cast<uint16_t>(base_utf8.size());
    writer.write(section);
    writer.writeView(toView(base_utf8));

    uint32_t written = 0;
    size_t cold_idx = 0;
    size_t act_idx = 0;
    while (cold_idx < group.m_cold.size() || act_idx < active_sorted.size())
    {
        const bool have_cold = cold_idx < group.m_cold.size();
        const bool have_active = act_idx < active_sorted.size();
        int cmp = 0;
        if (!have_cold)
        {
            cmp = 1;
        }
        else if (!have_active)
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
            if (writeEntry(writer, arena, cold, entryStrings(cold)))
            {
                ++written;
            }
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

        const ColdEntry packed = packMetaEntry(*entry);
        const EntryStrings strings{
            active.m_path,
            toView(entry->m_etag),
            toView(entry->m_remote_changed_timestamp),
        };
        if (writeEntry(writer, arena, packed, strings))
        {
            ++written;
        }
    }

    if (written == 0)
    {
        writer.truncate(section_offset);
        return 0;
    }

    section.m_entry_count = written;
    writer.patch(section_offset, section);
    return written;
}

QByteArray MetaCacheStore::serialize(qsizetype& basecount,
                                     size_t& entrycount) const
{
    basecount = m_entries.size();
    entrycount = 0;

    size_t estimated_entries = 0;
    for (const auto& group : m_entries)
    {
        estimated_entries +=
            group.m_cold.size() + static_cast<size_t>(group.m_active.size());
    }

    QByteArray out;
    out.reserve(static_cast<qsizetype>(
        sizeof(Wire::FileHeader) + static_cast<size_t>(m_entries.size()) * 32 +
        estimated_entries * sizeof(Wire::DiskRecord) + m_arena.size() + 64));

    BinaryWriter writer(out);
    Wire::FileHeader header{};
    header.m_magic = k_magic;
    header.m_version = k_binary_version;
    writer.write(header);

    std::vector<char> out_arena;
    out_arena.reserve(m_arena.size());

    uint32_t written_bases = 0;
    for (auto it = m_entries.cbegin(); it != m_entries.cend(); ++it)
    {
        const uint32_t count =
            serializeBase(it.key(), it.value(), writer, out_arena);
        if (count > 0)
        {
            ++written_bases;
            entrycount += count;
        }
    }

    writer.writeBytes(out_arena.data(), out_arena.size());

    const size_t payload_size =
        static_cast<size_t>(out.size()) - sizeof(Wire::FileHeader);
    header.m_base_count = written_bases;
    header.m_arena_size = static_cast<uint32_t>(out_arena.size());
    header.m_crc32 =
        computeCrc32(out.constData() + sizeof(Wire::FileHeader), payload_size);
    writer.patch(0, header);

    return out;
}
