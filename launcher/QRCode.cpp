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

#include "QRCode.h"
#include "MinMax.h"

#include <stddef.h>
#include <stdlib.h>
#include <string.h>

#include <array>
#include <limits>
#include <utility>

// ISO/IEC 18004 Table 25: Low=1, Medium=0, Quartile=3, High=2.
#define QR_ECC_FORMAT_BITS(level) (((level) & 3) ^ 1)

namespace
{

constexpr int k_min_version = 1;
constexpr int k_max_version = 40;

// ISO/IEC 18004 Table 9: EC codewords per block for [Low, Medium, Quartile,
// High] and versions 1..40.
constexpr std::array<std::array<uint8_t, 40>, 4> k_ecc_per_block = {{
    {7,  10, 15, 20, 26, 18, 20, 24, 30, 18, 20, 24, 26, 30,
     22, 24, 28, 30, 28, 28, 28, 28, 30, 30, 26, 28, 30, 30,
     30, 30, 30, 30, 30, 30, 30, 30, 30, 30, 30, 30},
    {10, 16, 26, 18, 24, 16, 18, 22, 22, 26, 30, 22, 22, 24,
     24, 28, 28, 26, 26, 26, 26, 28, 28, 28, 28, 28, 28, 28,
     28, 28, 28, 28, 28, 28, 28, 28, 28, 28, 28, 28},
    {13, 22, 18, 26, 18, 24, 18, 22, 20, 24, 28, 26, 24, 20,
     30, 24, 28, 28, 26, 30, 28, 30, 30, 30, 30, 28, 30, 30,
     30, 30, 30, 30, 30, 30, 30, 30, 30, 30, 30, 30},
    {17, 28, 22, 16, 22, 28, 26, 26, 24, 28, 24, 28, 22, 24,
     24, 30, 28, 28, 26, 28, 30, 24, 30, 30, 30, 30, 30, 30,
     30, 30, 30, 30, 30, 30, 30, 30, 30, 30, 30, 30},
}};

// ISO/IEC 18004 Table 9: total error-correction blocks for [Low, Medium,
// Quartile, High] and versions 1..40.
constexpr std::array<std::array<uint8_t, 40>, 4> k_num_ec_blocks = {{
    {1,  1,  1,  1,  1,  2,  2,  2,  2,  4,  4,  4,  4,  4,
     6,  6,  6,  6,  7,  8,  8,  9,  9,  10, 12, 12, 12, 13,
     14, 15, 16, 17, 18, 19, 19, 20, 21, 22, 24, 25},
    {1,  1,  1,  2,  2,  4,  4,  4,  5,  5,  5,  8,  9,  9,
     10, 10, 11, 13, 14, 16, 17, 17, 18, 20, 21, 23, 25, 26,
     28, 29, 31, 33, 35, 37, 38, 40, 43, 45, 47, 49},
    {1,  1,  2,  2,  4,  4,  6,  6,  8,  8,  8,  10, 12, 16,
     12, 17, 16, 18, 21, 20, 23, 23, 25, 27, 29, 34, 34, 35,
     38, 40, 43, 45, 48, 51, 53, 56, 59, 62, 65, 68},
    {1,  1,  2,  4,  4,  4,  5,  6,  8,  8,  11, 11, 16, 16,
     18, 16, 19, 21, 25, 25, 25, 34, 30, 32, 35, 37, 40, 42,
     45, 48, 51, 54, 57, 60, 63, 66, 70, 74, 77, 81},
}};

enum class Mode
{
    Numeric,
    Alphanumeric,
    Byte,
};

struct BitBuffer
{
    std::vector<uint8_t> m_bytes;
    int m_bit_length = 0;

    void appendBits(uint32_t value, int count)
    {
        for (int i = count - 1; i >= 0; --i)
        {
            if ((m_bit_length & 7) == 0)
            {
                m_bytes.push_back(0);
            }
            if (((value >> i) & 1U) != 0U)
            {
                m_bytes.back() |=
                    static_cast<uint8_t>(1U << (7 - (m_bit_length & 7)));
            }
            ++m_bit_length;
        }
    }
};

struct QrMatrix
{
    int m_size = 0;
    std::vector<uint8_t> m_modules;
    std::vector<uint8_t> m_function;

    explicit QrMatrix(int size)
        : m_size(size), m_modules(size * size, 0), m_function(size * size, 0)
    {
    }

