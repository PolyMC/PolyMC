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

#include "MetaCacheStore.h"
#include "FileSystem.h"
#include "Logging.h"

#include <QDebug>

#include <algorithm>
#include <charconv>
#include <cmath>
#include <cstdlib>
#include <limits>
#include <utility>

namespace
{

constexpr char k_hex_digits[] = "0123456789abcdef";

std::string_view toView(const QByteArray& bytes) noexcept
{
    return std::string_view(bytes.constData(),
                            static_cast<size_t>(bytes.size()));
}

int hexNibble(char ch) noexcept
{
    if (ch >= '0' && ch <= '9')
    {
        return ch - '0';
    }
    if (ch >= 'a' && ch <= 'f')
    {
        return 10 + (ch - 'a');
    }
    if (ch >= 'A' && ch <= 'F')
    {
        return 10 + (ch - 'A');
    }
    return -1;
}

bool parseHexMd5(std::string_view hex, std::array<uint8_t, 16>& out) noexcept
{
    if (hex.size() != 32)
    {
        return false;
    }
    for (size_t i = 0; i < 16; ++i)
    {
        const int hi = hexNibble(hex[i * 2]);
        const int lo = hexNibble(hex[i * 2 + 1]);
        if (hi < 0 || lo < 0)
        {
            return false;
        }
        out[i] = static_cast<uint8_t>((hi << 4) | lo);
    }
    return true;
}

void formatHexMd5(const std::array<uint8_t, 16>& md5, char (&buf)[32]) noexcept
{
    for (size_t i = 0; i < 16; ++i)
    {
        buf[i * 2] = k_hex_digits[md5[i] >> 4];
        buf[i * 2 + 1] = k_hex_digits[md5[i] & 0x0FU];
    }
}

QByteArray hexMd5ToByteArray(const std::array<uint8_t, 16>& md5)
{
    char buf[32];
    formatHexMd5(md5, buf);
    return QByteArray(buf, 32);
}

void appendUtf8Codepoint(std::string& out, uint32_t cp)
{
    if (cp <= 0x7FU)
    {
        out.push_back(static_cast<char>(cp));
    }
    else if (cp <= 0x7FFU)
    {
        out.push_back(static_cast<char>(0xC0U | (cp >> 6)));
        out.push_back(static_cast<char>(0x80U | (cp & 0x3FU)));
    }
    else if (cp <= 0xFFFFU)
    {
        out.push_back(static_cast<char>(0xE0U | (cp >> 12)));
        out.push_back(static_cast<char>(0x80U | ((cp >> 6) & 0x3FU)));
        out.push_back(static_cast<char>(0x80U | (cp & 0x3FU)));
    }
    else if (cp <= 0x10FFFFU)
    {
        out.push_back(static_cast<char>(0xF0U | (cp >> 18)));
        out.push_back(static_cast<char>(0x80U | ((cp >> 12) & 0x3FU)));
        out.push_back(static_cast<char>(0x80U | ((cp >> 6) & 0x3FU)));
        out.push_back(static_cast<char>(0x80U | (cp & 0x3FU)));
    }
}

void appendJsonString(QByteArray& out, std::string_view text)
{
    out.append('"');
    size_t chunk_start = 0;
    for (size_t i = 0; i < text.size(); ++i)
    {
        const auto byte = static_cast<unsigned char>(text[i]);
        if (byte >= 0x20U && byte != '"' && byte != '\\')
        {
            continue;
        }
        if (i > chunk_start)
        {
            out.append(text.data() + chunk_start,
                       static_cast<qsizetype>(i - chunk_start));
        }
        switch (byte)
        {
            case '"':
                out.append("\\\"", 2);
                break;
            case '\\':
                out.append("\\\\", 2);
                break;
            case '\b':
                out.append("\\b", 2);
                break;
            case '\f':
                out.append("\\f", 2);
                break;
            case '\n':
                out.append("\\n", 2);
                break;
            case '\r':
                out.append("\\r", 2);
                break;
            case '\t':
                out.append("\\t", 2);
                break;
            default:
            {
                char esc[6] = {'\\', 'u', '0', '0', k_hex_digits[byte >> 4],
                               k_hex_digits[byte & 0x0FU]};
                out.append(esc, 6);
                break;
            }
        }
        chunk_start = i + 1;
    }
    if (chunk_start < text.size())
    {
        out.append(text.data() + chunk_start,
                   static_cast<qsizetype>(text.size() - chunk_start));
    }
    out.append('"');
}

void appendInt64(QByteArray& out, qint64 value)
{
    char buf[32];
    const auto res = std::to_chars(buf, buf + sizeof(buf), value);
    out.append(buf, res.ptr - buf);
}

void writeJsonEntry(QByteArray& out, bool& first, std::string_view base,
                    std::string_view path, std::string_view md5,
                    std::string_view etag, qint64 changed, qint64 validated,
                    std::string_view remote, bool eternal, qint64 age,
                    qint64 maxage)
{
    if (!first)
    {
        out.append(",\n", 2);
    }
    first = false;
    out.append("{\"base\":", 8);
    appendJsonString(out, base);
    if (!eternal)
    {
        out.append(",\"current_age\":", 15);
        appendInt64(out, age);
    }
    if (!etag.empty())
    {
        out.append(",\"etag\":", 8);
        appendJsonString(out, etag);
    }
    if (eternal)
    {
        out.append(",\"eternal\":true", 15);
    }
    out.append(",\"last_changed_timestamp\":", 26);
    appendInt64(out, changed);
    out.append(",\"last_validated_timestamp\":", 28);
    appendInt64(out, validated);
    if (!eternal)
    {
        out.append(",\"max_age\":", 11);
        appendInt64(out, maxage);
    }
    if (!md5.empty())
    {
        out.append(",\"md5sum\":", 10);
        appendJsonString(out, md5);
    }
    if (!path.empty())
    {
        out.append(",\"path\":", 8);
        appendJsonString(out, path);
    }
    if (!remote.empty())
    {
        out.append(",\"remote_changed_timestamp\":", 28);
        appendJsonString(out, remote);
    }
    out.append('}');
}

uint32_t appendToArena(std::vector<char>& arena, std::string_view text)
{
    const uint32_t offset = static_cast<uint32_t>(arena.size());
    if (!text.empty())
    {
        arena.insert(arena.end(), text.begin(), text.end());
    }
    return offset;
}

struct ColdPathLess
{
    bool operator()(const std::pair<size_t, std::string_view>& first,
                    const std::pair<size_t, std::string_view>& second)
        const noexcept
    {
        return first.second < second.second;
    }
};

struct StringViewLess
{
    bool operator()(const std::string& first,
                    std::string_view second) const noexcept
    {
        return std::string_view(first) < second;
    }
};

bool containsSorted(const std::vector<std::string>& sorted,
                    std::string_view target) noexcept
{
    const auto it = std::lower_bound(sorted.begin(), sorted.end(), target,
                                     StringViewLess{});
    return it != sorted.end() && std::string_view(*it) == target;
}

}  // namespace

