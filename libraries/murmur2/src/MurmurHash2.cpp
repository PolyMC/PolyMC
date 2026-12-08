//-----------------------------------------------------------------------------
// MurmurHash2 was written by Austin Appleby, and is placed in the public
// domain. The author hereby disclaims copyright to this source code.
//
// This was modified as to possibilitate it's usage incrementally.
// Those modifications are also placed in the public domain, and the author of
// such modifications hereby disclaims copyright to this source code.

#include "MurmurHash2.h"

#include <algorithm>
#include <cstring>
#include <limits>
#include <vector>

//-----------------------------------------------------------------------------

// 'm' and 'r' are mixing constants generated offline.
// They're not really 'magic', they just happen to work well.
const uint32_t m = 0x5bd1e995;
const int r = 24;

static uint32_t MurmurHash2(const char* data, uint32_t size)
{
    IncrementalHashInfo info{ (uint32_t)1 ^ size, (uint32_t)size };

    uint32_t i = 0;
    for (; i + 4 <= size; i += 4)
        FourBytes_MurmurHash2((const unsigned char*)data + i, info);

    unsigned char tail[4] = { 0, 0, 0, 0 };
    if (size > i)
        std::memcpy(tail, data + i, size - i);
    FourBytes_MurmurHash2(tail, info);

    return info.h;
}

uint32_t MurmurHash2(std::ifstream&& file_stream, std::size_t buffer_size, bool (*filter_out)(char))
{
    if (!file_stream.is_open() || !file_stream) {
        return 0;
    }

    bool filtered[256] = {};
    if (filter_out != nullptr) {
        for (int c = 0; c < 256; c++)
            filtered[c] = filter_out(static_cast<char>(c));
    }

    file_stream.seekg(0, file_stream.end);
    auto length = static_cast<std::streamoff>(file_stream.tellg());
    file_stream.seekg(0, file_stream.beg);

    if (file_stream && length >= 0 && length <= static_cast<std::streamoff>(32 * MiB)) {
        std::vector<char> contents(static_cast<std::size_t>(length));
        file_stream.read(contents.data(), length);
        auto read = file_stream.gcount();

        uint32_t size = 0;
        for (std::streamsize i = 0; i < read; i++) {
            if (!filtered[static_cast<unsigned char>(contents[i])])
                contents[size++] = contents[i];
        }

        file_stream.close();
        return MurmurHash2(contents.data(), size);
    }

    file_stream.clear();
    file_stream.seekg(0, file_stream.beg);

    if (buffer_size == 0) {
        buffer_size = 4 * MiB;
    }
    const std::size_t max_stream_chunk = static_cast<std::size_t>(std::numeric_limits<std::streamsize>::max());
    const std::size_t chunk_size = std::min(buffer_size, max_stream_chunk);
    std::vector<char> buffer(chunk_size);
    unsigned char data[4] = {};

    std::streamsize read = 0;
    uint32_t size = 0;

    // We need the size without the filtered out characters before actually calculating the hash,
    // to setup the initial value for the hash.
    do {
        file_stream.read(buffer.data(), static_cast<std::streamsize>(buffer.size()));
        read = file_stream.gcount();
        for (std::streamsize i = 0; i < read; i++) {
            if (!filtered[static_cast<unsigned char>(buffer[static_cast<std::size_t>(i)])])
                size += 1;
        }
    } while (file_stream); // stops at the end of the file, but also when reading failed

    file_stream.clear();
    file_stream.seekg(0, file_stream.beg);

    int index = 0;
    uint32_t processed = 0;

    // This forces a seed of 1.
    IncrementalHashInfo info{ (uint32_t)1 ^ size, (uint32_t)size };
    do {
        file_stream.read(buffer.data(), static_cast<std::streamsize>(buffer.size()));
        read = file_stream.gcount();
        for (std::streamsize i = 0; i < read && processed < size; i++) {
            char c = buffer[static_cast<std::size_t>(i)];

            if (filtered[static_cast<unsigned char>(c)])
                continue;

            data[index] = static_cast<unsigned char>(c);
            index = (index + 1) % 4;
            processed += 1;

            // Mix 4 bytes at a time into the hash
            if (index == 0)
                FourBytes_MurmurHash2(data, info);
        }
    } while (file_stream && processed < size); // stops at the end of the file, on error, or if file grew

    // Ensure finalization always executes even if the file shrank or hit a read error during pass 2
    info.len = static_cast<uint32_t>(index);
    // Do one last bit shuffle in the hash
    FourBytes_MurmurHash2(data, info);

    file_stream.close();
    return info.h;
}

void FourBytes_MurmurHash2(const unsigned char* data, IncrementalHashInfo& prev)
{
    if (prev.len >= 4) {
        // Not the final mix
        uint32_t k = static_cast<uint32_t>(data[0]) |
            (static_cast<uint32_t>(data[1]) << 8) |
            (static_cast<uint32_t>(data[2]) << 16) |
            (static_cast<uint32_t>(data[3]) << 24);

        k *= m;
        k ^= k >> r;
        k *= m;

        prev.h *= m;
        prev.h ^= k;

        prev.len -= 4;
    } else {
        // The final mix

        // Handle the last few bytes of the input array
        switch (prev.len) {
            case 3:
                prev.h ^= data[2] << 16;
                [[fallthrough]];
            case 2:
                prev.h ^= data[1] << 8;
                [[fallthrough]];
            case 1:
                prev.h ^= data[0];
                prev.h *= m;
        };

        // Do a few final mixes of the hash to ensure the last few
        // bytes are well-incorporated.

        prev.h ^= prev.h >> 13;
        prev.h *= m;
        prev.h ^= prev.h >> 15;

        prev.len = 0;
    }
}

//-----------------------------------------------------------------------------