    size_t index(int col, int row) const
    {
        return row * m_size + col;
    }

    bool module(int col, int row) const
    {
        return m_modules[index(col, row)] != 0;
    }

    void setFunction(int col, int row, bool dark)
    {
        const size_t idx = index(col, row);
        m_modules[idx] = dark ? 1 : 0;
        m_function[idx] = 1;
    }
};

int alphanumericValue(char ch)
{
    if (ch >= '0' && ch <= '9')
    {
        return ch - '0';
    }
    if (ch >= 'A' && ch <= 'Z')
    {
        return 10 + (ch - 'A');
    }
    switch (ch)
    {
        case ' ':
            return 36;
        case '$':
            return 37;
        case '%':
            return 38;
        case '*':
            return 39;
        case '+':
            return 40;
        case '-':
            return 41;
        case '.':
            return 42;
        case '/':
            return 43;
        case ':':
            return 44;
        default:
            return -1;
    }
}

Mode detectMode(QByteArrayView data)
{
    bool numeric = !data.isEmpty();
    bool alphanumeric = !data.isEmpty();
    for (const char ch : data)
    {
        if (ch < '0' || ch > '9')
        {
            numeric = false;
        }
        if (alphanumericValue(ch) < 0)
        {
            alphanumeric = false;
            break;
        }
    }
    if (numeric)
    {
        return Mode::Numeric;
    }
    if (alphanumeric)
    {
        return Mode::Alphanumeric;
    }
    return Mode::Byte;
}

uint32_t modeIndicator(Mode mode)
{
    switch (mode)
    {
        case Mode::Numeric:
            return 0x1U;
        case Mode::Alphanumeric:
            return 0x2U;
        case Mode::Byte:
            return 0x4U;
    }
    return 0x4U;
}

int charCountBits(Mode mode, int version)
{
    const int range = version <= 9 ? 0 : (version <= 26 ? 1 : 2);
    constexpr std::array<std::array<int, 3>, 3> k_bits = {{
        {10, 12, 14},
        {9, 11, 13},
        {8, 16, 16},
    }};
    return k_bits[static_cast<int>(mode)][range];
}

qsizetype payloadBitLength(Mode mode, qsizetype count, int version)
{
    qsizetype bits = 4 + charCountBits(mode, version);
    switch (mode)
    {
        case Mode::Numeric:
            bits += (count / 3) * 10;
            if ((count % 3) == 1)
            {
                bits += 4;
            }
            else if ((count % 3) == 2)
            {
                bits += 7;
            }
            return bits;
        case Mode::Alphanumeric:
            bits += (count / 2) * 11 + (count % 2) * 6;
            return bits;
        case Mode::Byte:
            return bits + count * 8;
    }
    return bits + count * 8;
}

void encodePayload(Mode mode, QByteArrayView data, int version,
                   BitBuffer& buffer)
{
    const qsizetype count = data.size();
    buffer.appendBits(modeIndicator(mode), 4);
    buffer.appendBits(static_cast<uint32_t>(count),
                      charCountBits(mode, version));

    switch (mode)
    {
        case Mode::Numeric:
        {
            qsizetype idx = 0;
            while (idx + 3 <= count)
            {
                const int value = (data[idx] - '0') * 100 +
                                  (data[idx + 1] - '0') * 10 +
                                  (data[idx + 2] - '0');
                buffer.appendBits(value, 10);
                idx += 3;
            }
            if (idx + 2 == count)
            {
                const int value =
                    (data[idx] - '0') * 10 + (data[idx + 1] - '0');
                buffer.appendBits(value, 7);
            }
            else if (idx + 1 == count)
            {
                buffer.appendBits(data[idx] - '0', 4);
            }
            break;
        }
        case Mode::Alphanumeric:
        {
            qsizetype idx = 0;
            while (idx + 2 <= count)
            {
                const int value = alphanumericValue(data[idx]) * 45 +
                                  alphanumericValue(data[idx + 1]);
                buffer.appendBits(value, 11);
                idx += 2;
            }
            if (idx < count)
            {
                buffer.appendBits(alphanumericValue(data[idx]), 6);
            }
            break;
        }
        case Mode::Byte:
        {
            for (const char ch : data)
            {
                buffer.appendBits(static_cast<uint8_t>(ch), 8);
            }
            break;
        }
    }
}

int rawDataModules(int version)
{
    int result = (16 * version + 128) * version + 64;
    if (version >= 2)
    {
        const int align_count = version / 7 + 2;
        result -= (25 * align_count - 10) * align_count - 55;
        if (version >= 7)
        {
            result -= 36;
        }
    }
    return result;
}

int dataCodewordCount(int version, int level)
{
    const int ecc = level & 3;
    const int total = rawDataModules(version) / 8;
    return total - k_ecc_per_block[ecc][version - 1] *
                       k_num_ec_blocks[ecc][version - 1];
}

std::vector<int> alignmentPositions(int version)
{
    if (version == 1)
    {
        return {};
    }
    const int count = version / 7 + 2;
    const int step =
        version == 32 ? 26
                      : ((version * 4 + count * 2 + 1) / (count * 2 - 2)) * 2;
    std::vector<int> positions(count);
    positions[0] = 6;
    int pos = version * 4 + 10;
    for (int i = count - 1; i >= 1; --i)
    {
        positions[i] = pos;
        pos -= step;
    }
    return positions;
}

// Multiplication in GF(2^8) modulo x^8 + x^4 + x^3 + x^2 + 1 (0x11D).
uint8_t gfMultiply(uint8_t lhs, uint8_t rhs)
{
    int product = 0;
    for (int bit = 7; bit >= 0; --bit)
    {
        product = (product << 1) ^ ((product >> 7) * 0x11D);
        product ^= ((rhs >> bit) & 1) * lhs;
    }
    return static_cast<uint8_t>(product);
}

std::vector<uint8_t> reedSolomonDivisor(int degree)
{
    std::vector<uint8_t> coeffs(degree, 0);
    coeffs.back() = 1;

    uint8_t root = 1;
    for (int i = 0; i < degree; ++i)
    {
        for (int j = 0; j < degree; ++j)
        {
            coeffs[j] = gfMultiply(coeffs[j], root);
            if (j + 1 < degree)
            {
                coeffs[j] ^= coeffs[j + 1];
            }
        }
        root = gfMultiply(root, 0x02);
    }
    return coeffs;
}

std::vector<uint8_t> reedSolomonRemainder(const uint8_t* data, size_t length,
                                          const std::vector<uint8_t>& divisor)
{
    std::vector<uint8_t> rem(divisor.size(), 0);
    for (size_t i = 0; i < length; ++i)
    {
        const uint8_t factor = data[i] ^ rem[0];
        std::rotate(rem.begin(), rem.begin() + 1, rem.end());
        rem.back() = 0;
        for (size_t j = 0; j < divisor.size(); ++j)
        {
            rem[j] ^= gfMultiply(divisor[j], factor);
        }
    }
    return rem;
}

std::vector<uint8_t> addEccAndInterleave(const std::vector<uint8_t>& data,
                                         int version, int level)
{
    const int ecc = level & 3;
    const int num_blocks = k_num_ec_blocks[ecc][version - 1];
    const int block_ecc_len = k_ecc_per_block[ecc][version - 1];
    const int raw_codewords = rawDataModules(version) / 8;
    const int num_short_blocks = num_blocks - (raw_codewords % num_blocks);
    const int short_data_len = (raw_codewords / num_blocks) - block_ecc_len;

    const std::vector<uint8_t> divisor = reedSolomonDivisor(block_ecc_len);
    std::vector<size_t> data_offsets;
    std::vector<int> data_lengths;
    std::vector<std::vector<uint8_t>> ecc_blocks;
    data_offsets.reserve(num_blocks);
    data_lengths.reserve(num_blocks);
    ecc_blocks.reserve(num_blocks);

    size_t offset = 0;
    for (int i = 0; i < num_blocks; ++i)
    {
        const int block_len = short_data_len + (i < num_short_blocks ? 0 : 1);
        data_offsets.push_back(offset);
        data_lengths.push_back(block_len);
        ecc_blocks.push_back(
            reedSolomonRemainder(data.data() + offset, block_len, divisor));
        offset += block_len;
    }

    std::vector<uint8_t> result;
    result.reserve(raw_codewords);

    const int max_data_len =
        num_short_blocks < num_blocks ? short_data_len + 1 : short_data_len;
    for (int col = 0; col < max_data_len; ++col)
    {
        for (int b = 0; b < num_blocks; ++b)
        {
            if (col < data_lengths[b])
            {
                result.push_back(data[data_offsets[b] + col]);
            }
        }
    }

    for (int col = 0; col < block_ecc_len; ++col)
    {
        for (int b = 0; b < num_blocks; ++b)
        {
            result.push_back(ecc_blocks[b][col]);
        }
    }

    return result;
}

void drawFinderPattern(QrMatrix& matrix, int cx, int cy)
{
    for (int dy = -4; dy <= 4; ++dy)
    {
        for (int dx = -4; dx <= 4; ++dx)
        {
            const int x = cx + dx;
            const int y = cy + dy;
            if (x >= 0 && x < matrix.m_size && y >= 0 && y < matrix.m_size)
            {
                const int ax = abs(dx);
                const int ay = abs(dy);
                const int dist = PMC_MAX(ax, ay);
                matrix.setFunction(x, y, dist != 2 && dist != 4);
            }
        }
    }
}

void drawAlignmentPattern(QrMatrix& matrix, int cx, int cy)
{
    for (int dy = -2; dy <= 2; ++dy)
    {
        for (int dx = -2; dx <= 2; ++dx)
        {
            const int ax = abs(dx);
            const int ay = abs(dy);
            const int dist = PMC_MAX(ax, ay);
            matrix.setFunction(cx + dx, cy + dy, dist != 1);
        }
    }
}

void drawFormatBits(QrMatrix& matrix, int level, int mask)
{
    const int data = (QR_ECC_FORMAT_BITS(level) << 3) | mask;
    int rem = data;
    for (int i = 0; i < 10; ++i)
    {
        rem = (rem << 1) ^ ((rem >> 9) * 0x537);
    }
    const int bits = ((data << 10) | rem) ^ 0x5412;

    for (int i = 0; i <= 5; ++i)
    {
        matrix.setFunction(8, i, ((bits >> i) & 1) != 0);
    }
    matrix.setFunction(8, 7, ((bits >> 6) & 1) != 0);
    matrix.setFunction(8, 8, ((bits >> 7) & 1) != 0);
    matrix.setFunction(7, 8, ((bits >> 8) & 1) != 0);
    for (int i = 9; i < 15; ++i)
    {
        matrix.setFunction(14 - i, 8, ((bits >> i) & 1) != 0);
    }

    for (int i = 0; i < 8; ++i)
    {
        matrix.setFunction(matrix.m_size - 1 - i, 8, ((bits >> i) & 1) != 0);
    }
    for (int i = 8; i < 15; ++i)
    {
        matrix.setFunction(8, matrix.m_size - 15 + i, ((bits >> i) & 1) != 0);
    }
    matrix.setFunction(8, matrix.m_size - 8, true);
}

void drawVersionBits(QrMatrix& matrix, int version)
{
    if (version < 7)
    {
        return;
    }
    int rem = version;
    for (int i = 0; i < 12; ++i)
    {
        rem = (rem << 1) ^ ((rem >> 11) * 0x1F25);
    }
    const int bits = (version << 12) | rem;

    for (int i = 0; i < 18; ++i)
    {
        const bool dark = ((bits >> i) & 1) != 0;
        const int a = matrix.m_size - 11 + (i % 3);
        const int b = i / 3;
        matrix.setFunction(a, b, dark);
        matrix.setFunction(b, a, dark);
    }
}

void drawFunctionPatterns(QrMatrix& matrix, int version, int level)
{
    for (int i = 0; i < matrix.m_size; ++i)
    {
        matrix.setFunction(6, i, (i % 2) == 0);
        matrix.setFunction(i, 6, (i % 2) == 0);
    }

    drawFinderPattern(matrix, 3, 3);
    drawFinderPattern(matrix, matrix.m_size - 4, 3);
    drawFinderPattern(matrix, 3, matrix.m_size - 4);

    const std::vector<int> align = alignmentPositions(version);
    const size_t align_count = align.size();
    for (size_t i = 0; i < align_count; ++i)
    {
        for (size_t j = 0; j < align_count; ++j)
        {
            const bool overlaps_finder = (i == 0 && j == 0) ||
                                         (i == 0 && j + 1 == align_count) ||
                                         (i + 1 == align_count && j == 0);
            if (!overlaps_finder)
            {
                drawAlignmentPattern(matrix, align[i], align[j]);
            }
        }
    }

    drawFormatBits(matrix, level, 0);
    drawVersionBits(matrix, version);
}

void drawCodewords(QrMatrix& matrix, const std::vector<uint8_t>& codewords)
{
    size_t bit_index = 0;
    const size_t total_bits = codewords.size() * 8;

    for (int right = matrix.m_size - 1; right >= 1; right -= 2)
    {
        if (right == 6)
        {
            right = 5;
        }
        for (int vert = 0; vert < matrix.m_size; ++vert)
        {
            const bool upward = ((right + 1) & 2) == 0;
            const int row = upward ? (matrix.m_size - 1 - vert) : vert;
            for (int j = 0; j < 2; ++j)
            {
                const int col = right - j;
                const size_t idx = matrix.index(col, row);
                if (matrix.m_function[idx] != 0)
                {
                    continue;
                }
                bool dark = false;
                if (bit_index < total_bits)
                {
                    const uint8_t byte = codewords[bit_index >> 3];
                    dark = ((byte >> (7 - (bit_index & 7))) & 1U) != 0U;
                    ++bit_index;
                }
                matrix.m_modules[idx] = dark ? 1 : 0;
            }
        }
    }
}

bool maskBitOperation(int mask, int col, int row)
{
    switch (mask)
    {
        case 0:
            return ((row + col) % 2) == 0;
        case 1:
            return (row % 2) == 0;
        case 2:
            return (col % 3) == 0;
        case 3:
            return ((row + col) % 3) == 0;
        case 4:
            return ((row / 2 + col / 3) % 2) == 0;
        case 5:
            return ((row * col) % 2 + (row * col) % 3) == 0;
        case 6:
            return (((row * col) % 2 + (row * col) % 3) % 2) == 0;
        case 7:
            return (((row + col) % 2 + (row * col) % 3) % 2) == 0;
        default:
            return false;
    }
}

void applyMask(QrMatrix& matrix, int mask)
{
    for (int row = 0; row < matrix.m_size; ++row)
    {
        for (int col = 0; col < matrix.m_size; ++col)
        {
            const size_t idx = matrix.index(col, row);
            if (matrix.m_function[idx] == 0 && maskBitOperation(mask, col, row))
            {
                matrix.m_modules[idx] ^= 1U;
            }
        }
    }
}

int scoreLinePenalty(const QrMatrix& matrix, int fixed, bool horizontal)
{
    const int size = matrix.m_size;
    int penalty = 0;
    bool run_color = false;
    int run_length = 0;
    int window = 0;

    for (int step = 0; step < size; ++step)
    {
        const bool dark = horizontal ? matrix.module(step, fixed)
                                     : matrix.module(fixed, step);
        if (step == 0 || dark != run_color)
        {
            run_color = dark;
            run_length = 1;
        }
        else
        {
            ++run_length;
            if (run_length == 5)
            {
                penalty += 3;
            }
            else if (run_length > 5)
            {
                penalty += 1;
            }
        }
        window = ((window << 1) | (dark ? 1 : 0)) & 0x7FF;
        if (step >= 10 && (window == 0x5D0 || window == 0x05D))
        {
            penalty += 40;
        }
    }

    return penalty;
}

int computePenalty(const QrMatrix& matrix)
{
    const int size = matrix.m_size;
    int penalty = 0;

    // Rules 1 (adjacent runs) & 3 (finder-like 1:1:3:1:1 patterns).
    for (int i = 0; i < size; ++i)
    {
        penalty += scoreLinePenalty(matrix, i, true);
        penalty += scoreLinePenalty(matrix, i, false);
    }

    // Rule 2: 2x2 blocks of identical modules.
    for (int row = 0; row < size - 1; ++row)
    {
        for (int col = 0; col < size - 1; ++col)
        {
            const bool color = matrix.module(col, row);
            if (color == matrix.module(col + 1, row) &&
                color == matrix.module(col, row + 1) &&
                color == matrix.module(col + 1, row + 1))
            {
                penalty += 3;
            }
        }
    }

    // Rule 4: balance of dark vs light modules.
    int dark_count = 0;
    for (const uint8_t cell : matrix.m_modules)
    {
        dark_count += cell != 0 ? 1 : 0;
    }
    const int total = size * size;
    const int k = abs(dark_count * 20 - total * 10) / total;
    penalty += k * 10;

    return penalty;
}

void applyBestMask(QrMatrix& matrix, int level)
{
    int best_mask = 0;
    int best_penalty = std::numeric_limits<int>::max();
    for (int mask = 0; mask < 8; ++mask)
    {
        applyMask(matrix, mask);
        drawFormatBits(matrix, level, mask);
        const int penalty = computePenalty(matrix);
        if (penalty < best_penalty)
        {
            best_penalty = penalty;
            best_mask = mask;
        }
        applyMask(matrix, mask);
    }
    applyMask(matrix, best_mask);
    drawFormatBits(matrix, level, best_mask);
}

struct EncodedQr
{
    int m_version = 0;
    int m_size = 0;
    std::vector<uint8_t> m_modules;
};

EncodedQr encodeWithMode(QByteArrayView data, Mode mode, int level)
{
    const int ecc = level & 3;
    const qsizetype count = data.size();
    // Version 40-L numeric holds at most 7089 digits; reject larger inputs
    // early so bit-length arithmetic cannot overflow.
    if (count > 7089)
    {
        return {};
    }

    int version = 0;
    for (int candidate = k_min_version; candidate <= k_max_version; ++candidate)
    {
        const qsizetype capacity_bits = dataCodewordCount(candidate, ecc) * 8;
        if (payloadBitLength(mode, count, candidate) <= capacity_bits)
        {
            version = candidate;
            break;
        }
    }
    if (version == 0)
    {
        return {};
    }

    const int capacity_bits = dataCodewordCount(version, ecc) * 8;
    BitBuffer buffer;
    buffer.m_bytes.reserve(capacity_bits / 8);
    encodePayload(mode, data, version, buffer);

    // Terminator (up to 4 zero bits) and byte alignment.
    const int remaining_bits = capacity_bits - buffer.m_bit_length;
    buffer.appendBits(0, PMC_MIN(4, remaining_bits));
    buffer.appendBits(0, (8 - (buffer.m_bit_length & 7)) & 7);

    // Pad with alternating 0xEC and 0x11 codewords.
    for (uint8_t pad = 0xEC; buffer.m_bit_length < capacity_bits;
         pad ^= 0xEC ^ 0x11)
    {
        buffer.appendBits(pad, 8);
    }

    const std::vector<uint8_t> codewords =
        addEccAndInterleave(buffer.m_bytes, version, ecc);

    QrMatrix matrix(version * 4 + 17);
    drawFunctionPatterns(matrix, version, ecc);
    drawCodewords(matrix, codewords);
    applyBestMask(matrix, ecc);

    return {version, matrix.m_size, std::move(matrix.m_modules)};
}

}  // namespace

