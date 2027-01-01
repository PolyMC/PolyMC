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
#include <QByteArrayView>
#include <QString>
#include <QStringView>

#include <stdint.h>

#include <memory>
#include <variant>
#include <vector>

#include "Result.h"

namespace NBT
{

enum class TagType : uint8_t
{
    End = 0,
    Byte = 1,
    Short = 2,
    Int = 3,
    Long = 4,
    Float = 5,
    Double = 6,
    ByteArray = 7,
    String = 8,
    List = 9,
    Compound = 10,
    IntArray = 11,
    LongArray = 12,
};

struct List;
struct Compound;

class Tag
{
public:
    Tag() noexcept = default;
    ~Tag() noexcept;
    Tag(Tag&& other) noexcept;
    Tag& operator=(Tag&& other) noexcept;
    Tag(const Tag&) = delete;
    Tag& operator=(const Tag&) = delete;

    static Tag makeByte(int8_t value) noexcept;
    static Tag makeShort(int16_t value) noexcept;
    static Tag makeInt(int32_t value) noexcept;
    static Tag makeLong(int64_t value) noexcept;
    static Tag makeFloatBits(uint32_t bits) noexcept;
    static Tag makeDoubleBits(uint64_t bits) noexcept;
    static Tag makeByteArray(QByteArray data) noexcept;
    static Tag makeString(QByteArray utf8) noexcept;
    static Tag makeString(QStringView text) noexcept;
    static Tag makeList(List list) noexcept;
    static Tag makeCompound(Compound compound) noexcept;
    static Tag makeIntArray(QByteArray bytes) noexcept;
    static Tag makeLongArray(QByteArray bytes) noexcept;

    [[nodiscard]] Tag clone() const noexcept;

    TagType type() const noexcept
    {
        return m_type;
    }

    int8_t asByte() const noexcept;
    int16_t asShort() const noexcept;
    int32_t asInt() const noexcept;
    int64_t asLong() const noexcept;
    uint32_t asFloatBits() const noexcept;
    uint64_t asDoubleBits() const noexcept;
    const QByteArray& asBytes() const noexcept;
    QString asString() const noexcept;
    const List* asList() const noexcept;
    List* asList() noexcept;
    const Compound* asCompound() const noexcept;
    Compound* asCompound() noexcept;

private:
    using Payload =
        std::variant<std::monostate, int8_t, int16_t, int32_t, int64_t,
                     uint32_t, uint64_t, QByteArray, std::unique_ptr<List>,
                     std::unique_ptr<Compound>>;

    Tag(TagType type, Payload payload) noexcept;

    TagType m_type = TagType::End;
    Payload m_payload;
};

struct List
{
    TagType m_element_type = TagType::End;
    std::vector<Tag> m_elements;

    void append(Tag element) noexcept;
    [[nodiscard]] List clone() const noexcept;
};

struct Compound
{
    struct Entry
    {
        QByteArray m_name;
        Tag m_value;
    };

    std::vector<Entry> m_entries;

    const Tag* find(QByteArrayView name) const noexcept;
    Tag* find(QByteArrayView name) noexcept;
    const Tag* find(QByteArrayView name, TagType type) const noexcept;
    Tag* find(QByteArrayView name, TagType type) noexcept;
    void set(QByteArray name, Tag value) noexcept;
    bool remove(QByteArrayView name) noexcept;
    [[nodiscard]] Compound clone() const noexcept;
};

struct Root
{
    QByteArray m_name;
    Compound m_compound;
};

[[nodiscard]] Result<Root> parse(QByteArrayView data) noexcept;
[[nodiscard]] Result<QByteArray> serialize(
    const Compound& root, QByteArrayView name = {}) noexcept;

}  // namespace NBT