struct MetaCacheStore::ParsedEntry
{
    std::string m_base;
    std::string m_path;
    std::string m_md5sum;
    std::string m_etag;
    std::string m_remote_changed;
    qint64 m_local_changed = 0;
    qint64 m_local_validated = 0;
    qint64 m_current_age = 0;
    qint64 m_max_age = 0;
    bool m_eternal = false;

    void clear() noexcept
    {
        m_base.clear();
        m_path.clear();
        m_md5sum.clear();
        m_etag.clear();
        m_remote_changed.clear();
        m_local_changed = 0;
        m_local_validated = 0;
        m_current_age = 0;
        m_max_age = 0;
        m_eternal = false;
    }
};

class MetaCacheStore::JsonScanner
{
public:
    explicit JsonScanner(std::string_view input) noexcept : m_input(input) {}

    void skipWs() noexcept
    {
        while (m_pos < m_input.size())
        {
            const char ch = m_input[m_pos];
            if (ch != ' ' && ch != '\t' && ch != '\r' && ch != '\n')
            {
                break;
            }
            ++m_pos;
        }
    }

    [[nodiscard]] bool eof() const noexcept
    {
        return m_pos >= m_input.size();
    }

    [[nodiscard]] char peekNonWs() noexcept
    {
        skipWs();
        return m_pos < m_input.size() ? m_input[m_pos] : '\0';
    }

    bool consume(char expected) noexcept
    {
        if (peekNonWs() != expected)
        {
            return false;
        }
        ++m_pos;
        return true;
    }