QRCode::QRCode(int version, int size, std::vector<uint8_t> modules)
    : m_version(version), m_size(size), m_modules(std::move(modules))
{
}

QRCode QRCode::encodeText(QStringView text, int level)
{
    const QByteArray utf8 = text.toUtf8();
    EncodedQr encoded = encodeWithMode(utf8, detectMode(utf8), level);
    return QRCode(encoded.m_version, encoded.m_size,
                  std::move(encoded.m_modules));
}

QRCode QRCode::encodeBytes(QByteArrayView data, int level)
{
    EncodedQr encoded = encodeWithMode(data, Mode::Byte, level);
    return QRCode(encoded.m_version, encoded.m_size,
                  std::move(encoded.m_modules));
}

bool QRCode::module(int col, int row) const noexcept
{
    if (col < 0 || col >= m_size || row < 0 || row >= m_size)
    {
        return false;
    }
    return m_modules[row * m_size + col] != 0;
}

QImage QRCode::toImage(int scale, int border) const
{
    if (!isValid() || scale <= 0 || border < 0)
    {
        return {};
    }
    if (border > (std::numeric_limits<int>::max() - m_size) / 2)
    {
        return {};
    }
    const int total_modules = m_size + border * 2;
    if (total_modules > std::numeric_limits<int>::max() / scale)
    {
        return {};
    }
    const int image_size = total_modules * scale;

    QImage image(image_size, image_size, QImage::Format_Grayscale8);
    if (image.isNull())
    {
        return {};
    }
    image.fill(255);

    for (int row = 0; row < m_size; ++row)
    {
        const int y_start = (row + border) * scale;
        for (int col = 0; col < m_size; ++col)
        {
            if (!module(col, row))
            {
                continue;
            }
            const int x_start = (col + border) * scale;
            for (int dy = 0; dy < scale; ++dy)
            {
                memset(image.scanLine(y_start + dy) + x_start, 0, scale);
            }
        }
    }

    return image;
}
