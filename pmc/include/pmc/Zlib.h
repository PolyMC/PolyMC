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

#include <zlib.h>

#include <cstddef>
#include <cstdint>
#include <span>

namespace pmc
{

[[nodiscard]] inline uint32_t crc32Chunked(
    uint32_t crc, std::span<const uint8_t> data) noexcept
{
    uLong acc = crc;
    size_t offset = 0;
    while (offset < data.size())
    {
        const size_t remaining = data.size() - offset;
        const uInt chunk =
            remaining > 0x40000000u ? 0x40000000u : static_cast<uInt>(remaining);
        acc = crc32(acc, data.data() + offset, chunk);
        offset += chunk;
    }
    return static_cast<uint32_t>(acc);
}

class DeflateGuard
{
public:
    z_stream m_stream{};

    DeflateGuard() noexcept = default;

    ~DeflateGuard() noexcept
    {
        (void)end();
    }

    DeflateGuard(const DeflateGuard&) = delete;
    DeflateGuard& operator=(const DeflateGuard&) = delete;

    [[nodiscard]] int init(int level) noexcept
    {
        (void)end();
        m_stream = {};
        const int res = deflateInit(&m_stream, level);
        m_active = (res == Z_OK);
        return res;
    }

    [[nodiscard]] int init2(int level, int method, int windowbits, int memlevel,
                            int strategy) noexcept
    {
        (void)end();
        m_stream = {};
        const int res = deflateInit2(&m_stream, level, method, windowbits,
                                     memlevel, strategy);
        m_active = (res == Z_OK);
        return res;
    }

    [[nodiscard]] int end() noexcept
    {
        if (!m_active)
        {
            return Z_OK;
        }
        m_active = false;
        return deflateEnd(&m_stream);
    }

private:
    bool m_active = false;
};

class InflateGuard
{
public:
    z_stream m_stream{};

    InflateGuard() noexcept = default;

    ~InflateGuard() noexcept
    {
        (void)end();
    }

    InflateGuard(const InflateGuard&) = delete;
    InflateGuard& operator=(const InflateGuard&) = delete;

    [[nodiscard]] int init() noexcept
    {
        (void)end();
        m_stream = {};
        const int res = inflateInit(&m_stream);
        m_active = (res == Z_OK);
        return res;
    }

    [[nodiscard]] int init2(int windowbits) noexcept
    {
        (void)end();
        m_stream = {};
        const int res = inflateInit2(&m_stream, windowbits);
        m_active = (res == Z_OK);
        return res;
    }

    [[nodiscard]] int end() noexcept
    {
        if (!m_active)
        {
            return Z_OK;
        }
        m_active = false;
        return inflateEnd(&m_stream);
    }

private:
    bool m_active = false;
};

}  // namespace pmc