    bool parseString(std::string& out)
    {
        if (!consume('"'))
        {
            return false;
        }
        out.clear();
        const size_t start = m_pos;
        while (m_pos < m_input.size())
        {
            const auto byte = static_cast<unsigned char>(m_input[m_pos]);
            if (byte == '"')
            {
                out.assign(m_input.data() + start, m_pos - start);
                ++m_pos;
                return true;
            }
            if (byte == '\\')
            {
                out.assign(m_input.data() + start, m_pos - start);
                return parseEscapedTail(out);
            }
            if (byte < 0x20U)
            {
                return false;
            }
            ++m_pos;
        }
        return false;
    }

    bool parseBool(bool& out) noexcept
    {
        skipWs();
        if (m_input.substr(m_pos, 4) == "true")
        {
            m_pos += 4;
            out = true;
            return true;
        }
        if (m_input.substr(m_pos, 5) == "false")
        {
            m_pos += 5;
            out = false;
            return true;
        }
        return false;
    }

    bool parseNumber(double& out) noexcept
    {
        skipWs();
        const size_t start = m_pos;
        if (m_pos < m_input.size() && m_input[m_pos] == '-')
        {
            ++m_pos;
        }
        if (m_pos >= m_input.size())
        {
            return false;
        }
        if (m_input[m_pos] == '0')
        {
            ++m_pos;
        }
        else if (m_input[m_pos] >= '1' && m_input[m_pos] <= '9')
        {
            skipDigits();
        }
        else
        {
            return false;
        }

        bool is_float = false;
        if (m_pos < m_input.size() && m_input[m_pos] == '.')
        {
            is_float = true;
            ++m_pos;
            if (!skipDigits())
            {
                return false;
            }
        }
        if (m_pos < m_input.size() &&
            (m_input[m_pos] == 'e' || m_input[m_pos] == 'E'))
        {
            is_float = true;
            ++m_pos;
            if (m_pos < m_input.size() &&
                (m_input[m_pos] == '+' || m_input[m_pos] == '-'))
            {
                ++m_pos;
            }
            if (!skipDigits())
            {
                return false;
            }
        }

        const char* begin = m_input.data() + start;
        const char* end = m_input.data() + m_pos;
        if (!is_float)
        {
            qint64 int_val = 0;
            const auto res = std::from_chars(begin, end, int_val);
            if (res.ec == std::errc{} && res.ptr == end)
            {
                out = static_cast<double>(int_val);
                return true;
            }
        }
        char buf[128];
        const size_t len = static_cast<size_t>(end - begin);
        if (len >= sizeof(buf))
        {
            return false;
        }
        std::copy_n(begin, len, buf);
        buf[len] = '\0';
        char* parse_end = nullptr;
        out = std::strtod(buf, &parse_end);
        return parse_end == buf + len && std::isfinite(out);
    }

    bool parseStringOrSkip(std::string& out)
    {
        return peekNonWs() == '"' ? parseString(out) : skipValue();
    }

    bool parseInt64OrSkip(qint64& out)
    {
        const char ch = peekNonWs();
        if (ch != '-' && (ch < '0' || ch > '9'))
        {
            return skipValue();
        }
        double val = 0.0;
        if (!parseNumber(val))
        {
            return false;
        }
        out = static_cast<qint64>(val);
        return true;
    }

    bool parseBoolOrSkip(bool& out)
    {
        const char ch = peekNonWs();
        return (ch == 't' || ch == 'f') ? parseBool(out) : skipValue();
    }

    bool skipValue(int depth = 0)
    {
        if (depth > 32)
        {
            return false;
        }
        const char ch = peekNonWs();
        if (ch == '\0')
        {
            return false;
        }
        if (ch == '"')
        {
            std::string ignored;
            return parseString(ignored);
        }
        if (ch == '{')
        {
            return skipObject(depth + 1);
        }
        if (ch == '[')
        {
            return skipArray(depth + 1);
        }
        if (ch == 't' || ch == 'f')
        {
            bool ignored = false;
            return parseBool(ignored);
        }
        if (ch == 'n')
        {
            if (m_input.substr(m_pos, 4) != "null")
            {
                return false;
            }
            m_pos += 4;
            return true;
        }
        double ignored = 0.0;
        return parseNumber(ignored);
    }

