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

#include <array>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <type_traits>

#include <pmc/BitCast.h>

namespace pmc
{

[[nodiscard]] inline constexpr uint16_t readLe16(
    const uint8_t* ptr) noexcept
{
    return static_cast<uint16_t>(
        static_cast<uint16_t>(ptr[0]) |
        (static_cast<uint16_t>(ptr[1]) << 8u));
}

[[nodiscard]] inline constexpr uint32_t readLe32(
    const uint8_t* ptr) noexcept
{
    return static_cast<uint32_t>(ptr[0]) |
           (static_cast<uint32_t>(ptr[1]) << 8u) |
           (static_cast<uint32_t>(ptr[2]) << 16u) |
           (static_cast<uint32_t>(ptr[3]) << 24u);
}

[[nodiscard]] inline constexpr uint64_t readLe64(
    const uint8_t* ptr) noexcept
{
    return static_cast<uint64_t>(readLe32(ptr)) |
           (static_cast<uint64_t>(readLe32(ptr + 4)) << 32u);
}

inline constexpr void writeLe16(uint8_t* ptr, uint16_t val) noexcept
{
    ptr[0] = static_cast<uint8_t>(val & 0xFFu);
    ptr[1] = static_cast<uint8_t>((val >> 8u) & 0xFFu);
}

inline constexpr void writeLe32(uint8_t* ptr, uint32_t val) noexcept
{
    ptr[0] = static_cast<uint8_t>(val & 0xFFu);
    ptr[1] = static_cast<uint8_t>((val >> 8u) & 0xFFu);
    ptr[2] = static_cast<uint8_t>((val >> 16u) & 0xFFu);
    ptr[3] = static_cast<uint8_t>((val >> 24u) & 0xFFu);
}

inline constexpr void writeLe64(uint8_t* ptr, uint64_t val) noexcept
{
    writeLe32(ptr, static_cast<uint32_t>(val & 0xFFFFFFFFu));
    writeLe32(ptr + 4, static_cast<uint32_t>((val >> 32u) & 0xFFFFFFFFu));
}

[[nodiscard]] inline constexpr uint16_t readBe16(
    const uint8_t* ptr) noexcept
{
    return static_cast<uint16_t>(
        (static_cast<uint16_t>(ptr[0]) << 8u) |
        static_cast<uint16_t>(ptr[1]));
}

[[nodiscard]] inline constexpr uint32_t readBe32(
    const uint8_t* ptr) noexcept
{
    return (static_cast<uint32_t>(ptr[0]) << 24u) |
           (static_cast<uint32_t>(ptr[1]) << 16u) |
           (static_cast<uint32_t>(ptr[2]) << 8u) |
           static_cast<uint32_t>(ptr[3]);
}

[[nodiscard]] inline constexpr uint64_t readBe64(
    const uint8_t* ptr) noexcept
{
    return (static_cast<uint64_t>(readBe32(ptr)) << 32u) |
           static_cast<uint64_t>(readBe32(ptr + 4));
}

inline constexpr void writeBe16(uint8_t* ptr, uint16_t val) noexcept
{
    ptr[0] = static_cast<uint8_t>((val >> 8u) & 0xFFu);
    ptr[1] = static_cast<uint8_t>(val & 0xFFu);
}

inline constexpr void writeBe32(uint8_t* ptr, uint32_t val) noexcept
{
    ptr[0] = static_cast<uint8_t>((val >> 24u) & 0xFFu);
    ptr[1] = static_cast<uint8_t>((val >> 16u) & 0xFFu);
    ptr[2] = static_cast<uint8_t>((val >> 8u) & 0xFFu);
    ptr[3] = static_cast<uint8_t>(val & 0xFFu);
}

inline constexpr void writeBe64(uint8_t* ptr, uint64_t val) noexcept
{
    writeBe32(ptr, static_cast<uint32_t>((val >> 32u) & 0xFFFFFFFFu));
    writeBe32(ptr + 4, static_cast<uint32_t>(val & 0xFFFFFFFFu));
}

template <typename T>
struct LittleEndian
{
    static_assert(std::is_integral_v<T>);
    static_assert(sizeof(T) >= 2);
    using Unsigned = std::make_unsigned_t<std::remove_cv_t<T>>;

    std::array<uint8_t, sizeof(T)> m_bytes{};

    constexpr LittleEndian() noexcept = default;
    constexpr LittleEndian(const LittleEndian&) noexcept = default;
    constexpr LittleEndian& operator=(const LittleEndian&) noexcept = default;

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
                m_bytes[i] = static_cast<uint8_t>((raw >> (i * 8)) & 0xFFu);
            }
        }
        return *this;
    }

    [[nodiscard]] constexpr std::remove_cv_t<T> value() const noexcept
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
        return bitCast<std::remove_cv_t<T>>(raw);
    }
};

}  // namespace pmc
