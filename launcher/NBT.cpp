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

#include "NBT.h"

#include <limits>
#include <utility>

using namespace Qt::StringLiterals;

namespace NBT
{

namespace
{

constexpr int g_max_depth = 512;
constexpr size_t g_max_string_bytes = 65535;
const QByteArray g_empty_bytes;

class Reader
{
public:
    Reader(const uint8_t* data, size_t size) noexcept
        : m_data(data), m_size(size)
    {
    }

    size_t remaining() const noexcept
    {
        return m_size - m_pos;
    }

    [[nodiscard]] Result<uint8_t> readU8() noexcept
    {
        if (remaining() < 1)
        {
            return std::unexpected(u"Unexpected end of NBT data"_s);
        }
        return m_data[m_pos++];
    }

    [[nodiscard]] Result<uint16_t> readU16() noexcept
    {
        if (remaining() < 2)
        {
            return std::unexpected(u"Unexpected end of NBT data"_s);
        }
        const uint16_t val = static_cast<uint16_t>(
            (static_cast<uint16_t>(m_data[m_pos]) << 8) | m_data[m_pos + 1]);
        m_pos += 2;
        return val;
    }

    [[nodiscard]] Result<uint32_t> readU32() noexcept
    {
        if (remaining() < 4)
        {
            return std::unexpected(u"Unexpected end of NBT data"_s);
        }
        const uint32_t val =
            (static_cast<uint32_t>(m_data[m_pos]) << 24) |
            (static_cast<uint32_t>(m_data[m_pos + 1]) << 16) |
            (static_cast<uint32_t>(m_data[m_pos + 2]) << 8) |
            static_cast<uint32_t>(m_data[m_pos + 3]);
        m_pos += 4;
        return val;
    }

    [[nodiscard]] Result<uint64_t> readU64() noexcept
    {
        if (remaining() < 8)
        {
            return std::unexpected(u"Unexpected end of NBT data"_s);
        }
        const uint64_t val =
            (static_cast<uint64_t>(m_data[m_pos]) << 56) |
            (static_cast<uint64_t>(m_data[m_pos + 1]) << 48) |
            (static_cast<uint64_t>(m_data[m_pos + 2]) << 40) |
            (static_cast<uint64_t>(m_data[m_pos + 3]) << 32) |
            (static_cast<uint64_t>(m_data[m_pos + 4]) << 24) |
            (static_cast<uint64_t>(m_data[m_pos + 5]) << 16) |
            (static_cast<uint64_t>(m_data[m_pos + 6]) << 8) |
            static_cast<uint64_t>(m_data[m_pos + 7]);
        m_pos += 8;
        return val;
    }

    [[nodiscard]] Result<QByteArray> readBytes(size_t count) noexcept
    {
        if (count > remaining() ||
            count > static_cast<size_t>((std::numeric_limits<qsizetype>::max)()))
        {
            return std::unexpected(u"Unexpected end of NBT data"_s);
        }
        QByteArray out(reinterpret_cast<const char*>(m_data + m_pos),
                       static_cast<qsizetype>(count));
        m_pos += count;
        return out;
    }

    [[nodiscard]] Result<QByteArray> readStringBytes() noexcept
    {
        auto len = readU16();
        if (!len)
        {
            return std::unexpected(std::move(len).error());
        }
        return readBytes(*len);
    }

    [[nodiscard]] Result<Compound> readCompound(int depth) noexcept
    {
        if (depth > g_max_depth)
        {
            return std::unexpected(u"NBT nesting depth exceeded"_s);
        }
        Compound compound;
        while (true)
        {
            auto raw_type = readU8();
            if (!raw_type)
            {
                return std::unexpected(std::move(raw_type).error());
            }
            if (*raw_type == static_cast<uint8_t>(TagType::End))
            {
                return compound;
            }
            if (*raw_type > static_cast<uint8_t>(TagType::LongArray))
            {
                return std::unexpected(
                    u"Unknown NBT tag type %1"_s.arg(*raw_type));
            }
            auto name = readStringBytes();
            if (!name)
            {
                return std::unexpected(std::move(name).error());
            }
            auto value = readPayload(static_cast<TagType>(*raw_type), depth + 1);
            if (!value)
            {
                return std::unexpected(std::move(value).error());
            }
            compound.m_entries.push_back({*std::move(name), *std::move(value)});
        }
    }