    bool parseEntryObject(ParsedEntry& entry, std::string& key)
    {
        entry.clear();
        if (!consume('{'))
        {
            return false;
        }
        if (consume('}'))
        {
            return true;
        }
        while (true)
        {
            if (!parseString(key) || !consume(':') ||
                !parseEntryField(key, entry))
            {
                return false;
            }
            if (consume('}'))
            {
                return true;
            }
            if (!consume(','))
            {
                return false;
            }
        }
    }

private:
    bool parseEntryField(std::string_view key, ParsedEntry& entry)
    {
        if (key == "base")
        {
            return parseStringOrSkip(entry.m_base);
        }
        if (key == "path")
        {
            return parseStringOrSkip(entry.m_path);
        }
        if (key == "md5sum")
        {
            return parseStringOrSkip(entry.m_md5sum);
        }
        if (key == "etag")
        {
            return parseStringOrSkip(entry.m_etag);
        }
        if (key == "remote_changed_timestamp")
        {
            return parseStringOrSkip(entry.m_remote_changed);
        }
        if (key == "last_changed_timestamp")
        {
            return parseInt64OrSkip(entry.m_local_changed);
        }
        if (key == "last_validated_timestamp")
        {
            return parseInt64OrSkip(entry.m_local_validated);
        }
        if (key == "current_age")
        {
            return parseInt64OrSkip(entry.m_current_age);
        }
        if (key == "max_age")
        {
            return parseInt64OrSkip(entry.m_max_age);
        }
        if (key == "eternal")
        {
            return parseBoolOrSkip(entry.m_eternal);
        }
        return skipValue();
    }

    bool skipDigits() noexcept
    {
        const size_t start = m_pos;
        while (m_pos < m_input.size() && m_input[m_pos] >= '0' &&
               m_input[m_pos] <= '9')
        {
            ++m_pos;
        }
        return m_pos > start;
    }

    bool parseHex4(uint32_t& out) noexcept
    {
        if (m_pos + 4 > m_input.size())
        {
            return false;
        }
        uint32_t value = 0;
        for (size_t i = 0; i < 4; ++i)
        {
            const int nib = hexNibble(m_input[m_pos + i]);
            if (nib < 0)
            {
                return false;
            }
            value = (value << 4) | static_cast<uint32_t>(nib);
        }
        m_pos += 4;
        out = value;
        return true;
    }

    bool parseUnicodeEscape(std::string& out)
    {
        uint32_t unit = 0;
        if (!parseHex4(unit))
        {
            return false;
        }
        if (unit >= 0xDC00U && unit <= 0xDFFFU)
        {
            appendUtf8Codepoint(out, 0xFFFDU);
            return true;
        }
        if (unit < 0xD800U || unit > 0xDBFFU)
        {
            appendUtf8Codepoint(out, unit);
            return true;
        }
        if (m_pos + 2 <= m_input.size() && m_input[m_pos] == '\\' &&
            m_input[m_pos + 1] == 'u')
        {
            m_pos += 2;
            uint32_t low = 0;
            if (!parseHex4(low))
            {
                return false;
            }
            if (low >= 0xDC00U && low <= 0xDFFFU)
            {
                appendUtf8Codepoint(
                    out,
                    0x10000U + (((unit - 0xD800U) << 10) | (low - 0xDC00U)));
                return true;
            }
        }
        appendUtf8Codepoint(out, 0xFFFDU);
        return true;
    }

    bool parseEscapedTail(std::string& out)
    {
        while (m_pos < m_input.size())
        {
            const auto byte = static_cast<unsigned char>(m_input[m_pos]);
            if (byte == '"')
            {
                ++m_pos;
                return true;
            }
            if (byte < 0x20U)
            {
                return false;
            }
            if (byte != '\\')
            {
                out.push_back(static_cast<char>(byte));
                ++m_pos;
                continue;
            }
            ++m_pos;
            if (m_pos >= m_input.size())
            {
                return false;
            }
            switch (m_input[m_pos++])
            {
                case '"':
                    out.push_back('"');
                    break;
                case '\\':
                    out.push_back('\\');
                    break;
                case '/':
                    out.push_back('/');
                    break;
                case 'b':
                    out.push_back('\b');
                    break;
                case 'f':
                    out.push_back('\f');
                    break;
                case 'n':
                    out.push_back('\n');
                    break;
                case 'r':
                    out.push_back('\r');
                    break;
                case 't':
                    out.push_back('\t');
                    break;
                case 'u':
                    if (!parseUnicodeEscape(out))
                    {
                        return false;
                    }
                    break;
                default:
                    return false;
            }
        }
        return false;
    }

