// SPDX-License-Identifier: GPL-3.0-only
/*
 *  PolyMC - Minecraft Launcher
 *  Copyright (C) 2022 Sefa Eyeoglu <contact@scrumplex.net>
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
 *
 * This file incorporates work covered by the following copyright and
 * permission notice:
 *
 *      Copyright 2013-2021 MultiMC Contributors
 *
 *      Licensed under the Apache License, Version 2.0 (the "License");
 *      you may not use this file except in compliance with the License.
 *      You may obtain a copy of the License at
 *
 *          http://www.apache.org/licenses/LICENSE-2.0
 *
 *      Unless required by applicable law or agreed to in writing, software
 *      distributed under the License is distributed on an "AS IS" BASIS,
 *      WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
 *      See the License for the specific language governing permissions and
 *      limitations under the License.
 */

#include "GZip.h"
#include "BitCast.h"
#include "MinMax.h"
#define ZLIB_CONST
#include <zlib.h>
#include <QByteArray>
#include <cstddef>
#include <cstring>
#include <limits>

Result<QByteArray, GZip::UnzipError> GZip::unzip(QByteArrayView compressed,
                                                 qsizetype limit) noexcept
{
    if (compressed.isEmpty())
    {
        return QByteArray();
    }
    if (limit < 0)
    {
        return Unexpected(UnzipError::InvalidLimit);
    }

    constexpr size_t default_max_bytes = size_t{512} * 1024 * 1024;
    const size_t max_bytes =
        limit > 0 ? static_cast<size_t>(limit) : default_max_bytes;
    const size_t max_qsizetype =
        static_cast<size_t>(std::numeric_limits<qsizetype>::max());
    if (max_bytes >= max_qsizetype)
    {
        return Unexpected(UnzipError::InvalidLimit);
    }
    const size_t buffer_cap = max_bytes + 1;

    z_stream stream;
    memset(&stream, 0, sizeof(stream));

    if (inflateInit2(&stream, (16 + MAX_WBITS)) != Z_OK)
    {
        return Unexpected(UnzipError::InitFailed);
    }

    const size_t compressed_size = static_cast<size_t>(compressed.size());
    size_t in_offset = 0;
    size_t total_out = 0;

    const size_t doubled_in =
        compressed_size > buffer_cap / 2 ? buffer_cap : compressed_size * 2;
    const size_t min_capacity = PMC_MAX(doubled_in, size_t{4096});
    size_t capacity = PMC_MIN(buffer_cap, min_capacity);
    QByteArray uncompressed;
    uncompressed.resize(static_cast<qsizetype>(capacity));

    constexpr size_t k_max_zlib_chunk = std::numeric_limits<uInt>::max();
    bool done = false;
    bool hit_limit = false;

    while (!done)
    {
        if (stream.avail_in == 0 && in_offset < compressed_size)
        {
            const size_t remaining_in = compressed_size - in_offset;
            const uInt chunk_in =
                static_cast<uInt>(PMC_MIN(remaining_in, k_max_zlib_chunk));
            stream.next_in =
                bitCast<const Bytef*>(compressed.data() + in_offset);
            stream.avail_in = chunk_in;
            in_offset += chunk_in;
        }

        if (total_out >= capacity)
        {
            capacity = capacity > buffer_cap / 2 ? buffer_cap : capacity * 2;
            uncompressed.resize(static_cast<qsizetype>(capacity));
        }

        const size_t remaining_out = capacity - total_out;
        const uInt chunk_out =
            static_cast<uInt>(PMC_MIN(remaining_out, k_max_zlib_chunk));
        stream.next_out = bitCast<Bytef*>(uncompressed.data() + total_out);
        stream.avail_out = chunk_out;

        const int status = inflate(&stream, Z_NO_FLUSH);
        total_out += static_cast<size_t>(chunk_out - stream.avail_out);

        if (total_out > max_bytes)
        {
            hit_limit = true;
            break;
        }

        if (status == Z_STREAM_END)
        {
            done = true;
        }
        else if (status != Z_OK)
        {
            break;
        }
    }

    const int end_status = inflateEnd(&stream);
    if (hit_limit)
    {
        return Unexpected(UnzipError::LimitExceeded);
    }

    if (end_status != Z_OK || !done)
    {
        return Unexpected(UnzipError::CorruptData);
    }

    uncompressed.resize(static_cast<qsizetype>(total_out));
    return uncompressed;
}

Result<QByteArray> GZip::zip(QByteArrayView uncompressed) noexcept
{
    if (uncompressed.isEmpty())
    {
        return QByteArray();
    }

    z_stream stream;
    memset(&stream, 0, sizeof(stream));

    if (deflateInit2(&stream, Z_DEFAULT_COMPRESSION, Z_DEFLATED,
                     (16 + MAX_WBITS), 8, Z_DEFAULT_STRATEGY) != Z_OK)
    {
        return Unexpected(
            QStringLiteral("Failed to initialize gzip deflate stream."));
    }

    stream.next_in = bitCast<const Bytef*>(uncompressed.data());
    stream.avail_in = static_cast<uInt>(uncompressed.size());

    const auto bound =
        deflateBound(&stream, static_cast<uLong>(uncompressed.size()));
    QByteArray compressed;
    compressed.resize(static_cast<qsizetype>(bound));

    int status = Z_OK;
    qsizetype offset = 0;
    do
    {
        if (offset >= compressed.size())
        {
            compressed.resize(compressed.size() * 2);
        }
        const auto available =
            static_cast<uInt>(compressed.size() - offset);
        stream.next_out = bitCast<Bytef*>(compressed.data() + offset);
        stream.avail_out = available;
        status = deflate(&stream, Z_FINISH);
        offset += static_cast<qsizetype>(available - stream.avail_out);
    } while (status == Z_OK);

    if (deflateEnd(&stream) != Z_OK || status != Z_STREAM_END)
    {
        return Unexpected(QStringLiteral("Failed to compress gzip stream."));
    }

    compressed.resize(offset);
    return compressed;
}
