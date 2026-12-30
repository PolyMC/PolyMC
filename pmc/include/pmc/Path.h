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

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <type_traits>

namespace pmc
{

namespace PathDetail
{

template <typename CharT>
[[nodiscard]] constexpr CharT toAsciiUpper(CharT ch) noexcept
{
    if (ch >= static_cast<CharT>('a') && ch <= static_cast<CharT>('z'))
    {
        return static_cast<CharT>(ch - static_cast<CharT>('a') +
                                  static_cast<CharT>('A'));
    }
    return ch;
}

template <typename CharT>
[[nodiscard]] constexpr bool equalsAsciiIgnoreCase(
    std::basic_string_view<CharT> lhs, const char* rhs, size_t len) noexcept
{
    if (lhs.size() != len)
    {
        return false;
    }
    for (size_t i = 0; i < len; ++i)
    {
        if (toAsciiUpper(lhs[i]) != static_cast<CharT>(rhs[i]))
        {
            return false;
        }
    }
    return true;
}

template <typename CharT>
[[nodiscard]] constexpr bool isAllDots(
    std::basic_string_view<CharT> seg) noexcept
{
    for (const CharT ch : seg)
    {
        if (ch != static_cast<CharT>('.'))
        {
            return false;
        }
    }
    return true;
}

template <typename CharT>
[[nodiscard]] constexpr bool isControlChar(CharT ch) noexcept
{
    if constexpr (std::is_signed_v<CharT>)
    {
        return static_cast<std::make_unsigned_t<CharT>>(ch) < 0x20u;
    }
    else
    {
        return ch < static_cast<CharT>(0x20);
    }
}

template <typename CharT>
[[nodiscard]] constexpr bool isInvalidWindowsFileChar(CharT ch) noexcept
{
    if (isControlChar(ch))
    {
        return true;
    }
    switch (ch)
    {
        case static_cast<CharT>('<'):
        case static_cast<CharT>('>'):
        case static_cast<CharT>(':'):
        case static_cast<CharT>('"'):
        case static_cast<CharT>('|'):
        case static_cast<CharT>('?'):
        case static_cast<CharT>('*'):
            return true;
        default:
            return false;
    }
}

}  // namespace PathDetail

template <typename CharT>
[[nodiscard]] constexpr bool isPathSeparator(CharT ch) noexcept
{
    return ch == static_cast<CharT>('/') || ch == static_cast<CharT>('\\');
}

template <typename CharT>
[[nodiscard]] constexpr bool isWindowsReservedDeviceName(
    std::basic_string_view<CharT> base) noexcept
{
    while (!base.empty() &&
           (base.back() == static_cast<CharT>(' ') ||
            base.back() == static_cast<CharT>('.')))
    {
        base.remove_suffix(1);
    }

    const size_t dot = base.find(static_cast<CharT>('.'));
    if (dot != std::basic_string_view<CharT>::npos)
    {
        base = base.substr(0, dot);
    }
    while (!base.empty() && base.back() == static_cast<CharT>(' '))
    {
        base.remove_suffix(1);
    }
    if (base.empty() || base.size() > 7)
    {
        return false;
    }

    if (PathDetail::equalsAsciiIgnoreCase(base, "CON", 3) ||
        PathDetail::equalsAsciiIgnoreCase(base, "PRN", 3) ||
        PathDetail::equalsAsciiIgnoreCase(base, "AUX", 3) ||
        PathDetail::equalsAsciiIgnoreCase(base, "NUL", 3) ||
        PathDetail::equalsAsciiIgnoreCase(base, "CONIN$", 6) ||
        PathDetail::equalsAsciiIgnoreCase(base, "CONOUT$", 7))
    {
        return true;
    }

    if (base.size() == 4)
    {
        const auto prefix = base.substr(0, 3);
        if (PathDetail::equalsAsciiIgnoreCase(prefix, "COM", 3) ||
            PathDetail::equalsAsciiIgnoreCase(prefix, "LPT", 3))
        {
            const CharT digit = base[3];
            if (digit >= static_cast<CharT>('0') &&
                digit <= static_cast<CharT>('9'))
            {
                return true;
            }
            if constexpr (sizeof(CharT) >= 2)
            {
                const auto code = static_cast<uint32_t>(
                    static_cast<std::make_unsigned_t<CharT>>(digit));
                if (code == 0x00B9u || code == 0x00B2u || code == 0x00B3u)
                {
                    return true;
                }
            }
        }
    }
    else if constexpr (sizeof(CharT) == 1)
    {
        if (base.size() == 5)
        {
            const auto prefix = base.substr(0, 3);
            if (PathDetail::equalsAsciiIgnoreCase(prefix, "COM", 3) ||
                PathDetail::equalsAsciiIgnoreCase(prefix, "LPT", 3))
            {
                const uint8_t b0 = static_cast<uint8_t>(base[3]);
                const uint8_t b1 = static_cast<uint8_t>(base[4]);
                if (b0 == 0xC2u &&
                    (b1 == 0xB9u || b1 == 0xB2u || b1 == 0xB3u))
                {
                    return true;
                }
            }
        }
    }
    return false;
}

template <typename CharT>
[[nodiscard]] constexpr bool isSafeFileName(
    std::basic_string_view<CharT> name,
    bool winreserved =
#ifdef _WIN32
        true
#else
        false
#endif
    ) noexcept
{
    if (name.empty())
    {
        return false;
    }
    for (const CharT ch : name)
    {
        if (isPathSeparator(ch) || ch == static_cast<CharT>(':') ||
            ch == static_cast<CharT>('\0') || PathDetail::isControlChar(ch))
        {
            return false;
        }
    }

    std::basic_string_view<CharT> trimmed = name;
    while (!trimmed.empty() && trimmed.back() == static_cast<CharT>(' '))
    {
        trimmed.remove_suffix(1);
    }
    if (trimmed.empty() ||
        (trimmed.size() == 1 && trimmed[0] == static_cast<CharT>('.')) ||
        (trimmed.size() >= 2 && PathDetail::isAllDots(trimmed)))
    {
        return false;
    }
    if (winreserved && isWindowsReservedDeviceName(trimmed))
    {
        return false;
    }
    return true;
}

template <typename CharT>
[[nodiscard]] constexpr bool isSafeRelativePath(
    std::basic_string_view<CharT> path,
    bool allcolons =
#ifdef _WIN32
        true
#else
        false
#endif
    ) noexcept
{
    if (path.empty() || isPathSeparator(path.front()))
    {
        return false;
    }
    if (path.size() >= 2 && path[1] == static_cast<CharT>(':'))
    {
        return false;
    }
    for (const CharT ch : path)
    {
        if (ch == static_cast<CharT>('\0'))
        {
            return false;
        }
        if (allcolons && ch == static_cast<CharT>(':'))
        {
            return false;
        }
    }

    size_t pos = 0;
    const size_t len = path.size();
    while (pos <= len)
    {
        size_t end = pos;
        while (end < len && !isPathSeparator(path[end]))
        {
            ++end;
        }
        std::basic_string_view<CharT> seg = path.substr(pos, end - pos);
        while (!seg.empty() && seg.back() == static_cast<CharT>(' '))
        {
            seg.remove_suffix(1);
        }
        if (seg.size() >= 2 && PathDetail::isAllDots(seg))
        {
            return false;
        }
        pos = end + 1;
    }
    return true;
}

// Strict canonical relative path check for manifests and installer archives:
// no leading/trailing/consecutive separators, no invalid Windows filename
// characters, no trailing spaces/dots on segments, and no Windows reserved
// device names. When allowdotsegments is false (default), '.' and '..'
// segments are also rejected.
template <typename CharT>
[[nodiscard]] constexpr bool isStrictRelativePath(
    std::basic_string_view<CharT> path,
    bool allowdotsegments = false) noexcept
{
    if (path.empty() || isPathSeparator(path.front()) ||
        isPathSeparator(path.back()))
    {
        return false;
    }

    size_t seg_start = 0;
    for (size_t i = 0; i <= path.size(); ++i)
    {
        const bool at_sep = (i == path.size()) || isPathSeparator(path[i]);
        if (!at_sep)
        {
            if (PathDetail::isInvalidWindowsFileChar(path[i]))
            {
                return false;
            }
            continue;
        }

        const size_t seg_len = i - seg_start;
        if (seg_len == 0)
        {
            return false;
        }
        const std::basic_string_view<CharT> seg =
            path.substr(seg_start, seg_len);
        const bool is_dot_seg =
            (seg.size() == 1 && seg[0] == static_cast<CharT>('.')) ||
            (seg.size() == 2 && seg[0] == static_cast<CharT>('.') &&
             seg[1] == static_cast<CharT>('.'));
        if (is_dot_seg)
        {
            if (!allowdotsegments)
            {
                return false;
            }
            seg_start = i + 1;
            continue;
        }
        if (seg.size() >= 2 && PathDetail::isAllDots(seg))
        {
            return false;
        }
        if (seg.back() == static_cast<CharT>(' ') ||
            seg.back() == static_cast<CharT>('.'))
        {
            return false;
        }
        if (isWindowsReservedDeviceName(seg))
        {
            return false;
        }
        seg_start = i + 1;
    }
    return true;
}

template <typename CharT>
[[nodiscard]] std::basic_string<CharT> cleanRelativePath(
    std::basic_string_view<CharT> path)
{
    if (!isSafeRelativePath(path))
    {
        return {};
    }

    std::basic_string<CharT> out;
    out.reserve(path.size());

    size_t pos = 0;
    const size_t len = path.size();
    while (pos < len)
    {
        size_t end = pos;
        while (end < len && !isPathSeparator(path[end]))
        {
            ++end;
        }
        const std::basic_string_view<CharT> seg = path.substr(pos, end - pos);
        if (!seg.empty() &&
            !(seg.size() == 1 && seg[0] == static_cast<CharT>('.')))
        {
            if (!out.empty())
            {
                out.push_back(static_cast<CharT>('/'));
            }
            out.append(seg);
        }
        pos = end + 1;
    }
    return out;
}

}  // namespace pmc