    bool skipObject(int depth)
    {
        ++m_pos;
        if (consume('}'))
        {
            return true;
        }
        std::string key;
        while (true)
        {
            if (!parseString(key) || !consume(':') || !skipValue(depth))
            {
                return false;
            }
            if (consume('}'))
            {
                return true;
            }
            if (!consume(','))
            {
                return false;
            }
        }
    }

    bool skipArray(int depth)
    {
        ++m_pos;
        if (consume(']'))
        {
            return true;
        }
        while (true)
        {
            if (!skipValue(depth))
            {
                return false;
            }
            if (consume(']'))
            {
                return true;
            }
            if (!consume(','))
            {
                return false;
            }
        }
    }

    std::string_view m_input;
    size_t m_pos = 0;
};

void MetaCacheStore::addBase(const QString& base, const QString& root)
{
    if (m_entries.contains(base))
    {
        return;
    }
    m_entries[base].m_base_path = root;
}

bool MetaCacheStore::hasBase(const QString& base) const
{
    return m_entries.contains(base);
}

QString MetaCacheStore::basePath(const QString& base) const
{
    const auto it = m_entries.constFind(base);
    if (it != m_entries.cend())
    {
        return it->m_base_path;
    }
    return {};
}

std::string_view MetaCacheStore::arenaSlice(uint32_t offset,
                                            uint16_t length) const noexcept
{
    if (length == 0)
    {
        return {};
    }
    return std::string_view(m_arena.data() + offset, length);
}

const MetaCacheStore::ColdEntry* MetaCacheStore::findCold(
    const EntryMap& group, std::string_view path) const noexcept
{
    size_t low = 0;
    size_t high = group.m_cold.size();
    while (low < high)
    {
        const size_t mid = low + ((high - low) / 2);
        const auto& candidate = group.m_cold[mid];
        const int cmp =
            arenaSlice(candidate.m_path_off, candidate.m_path_len).compare(path);
        if (cmp < 0)
        {
            low = mid + 1;
        }
        else if (cmp > 0)
        {
            high = mid;
        }
        else
        {
            return &candidate;
        }
    }
    return nullptr;
}

MetaEntryPtr MetaCacheStore::hydrateCold(const QString& base,
                                         const EntryMap& group,
                                         const QString& path,
                                         const ColdEntry& cold) const
{
    auto entry = std::make_shared<MetaEntry>(MetaEntry::PrivateTag{});
    entry->m_base_id = base;
    entry->m_base_path = group.m_base_path;
    entry->m_relative_path = path;
    if ((cold.m_flags & ColdEntry::HasMd5) != 0)
    {
        entry->m_md5sum = hexMd5ToByteArray(cold.m_md5);
    }
    const std::string_view etag = arenaSlice(cold.m_etag_off, cold.m_etag_len);
    if (!etag.empty())
    {
        entry->m_etag =
            QByteArray(etag.data(), static_cast<qsizetype>(etag.size()));
    }
    const std::string_view remote =
        arenaSlice(cold.m_remote_changed_off, cold.m_remote_changed_len);
    if (!remote.empty())
    {
        entry->m_remote_changed_timestamp =
            QByteArray(remote.data(), static_cast<qsizetype>(remote.size()));
    }
    entry->m_local_changed_timestamp = cold.m_local_changed;
    entry->m_local_validated_timestamp = cold.m_local_validated;
    entry->m_is_eternal = (cold.m_flags & ColdEntry::Eternal) != 0;
    if (!entry->m_is_eternal)
    {
        entry->m_current_age = cold.m_current_age;
        entry->m_max_age = cold.m_max_age;
    }
    entry->m_stale = false;
    return entry;
}

MetaEntryPtr MetaCacheStore::get(const QString& base,
                                 const QString& path) const
{
    const auto base_it = m_entries.constFind(base);
    if (base_it == m_entries.cend())
    {
        return {};
    }

    const auto active_it = base_it->m_active.constFind(path);
    if (active_it != base_it->m_active.cend())
    {
        return active_it.value();
    }

    if (base_it->m_cold.empty())
    {
        return {};
    }

    const QByteArray utf8_path = path.toUtf8();
    const ColdEntry* cold = findCold(*base_it, toView(utf8_path));
    if (!cold)
    {
        return {};
    }

    auto hydrated = hydrateCold(base_it.key(), *base_it, path, *cold);
    base_it->m_active.insert(path, hydrated);
    return hydrated;
}