    [[nodiscard]] Result<Tag> readPayload(TagType type, int depth) noexcept
    {
        switch (type)
        {
            case TagType::Byte:
            {
                auto val = readU8();
                if (!val)
                {
                    return std::unexpected(std::move(val).error());
                }
                return Tag::makeByte(static_cast<int8_t>(*val));
            }
            case TagType::Short:
            {
                auto val = readU16();
                if (!val)
                {
                    return std::unexpected(std::move(val).error());
                }
                return Tag::makeShort(static_cast<int16_t>(*val));
            }
            case TagType::Int:
            {
                auto val = readU32();
                if (!val)
                {
                    return std::unexpected(std::move(val).error());
                }
                return Tag::makeInt(static_cast<int32_t>(*val));
            }
            case TagType::Long:
            {
                auto val = readU64();
                if (!val)
                {
                    return std::unexpected(std::move(val).error());
                }
                return Tag::makeLong(static_cast<int64_t>(*val));
            }
            case TagType::Float:
            {
                auto val = readU32();
                if (!val)
                {
                    return std::unexpected(std::move(val).error());
                }
                return Tag::makeFloatBits(*val);
            }
            case TagType::Double:
            {
                auto val = readU64();
                if (!val)
                {
                    return std::unexpected(std::move(val).error());
                }
                return Tag::makeDoubleBits(*val);
            }
            case TagType::ByteArray:
            {
                auto raw_len = readU32();
                if (!raw_len)
                {
                    return std::unexpected(std::move(raw_len).error());
                }
                const int32_t count = static_cast<int32_t>(*raw_len);
                if (count < 0)
                {
                    return std::unexpected(u"Negative NBT byte array length"_s);
                }
                auto bytes = readBytes(static_cast<size_t>(count));
                if (!bytes)
                {
                    return std::unexpected(std::move(bytes).error());
                }
                return Tag::makeByteArray(*std::move(bytes));
            }
            case TagType::String:
            {
                auto bytes = readStringBytes();
                if (!bytes)
                {
                    return std::unexpected(std::move(bytes).error());
                }
                return Tag::makeString(*std::move(bytes));
            }
            case TagType::List:
            {
                if (depth > g_max_depth)
                {
                    return std::unexpected(u"NBT nesting depth exceeded"_s);
                }
                auto raw_elem = readU8();
                if (!raw_elem)
                {
                    return std::unexpected(std::move(raw_elem).error());
                }
                if (*raw_elem > static_cast<uint8_t>(TagType::LongArray))
                {
                    return std::unexpected(
                        u"Unknown NBT list element type %1"_s.arg(*raw_elem));
                }
                auto raw_count = readU32();
                if (!raw_count)
                {
                    return std::unexpected(std::move(raw_count).error());
                }
                const int32_t count = static_cast<int32_t>(*raw_count);
                List list;
                list.m_element_type = static_cast<TagType>(*raw_elem);
                if (count <= 0)
                {
                    return Tag::makeList(std::move(list));
                }
                if (list.m_element_type == TagType::End)
                {
                    return std::unexpected(
                        u"Non-empty NBT list with End element type"_s);
                }
                const size_t min_elem_bytes =
                    minElementBytes(list.m_element_type);
                const size_t elem_count = static_cast<size_t>(count);
                if (elem_count > remaining() / min_elem_bytes)
                {
                    return std::unexpected(u"NBT list exceeds remaining data"_s);
                }
                list.m_elements.reserve(elem_count);
                for (size_t i = 0; i < elem_count; ++i)
                {
                    auto elem = readPayload(list.m_element_type, depth + 1);
                    if (!elem)
                    {
                        return std::unexpected(std::move(elem).error());
                    }
                    list.m_elements.push_back(*std::move(elem));
                }
                return Tag::makeList(std::move(list));
            }
            case TagType::Compound:
            {
                auto compound = readCompound(depth);
                if (!compound)
                {
                    return std::unexpected(std::move(compound).error());
                }
                return Tag::makeCompound(*std::move(compound));
            }
            case TagType::IntArray:
            {
                auto raw_len = readU32();
                if (!raw_len)
                {
                    return std::unexpected(std::move(raw_len).error());
                }
                const int32_t count = static_cast<int32_t>(*raw_len);
                if (count < 0)
                {
                    return std::unexpected(u"Negative NBT int array length"_s);
                }
                const size_t elem_count = static_cast<size_t>(count);
                if (elem_count > remaining() / 4)
                {
                    return std::unexpected(
                        u"NBT int array exceeds remaining data"_s);
                }
                auto bytes = readBytes(elem_count * 4);
                if (!bytes)
                {
                    return std::unexpected(std::move(bytes).error());
                }
                return Tag::makeIntArray(*std::move(bytes));
            }
            case TagType::LongArray:
            {
                auto raw_len = readU32();
                if (!raw_len)
                {
                    return std::unexpected(std::move(raw_len).error());
                }
                const int32_t count = static_cast<int32_t>(*raw_len);
                if (count < 0)
                {
                    return std::unexpected(u"Negative NBT long array length"_s);
                }
                const size_t elem_count = static_cast<size_t>(count);
                if (elem_count > remaining() / 8)
                {
                    return std::unexpected(
                        u"NBT long array exceeds remaining data"_s);
                }
                auto bytes = readBytes(elem_count * 8);
                if (!bytes)
                {
                    return std::unexpected(std::move(bytes).error());
                }
                return Tag::makeLongArray(*std::move(bytes));
            }
            case TagType::End:
                break;
        }
        return std::unexpected(u"Invalid NBT tag type"_s);
    }

private:
    static size_t minElementBytes(TagType type) noexcept
    {
        switch (type)
        {
            case TagType::Byte:
            case TagType::Compound:
                return 1;
            case TagType::Short:
            case TagType::String:
                return 2;
            case TagType::Int:
            case TagType::Float:
            case TagType::ByteArray:
            case TagType::IntArray:
            case TagType::LongArray:
                return 4;
            case TagType::List:
                return 5;
            case TagType::Long:
            case TagType::Double:
                return 8;
            case TagType::End:
                return 1;
        }
        return 1;
    }

