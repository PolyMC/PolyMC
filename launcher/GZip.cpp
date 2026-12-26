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
#include <zlib.h>
#include <QByteArray>
#include <cstring>

bool GZip::unzip(QByteArrayView compressed, QByteArray& uncompressed) noexcept
{
    if (compressed.isEmpty())
    {
        uncompressed = compressed.toByteArray();
        return true;
    }

    unsigned uncompressed_length = static_cast<unsigned>(compressed.size());
    uncompressed.clear();
    uncompressed.resize(uncompressed_length);

    z_stream stream;
    memset(&stream, 0, sizeof(stream));
    stream.next_in =
        reinterpret_cast<Bytef*>(const_cast<char*>(compressed.data()));
    stream.avail_in = static_cast<uInt>(compressed.size());

    bool done = false;

    if (inflateInit2(&stream, (16 + MAX_WBITS)) != Z_OK)
    {
        return false;
    }

    while (!done)
    {
        // If our output buffer is too small
        if (stream.total_out >= uncompressed_length)
        {
            if (uncompressed_length > (1u << 29))
            {
                inflateEnd(&stream);
                return false;
            }
            uncompressed.resize(uncompressed_length * 2);
            uncompressed_length *= 2;
        }

        stream.next_out =
            reinterpret_cast<Bytef*>(uncompressed.data() + stream.total_out);
        stream.avail_out = uncompressed_length - stream.total_out;

        // Inflate another chunk.
        const int status = inflate(&stream, Z_SYNC_FLUSH);
        if (status == Z_STREAM_END)
        {
            done = true;
        }
        else if (status != Z_OK)
        {
            break;
        }
    }

    if (inflateEnd(&stream) != Z_OK || !done)
    {
        return false;
    }

    uncompressed.resize(stream.total_out);
    return true;
}

bool GZip::zip(QByteArrayView uncompressed, QByteArray& compressed) noexcept
{
    if (uncompressed.isEmpty())
    {
        compressed = uncompressed.toByteArray();
        return true;
    }

    compressed.clear();

    z_stream stream;
    memset(&stream, 0, sizeof(stream));

    if (deflateInit2(&stream, Z_DEFAULT_COMPRESSION, Z_DEFLATED,
                     (16 + MAX_WBITS), 8, Z_DEFAULT_STRATEGY) != Z_OK)
    {
        return false;
    }

    stream.next_in =
        reinterpret_cast<Bytef*>(const_cast<char*>(uncompressed.data()));
    stream.avail_in = static_cast<uInt>(uncompressed.size());

    const auto bound =
        deflateBound(&stream, static_cast<uLong>(uncompressed.size()));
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
        stream.next_out = reinterpret_cast<Bytef*>(compressed.data() + offset);
        stream.avail_out = available;
        status = deflate(&stream, Z_FINISH);
        offset += static_cast<qsizetype>(available - stream.avail_out);
    } while (status == Z_OK);

    compressed.resize(offset);

    if (deflateEnd(&stream) != Z_OK || status != Z_STREAM_END)
    {
        return false;
    }
    return true;
}