void MetaCacheStore::put(const QString& base, const QString& path,
                         MetaEntryPtr entry)
{
    m_entries[base].m_active[path] = std::move(entry);
}

void MetaCacheStore::disown(const QString& base, const QString& path)
{
    const auto it = m_entries.find(base);
    if (it == m_entries.end())
    {
        return;
    }
    const QByteArray utf8_path = path.toUtf8();
    if (findCold(*it, toView(utf8_path)))
    {
        it->m_active[path] = nullptr;
    }
    else
    {
        it->m_active.remove(path);
    }
}

bool MetaCacheStore::clearBase(const QString& base, QString& root)
{
    const auto it = m_entries.find(base);
    if (it == m_entries.end())
    {
        return false;
    }
    it->m_cold.clear();
    it->m_active.clear();
    root = it->m_base_path;
    return true;
}

void MetaCacheStore::clearLoadedData()
{
    m_arena.clear();
    m_arena.shrink_to_fit();
    for (auto it = m_entries.begin(); it != m_entries.end(); ++it)
    {
        it->m_cold.clear();
        it->m_cold.shrink_to_fit();
        it->m_active.clear();
    }
}

std::vector<MetaCacheStore::BaseBinding> MetaCacheStore::buildBaseLookup()
{
    std::vector<BaseBinding> bases;
    bases.reserve(static_cast<size_t>(m_entries.size()));
    for (auto it = m_entries.begin(); it != m_entries.end(); ++it)
    {
        const QByteArray utf8 = it.key().toUtf8();
        bases.push_back(
            {std::string(utf8.constData(), static_cast<size_t>(utf8.size())),
             it.key(), &it.value()});
    }
    return bases;
}

bool MetaCacheStore::tryAppendCold(EntryMap& group, const ParsedEntry& parsed)
{
    constexpr size_t k_max_u16 = (std::numeric_limits<uint16_t>::max)();
    constexpr size_t k_max_u32 = (std::numeric_limits<uint32_t>::max)();

    std::array<uint8_t, 16> md5_bytes{};
    if (!parsed.m_md5sum.empty() && !parseHexMd5(parsed.m_md5sum, md5_bytes))
    {
        return false;
    }
    if (parsed.m_path.size() > k_max_u16 || parsed.m_etag.size() > k_max_u16 ||
        parsed.m_remote_changed.size() > k_max_u16)
    {
        return false;
    }
    const size_t needed = parsed.m_path.size() + parsed.m_etag.size() +
                          parsed.m_remote_changed.size();
    if (m_arena.size() > k_max_u32 - needed)
    {
        return false;
    }

    ColdEntry cold;
    cold.m_local_changed = parsed.m_local_changed;
    cold.m_local_validated = parsed.m_local_validated;
    if (parsed.m_eternal)
    {
        cold.m_flags |= ColdEntry::Eternal;
    }
    else
    {
        cold.m_current_age = parsed.m_current_age;
        cold.m_max_age = parsed.m_max_age;
    }
    if (!parsed.m_md5sum.empty())
    {
        cold.m_md5 = md5_bytes;
        cold.m_flags |= ColdEntry::HasMd5;
    }
    cold.m_path_off = appendToArena(m_arena, parsed.m_path);
    cold.m_path_len = static_cast<uint16_t>(parsed.m_path.size());
    cold.m_etag_off = appendToArena(m_arena, parsed.m_etag);
    cold.m_etag_len = static_cast<uint16_t>(parsed.m_etag.size());
    cold.m_remote_changed_off = appendToArena(m_arena, parsed.m_remote_changed);
    cold.m_remote_changed_len =
        static_cast<uint16_t>(parsed.m_remote_changed.size());
    group.m_cold.push_back(cold);
    return true;
}