    const uint8_t* m_data = nullptr;
    size_t m_size = 0;
    size_t m_pos = 0;
};

void writeU8(QByteArray& out, uint8_t value) noexcept
{
    out.append(static_cast<char>(value));
}

void writeU16(QByteArray& out, uint16_t value) noexcept
{
    const char buf[2] = {
        static_cast<char>((value >> 8) & 0xFF),
        static_cast<char>(value & 0xFF),
    };
    out.append(buf, 2);
}

void writeU32(QByteArray& out, uint32_t value) noexcept
{
    const char buf[4] = {
        static_cast<char>((value >> 24) & 0xFF),
        static_cast<char>((value >> 16) & 0xFF),
        static_cast<char>((value >> 8) & 0xFF),
        static_cast<char>(value & 0xFF),
    };
    out.append(buf, 4);
}

void writeU64(QByteArray& out, uint64_t value) noexcept
{
    const char buf[8] = {
        static_cast<char>((value >> 56) & 0xFF),
        static_cast<char>((value >> 48) & 0xFF),
        static_cast<char>((value >> 40) & 0xFF),
        static_cast<char>((value >> 32) & 0xFF),
        static_cast<char>((value >> 24) & 0xFF),
        static_cast<char>((value >> 16) & 0xFF),
        static_cast<char>((value >> 8) & 0xFF),
        static_cast<char>(value & 0xFF),
    };
    out.append(buf, 8);
}

[[nodiscard]] Result<> writeStringBytes(QByteArray& out,
                                        QByteArrayView bytes) noexcept
{
    if (static_cast<size_t>(bytes.size()) > g_max_string_bytes)
    {
        return std::unexpected(u"NBT string exceeds maximum length"_s);
    }
    writeU16(out, static_cast<uint16_t>(bytes.size()));
    out.append(bytes.data(), bytes.size());
    return {};
}

[[nodiscard]] Result<> writePayload(QByteArray& out, const Tag& tag,
                                    int depth) noexcept;

[[nodiscard]] Result<> writeCompound(QByteArray& out, const Compound& compound,
                                     int depth) noexcept
{
    if (depth > g_max_depth)
    {
        return std::unexpected(u"NBT nesting depth exceeded"_s);
    }
    for (const auto& entry : compound.m_entries)
    {
        if (entry.m_value.type() == TagType::End)
        {
            return std::unexpected(u"Invalid End tag inside NBT compound"_s);
        }
        writeU8(out, static_cast<uint8_t>(entry.m_value.type()));
        if (auto res = writeStringBytes(out, entry.m_name); !res)
        {
            return std::unexpected(std::move(res).error());
        }
        if (auto res = writePayload(out, entry.m_value, depth + 1); !res)
        {
            return std::unexpected(std::move(res).error());
        }
    }
    writeU8(out, static_cast<uint8_t>(TagType::End));
    return {};
}

[[nodiscard]] Result<> writePayload(QByteArray& out, const Tag& tag,
                                    int depth) noexcept
{
    switch (tag.type())
    {
        case TagType::Byte:
            writeU8(out, static_cast<uint8_t>(tag.asByte()));
            return {};
        case TagType::Short:
            writeU16(out, static_cast<uint16_t>(tag.asShort()));
            return {};
        case TagType::Int:
            writeU32(out, static_cast<uint32_t>(tag.asInt()));
            return {};
        case TagType::Long:
            writeU64(out, static_cast<uint64_t>(tag.asLong()));
            return {};
        case TagType::Float:
            writeU32(out, tag.asFloatBits());
            return {};
        case TagType::Double:
            writeU64(out, tag.asDoubleBits());
            return {};
        case TagType::ByteArray:
        {
            const QByteArray& bytes = tag.asBytes();
            if (static_cast<size_t>(bytes.size()) >
                static_cast<size_t>((std::numeric_limits<int32_t>::max)()))
            {
                return std::unexpected(u"NBT byte array exceeds int32 limit"_s);
            }
            writeU32(out, static_cast<uint32_t>(bytes.size()));
            out.append(bytes);
            return {};
        }
        case TagType::String:
            return writeStringBytes(out, tag.asBytes());
        case TagType::List:
        {
            if (depth > g_max_depth)
            {
                return std::unexpected(u"NBT nesting depth exceeded"_s);
            }
            const List* list = tag.asList();
            if (!list)
            {
                return std::unexpected(u"Null NBT list payload"_s);
            }
            if (list->m_elements.size() >
                static_cast<size_t>((std::numeric_limits<int32_t>::max)()))
            {
                return std::unexpected(u"NBT list exceeds int32 limit"_s);
            }
            const TagType elem_type = list->m_element_type;
            writeU8(out, static_cast<uint8_t>(elem_type));
            writeU32(out, static_cast<uint32_t>(list->m_elements.size()));
            for (const auto& elem : list->m_elements)
            {
                if (elem.type() != elem_type)
                {
                    return std::unexpected(
                        u"Mismatched element type inside NBT list"_s);
                }
                if (auto res = writePayload(out, elem, depth + 1); !res)
                {
                    return std::unexpected(std::move(res).error());
                }
            }
            return {};
        }
        case TagType::Compound:
        {
            const Compound* compound = tag.asCompound();
            if (!compound)
            {
                return std::unexpected(u"Null NBT compound payload"_s);
            }
            return writeCompound(out, *compound, depth);
        }
        case TagType::IntArray:
        {
            const QByteArray& bytes = tag.asBytes();
            if ((bytes.size() % 4) != 0)
            {
                return std::unexpected(u"Invalid NBT int array byte size"_s);
            }
            const size_t count = static_cast<size_t>(bytes.size() / 4);
            if (count >
                static_cast<size_t>((std::numeric_limits<int32_t>::max)()))
            {
                return std::unexpected(u"NBT int array exceeds int32 limit"_s);
            }
            writeU32(out, static_cast<uint32_t>(count));
            out.append(bytes);
            return {};
        }
        case TagType::LongArray:
        {
            const QByteArray& bytes = tag.asBytes();
            if ((bytes.size() % 8) != 0)
            {
                return std::unexpected(u"Invalid NBT long array byte size"_s);
            }
            const size_t count = static_cast<size_t>(bytes.size() / 8);
            if (count >
                static_cast<size_t>((std::numeric_limits<int32_t>::max)()))
            {
                return std::unexpected(u"NBT long array exceeds int32 limit"_s);
            }
            writeU32(out, static_cast<uint32_t>(count));
            out.append(bytes);
            return {};
        }
        case TagType::End:
            break;
    }
    return std::unexpected(u"Invalid NBT tag type"_s);
}

}  // namespace

Tag::Tag(TagType type, Payload payload) noexcept
    : m_type(type), m_payload(std::move(payload))
{
}

Tag::~Tag() noexcept = default;
Tag::Tag(Tag&& other) noexcept = default;
Tag& Tag::operator=(Tag&& other) noexcept = default;

Tag Tag::makeByte(int8_t value) noexcept
{
    return Tag(TagType::Byte, value);
}

Tag Tag::makeShort(int16_t value) noexcept
{
    return Tag(TagType::Short, value);
}

Tag Tag::makeInt(int32_t value) noexcept
{
    return Tag(TagType::Int, value);
}

Tag Tag::makeLong(int64_t value) noexcept
{
    return Tag(TagType::Long, value);
}

Tag Tag::makeFloatBits(uint32_t bits) noexcept
{
    return Tag(TagType::Float, bits);
}

Tag Tag::makeDoubleBits(uint64_t bits) noexcept
{
    return Tag(TagType::Double, bits);
}

Tag Tag::makeByteArray(QByteArray data) noexcept
{
    return Tag(TagType::ByteArray, std::move(data));
}

Tag Tag::makeString(QByteArray utf8) noexcept
{
    return Tag(TagType::String, std::move(utf8));
}

Tag Tag::makeString(const QString& text) noexcept
{
    return Tag(TagType::String, text.toUtf8());
}

Tag Tag::makeList(List list) noexcept
{
    return Tag(TagType::List, std::make_unique<List>(std::move(list)));
}

Tag Tag::makeCompound(Compound compound) noexcept
{
    return Tag(TagType::Compound,
               std::make_unique<Compound>(std::move(compound)));
}

Tag Tag::makeIntArray(QByteArray bytes) noexcept
{
    return Tag(TagType::IntArray, std::move(bytes));
}

Tag Tag::makeLongArray(QByteArray bytes) noexcept
{
    return Tag(TagType::LongArray, std::move(bytes));
}

int8_t Tag::asByte() const noexcept
{
    if (const auto* val = std::get_if<int8_t>(&m_payload))
    {
        return *val;
    }
    return 0;
}

int16_t Tag::asShort() const noexcept
{
    if (const auto* val = std::get_if<int16_t>(&m_payload))
    {
        return *val;
    }
    return 0;
}

int32_t Tag::asInt() const noexcept
{
    if (const auto* val = std::get_if<int32_t>(&m_payload))
    {
        return *val;
    }
    return 0;
}

int64_t Tag::asLong() const noexcept
{
    if (const auto* val = std::get_if<int64_t>(&m_payload))
    {
        return *val;
    }
    return 0;
}

uint32_t Tag::asFloatBits() const noexcept
{
    if (const auto* val = std::get_if<uint32_t>(&m_payload))
    {
        return *val;
    }
    return 0;
}

uint64_t Tag::asDoubleBits() const noexcept
{
    if (const auto* val = std::get_if<uint64_t>(&m_payload))
    {
        return *val;
    }
    return 0;
}

const QByteArray& Tag::asBytes() const noexcept
{
    if (const auto* val = std::get_if<QByteArray>(&m_payload))
    {
        return *val;
    }
    return g_empty_bytes;
}

QString Tag::asString() const noexcept
{
    return QString::fromUtf8(asBytes());
}

const List* Tag::asList() const noexcept
{
    if (const auto* val = std::get_if<std::unique_ptr<List>>(&m_payload))
    {
        return val->get();
    }
    return nullptr;
}

List* Tag::asList() noexcept
{
    if (auto* val = std::get_if<std::unique_ptr<List>>(&m_payload))
    {
        return val->get();
    }
    return nullptr;
}

const Compound* Tag::asCompound() const noexcept
{
    if (const auto* val = std::get_if<std::unique_ptr<Compound>>(&m_payload))
    {
        return val->get();
    }
    return nullptr;
}

Compound* Tag::asCompound() noexcept
{
    if (auto* val = std::get_if<std::unique_ptr<Compound>>(&m_payload))
    {
        return val->get();
    }
    return nullptr;
}

void List::append(Tag element) noexcept
{
    if (m_elements.empty())
    {
        m_element_type = element.type();
    }
    m_elements.push_back(std::move(element));
}

const Tag* Compound::find(QByteArrayView name) const noexcept
{
    for (const auto& entry : m_entries)
    {
        if (entry.m_name == name)
        {
            return &entry.m_value;
        }
    }
    return nullptr;
}

Tag* Compound::find(QByteArrayView name) noexcept
{
    for (auto& entry : m_entries)
    {
        if (entry.m_name == name)
        {
            return &entry.m_value;
        }
    }
    return nullptr;
}

const Tag* Compound::find(QByteArrayView name, TagType type) const noexcept
{
    const Tag* tag = find(name);
    return (tag && tag->type() == type) ? tag : nullptr;
}

Tag* Compound::find(QByteArrayView name, TagType type) noexcept
{
    Tag* tag = find(name);
    return (tag && tag->type() == type) ? tag : nullptr;
}

void Compound::set(QByteArray name, Tag value) noexcept
{
    for (auto& entry : m_entries)
    {
        if (entry.m_name == name)
        {
            entry.m_value = std::move(value);
            return;
        }
    }
    m_entries.push_back({std::move(name), std::move(value)});
}

Result<Root> parse(const QByteArray& data) noexcept
{
    Reader reader(reinterpret_cast<const uint8_t*>(data.constData()),
                  static_cast<size_t>(data.size()));
    auto root_type = reader.readU8();
    if (!root_type)
    {
        return std::unexpected(std::move(root_type).error());
    }
    if (*root_type != static_cast<uint8_t>(TagType::Compound))
    {
        return std::unexpected(
            u"Expected root NBT compound, got tag type %1"_s.arg(*root_type));
    }
    auto root_name = reader.readStringBytes();
    if (!root_name)
    {
        return std::unexpected(std::move(root_name).error());
    }
    auto compound = reader.readCompound(1);
    if (!compound)
    {
        return std::unexpected(std::move(compound).error());
    }
    return Root{*std::move(root_name), *std::move(compound)};
}

Result<QByteArray> serialize(const Compound& root, QByteArrayView name) noexcept
{
    QByteArray out;
    writeU8(out, static_cast<uint8_t>(TagType::Compound));
    if (auto res = writeStringBytes(out, name); !res)
    {
        return std::unexpected(std::move(res).error());
    }
    if (auto res = writeCompound(out, root, 1); !res)
    {
        return std::unexpected(std::move(res).error());
    }
    return out;
}

}  // namespace NBT
