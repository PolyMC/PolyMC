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

#include <type_traits>

// We want to maintain C++20. This works across the tested compilers
// GCC 12+, Clang 17+, MSVC 19.44+ (VS2022)

template <typename To, typename From>
[[nodiscard]] inline constexpr To bitCast(const From& value) noexcept
{
    static_assert(sizeof(To) == sizeof(From),
                  "bitCast requires source and destination of equal size");
    static_assert(std::is_trivially_copyable_v<To>,
                  "bitCast destination type must be trivially copyable");
    static_assert(std::is_trivially_copyable_v<From>,
                  "bitCast source type must be trivially copyable");
    return __builtin_bit_cast(To, value);
}