void MetaCacheStore::ingestEntry(const std::vector<BaseBinding>& bases,
                                 const ParsedEntry& parsed)
{
    const BaseBinding* binding = nullptr;
    for (const BaseBinding& candidate : bases)
    {
        if (candidate.m_utf8 == parsed.m_base)
        {
            binding = &candidate;
            break;
        }
    }
    if (!binding)
    {
        return;
    }

    const QString qpath = QString::fromUtf8(
        parsed.m_path.data(), static_cast<qsizetype>(parsed.m_path.size()));
    if (!FS::isSafeRelativePath(qpath))
    {
        qCWarning(lcNet) << "Ignoring unsafe cached path in metacache index:"
                         << qpath;
        return;
    }

    if (tryAppendCold(*binding->m_map, parsed))
    {
        if (!binding->m_map->m_active.isEmpty())
        {
            binding->m_map->m_active.remove(qpath);
        }
        return;
    }

    auto entry = std::make_shared<MetaEntry>(MetaEntry::PrivateTag{});
    entry->m_base_id = binding->m_key;
    entry->m_base_path = binding->m_map->m_base_path;
    entry->m_relative_path = qpath;
    entry->m_md5sum = QByteArray(
        parsed.m_md5sum.data(), static_cast<qsizetype>(parsed.m_md5sum.size()));
    entry->m_etag = QByteArray(parsed.m_etag.data(),
                               static_cast<qsizetype>(parsed.m_etag.size()));
    entry->m_remote_changed_timestamp =
        QByteArray(parsed.m_remote_changed.data(),
                   static_cast<qsizetype>(parsed.m_remote_changed.size()));
    entry->m_local_changed_timestamp = parsed.m_local_changed;
    entry->m_local_validated_timestamp = parsed.m_local_validated;
    entry->m_is_eternal = parsed.m_eternal;
    if (!entry->m_is_eternal)
    {
        entry->m_current_age = parsed.m_current_age;
        entry->m_max_age = parsed.m_max_age;
    }
    entry->m_stale = false;
    binding->m_map->m_active[qpath] = std::move(entry);
}

bool MetaCacheStore::parseEntriesArray(JsonScanner& scanner,
                                       const std::vector<BaseBinding>& bases)
{
    if (scanner.peekNonWs() != '[')
    {
        return scanner.skipValue();
    }
    scanner.consume('[');
    if (scanner.consume(']'))
    {
        return true;
    }

    std::string field_key;
    ParsedEntry parsed;
    while (true)
    {
        if (scanner.peekNonWs() == '{')
        {
            if (!scanner.parseEntryObject(parsed, field_key))
            {
                return false;
            }
            ingestEntry(bases, parsed);
        }
        else if (!scanner.skipValue())
        {
            return false;
        }

        if (scanner.consume(']'))
        {
            return true;
        }
        if (!scanner.consume(','))
        {
            return false;
        }
    }
}

bool MetaCacheStore::parseRootObject(JsonScanner& scanner,
                                     const std::vector<BaseBinding>& bases,
                                     std::string& version, bool& sawversion)
{
    if (!scanner.consume('{'))
    {
        return false;
    }
    if (scanner.consume('}'))
    {
        return true;
    }

    std::string top_key;
    while (true)
    {
        if (!scanner.parseString(top_key) || !scanner.consume(':'))
        {
            return false;
        }
        if (top_key == "version")
        {
            sawversion = scanner.peekNonWs() == '"';
            if (!scanner.parseStringOrSkip(version))
            {
                return false;
            }
        }
        else if (top_key == "entries")
        {
            if (!parseEntriesArray(scanner, bases))
            {
                return false;
            }
        }
        else if (!scanner.skipValue())
        {
            return false;
        }

        if (scanner.consume('}'))
        {
            return true;
        }
        if (!scanner.consume(','))
        {
            return false;
        }
    }
}

void MetaCacheStore::sortAndDeduplicateCold()
{
    std::vector<std::pair<size_t, std::string_view>> order;
    for (auto it = m_entries.begin(); it != m_entries.end(); ++it)
    {
        auto& cold = it->m_cold;
        if (cold.size() <= 1)
        {
            cold.shrink_to_fit();
            continue;
        }
        order.clear();
        order.reserve(cold.size());
        for (size_t i = 0; i < cold.size(); ++i)
        {
            order.emplace_back(
                i, arenaSlice(cold[i].m_path_off, cold[i].m_path_len));
        }
        std::stable_sort(order.begin(), order.end(), ColdPathLess{});

        std::vector<ColdEntry> sorted;
        sorted.reserve(cold.size());
        for (size_t i = 0; i < order.size(); ++i)
        {
            if (i + 1 < order.size() && order[i].second == order[i + 1].second)
            {
                continue;
            }
            sorted.push_back(cold[order[i].first]);
        }
        sorted.shrink_to_fit();
        cold.swap(sorted);
    }
    m_arena.shrink_to_fit();
}

MetaCacheStore::LoadStatus MetaCacheStore::load(const QByteArray& raw)
{
    clearLoadedData();
    m_arena.reserve(static_cast<size_t>(raw.size()) / 3);

    const auto base_lookup = buildBaseLookup();
    JsonScanner scanner(toView(raw));
    std::string version;
    bool saw_version = false;
    bool parse_ok = false;

    if (parseRootObject(scanner, base_lookup, version, saw_version))
    {
        scanner.skipWs();
        parse_ok = scanner.eof();
    }

    if (!parse_ok)
    {
        clearLoadedData();
        return LoadStatus::Damaged;
    }
    if (!saw_version || version != "1")
    {
        clearLoadedData();
        return LoadStatus::UnsupportedVersion;
    }

    sortAndDeduplicateCold();
    return LoadStatus::Ok;
}

void MetaCacheStore::writeGroupEntries(
    QByteArray& out, bool& first, const QString& base, const EntryMap& group,
    std::vector<std::string>& activepaths) const
{
    const QByteArray base_utf8 = base.toUtf8();
    const std::string_view base_view = toView(base_utf8);

    activepaths.clear();
    if (!group.m_active.isEmpty() && !group.m_cold.empty())
    {
        activepaths.reserve(static_cast<size_t>(group.m_active.size()));
        for (auto act_it = group.m_active.cbegin();
             act_it != group.m_active.cend(); ++act_it)
        {
            const QByteArray utf8 = act_it.key().toUtf8();
            activepaths.emplace_back(utf8.constData(),
                                     static_cast<size_t>(utf8.size()));
        }
        std::sort(activepaths.begin(), activepaths.end());
    }

    char md5_buf[32];
    for (const ColdEntry& cold : group.m_cold)
    {
        const std::string_view path_view =
            arenaSlice(cold.m_path_off, cold.m_path_len);
        if (!activepaths.empty() && containsSorted(activepaths, path_view))
        {
            continue;
        }
        std::string_view md5_view;
        if ((cold.m_flags & ColdEntry::HasMd5) != 0)
        {
            formatHexMd5(cold.m_md5, md5_buf);
            md5_view = std::string_view(md5_buf, 32);
        }
        writeJsonEntry(
            out, first, base_view, path_view, md5_view,
            arenaSlice(cold.m_etag_off, cold.m_etag_len), cold.m_local_changed,
            cold.m_local_validated,
            arenaSlice(cold.m_remote_changed_off, cold.m_remote_changed_len),
            (cold.m_flags & ColdEntry::Eternal) != 0, cold.m_current_age,
            cold.m_max_age);
    }

    for (auto act_it = group.m_active.cbegin(); act_it != group.m_active.cend();
         ++act_it)
    {
        const MetaEntryPtr& entry = act_it.value();
        if (!entry || entry->m_stale)
        {
            continue;
        }
        const QByteArray path_utf8 = entry->m_relative_path.toUtf8();
        writeJsonEntry(
            out, first, base_view, toView(path_utf8), toView(entry->m_md5sum),
            toView(entry->m_etag), entry->m_local_changed_timestamp,
            entry->m_local_validated_timestamp,
            toView(entry->m_remote_changed_timestamp), entry->m_is_eternal,
            entry->m_current_age, entry->m_max_age);
    }
}

QByteArray MetaCacheStore::serialize(qsizetype& basecount,
                                     size_t& entrycount) const
{
    basecount = m_entries.size();
    entrycount = 0;
    for (const auto& group : m_entries)
    {
        entrycount +=
            group.m_cold.size() + static_cast<size_t>(group.m_active.size());
    }

    QByteArray out;
    out.reserve(
        static_cast<qsizetype>(m_arena.size() + entrycount * 200 + 64));
    out.append("{\"entries\":[\n", 13);

    bool first = true;
    std::vector<std::string> active_paths;
    for (auto base_it = m_entries.cbegin(); base_it != m_entries.cend();
         ++base_it)
    {
        writeGroupEntries(out, first, base_it.key(), base_it.value(),
                          active_paths);
    }

    out.append("\n],\"version\":\"1\"}\n", 18);
    return out;
}
