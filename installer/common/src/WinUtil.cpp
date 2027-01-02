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

#include "WinUtil.h"

#include <objbase.h>
#include <shellapi.h>

#include <algorithm>
#include <array>
#include <climits>
#include <cstdio>
#include <stddef.h>

#include <pmc/BitCast.h>
#include <pmc/Path.h>
#include <pmc/WinFileSystem.h>

namespace Installer
{

namespace
{

using FnSetDefaultDllDirectories = BOOL(WINAPI*)(DWORD flags);

// Expands 8.3 short path segments via GetLongPathNameW without following
// symlinks or junctions (unlike GetFinalPathNameByHandleW).
[[nodiscard]] std::wstring expandShortExistingPrefix(std::wstring_view path)
{
    std::wstring probe(path);
    std::wstring tail;
    while (!probe.empty())
    {
        const std::wstring ext = pmc::fs::toExtendedPath(probe);
        if (GetFileAttributesW(ext.c_str()) != INVALID_FILE_ATTRIBUTES)
        {
            const DWORD needed = GetLongPathNameW(ext.c_str(), nullptr, 0);
            if (needed > 0)
            {
                std::wstring buf(needed, L'\0');
                const DWORD written =
                    GetLongPathNameW(ext.c_str(), buf.data(), needed);
                if (written > 0 && written < needed)
                {
                    buf.resize(written);
                    std::wstring expanded = pmc::fs::stripExtendedPrefix(buf);
                    while (expanded.size() > 3 && expanded.back() == L'\\')
                    {
                        expanded.pop_back();
                    }
                    return tail.empty() ? expanded : joinPath(expanded, tail);
                }
            }
            break;
        }

        const size_t sep = probe.find_last_of(L'\\');
        if (sep == std::wstring::npos ||
            (sep == 2 && probe.size() >= 3 && probe[1] == L':'))
        {
            break;
        }
        const std::wstring_view seg = std::wstring_view(probe).substr(sep + 1);
        tail = tail.empty() ? std::wstring(seg)
                            : std::wstring(seg) + L"\\" + tail;
        probe.resize(sep);
    }
    return std::wstring(path);
}

[[nodiscard]] Result<void> createDirectoryChain(
    const std::vector<std::wstring>& chain)
{
    for (auto it = chain.rbegin(); it != chain.rend(); ++it)
    {
        const std::wstring ext = pmc::fs::toExtendedPath(*it);
        const DWORD attrs = GetFileAttributesW(ext.c_str());
        if (attrs != INVALID_FILE_ATTRIBUTES)
        {
            if ((attrs & FILE_ATTRIBUTE_REPARSE_POINT) != 0 &&
                pmc::fs::isNameSurrogateReparsePoint(ext))
            {
                return Unexpected(L"Refusing to traverse reparse point: '" +
                                  *it + L"'.");
            }
            if ((attrs & FILE_ATTRIBUTE_DIRECTORY) != 0)
            {
                continue;
            }
        }

        if (!CreateDirectoryW(ext.c_str(), nullptr))
        {
            const DWORD err = GetLastError();
            if (err != ERROR_ALREADY_EXISTS || !directoryExists(*it))
            {
                return Unexpected(L"Failed to create directory '" + *it +
                                  L"': " + formatWin32Error(err));
            }
        }
        if (pmc::fs::isReparsePointPath(ext))
        {
            return Unexpected(L"Refusing to traverse reparse point: '" + *it +
                              L"'.");
        }
    }
    return {};
}

}  // namespace

void hardenDllSearchOrder() noexcept
{
    const HMODULE kernel32 = GetModuleHandleW(L"kernel32.dll");
    const auto set_dirs = pmc::loadProc<FnSetDefaultDllDirectories>(
        kernel32, "SetDefaultDllDirectories");
    if (set_dirs != nullptr)
    {
        (void)set_dirs(pmc::k_load_library_search_system32);
    }
    SetDllDirectoryW(L"");
}

Result<std::wstring> utf8ToWide(std::string_view text)
{
    if (text.empty())
    {
        return std::wstring{};
    }
    if (text.size() > static_cast<size_t>(INT_MAX))
    {
        return Unexpected(std::wstring(L"UTF-8 string is too large."));
    }

    const int src_len = static_cast<int>(text.size());
    const int needed = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS,
                                           text.data(), src_len, nullptr, 0);
    if (needed <= 0)
    {
        return Unexpected(L"Invalid UTF-8 sequence: " +
                          formatWin32Error(GetLastError()));
    }

    std::wstring out(static_cast<size_t>(needed), L'\0');
    if (MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, text.data(), src_len,
                            out.data(), needed) <= 0)
    {
        return Unexpected(L"Failed to convert UTF-8 text: " +
                          formatWin32Error(GetLastError()));
    }
    return out;
}

Result<std::string> wideToUtf8(std::wstring_view text)
{
    if (text.empty())
    {
        return std::string{};
    }
    if (text.size() > static_cast<size_t>(INT_MAX))
    {
        return Unexpected(std::wstring(L"Wide string is too large."));
    }

    const int src_len = static_cast<int>(text.size());
    const int needed = WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS,
                                           text.data(), src_len, nullptr, 0,
                                           nullptr, nullptr);
    if (needed <= 0)
    {
        return Unexpected(L"Invalid UTF-16 sequence: " +
                          formatWin32Error(GetLastError()));
    }

    std::string out(static_cast<size_t>(needed), '\0');
    if (WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, text.data(), src_len,
                            out.data(), needed, nullptr, nullptr) <= 0)
    {
        return Unexpected(L"Failed to convert UTF-16 text: " +
                          formatWin32Error(GetLastError()));
    }
    return out;
}

std::wstring formatWin32Error(DWORD code)
{
    wchar_t* msg_buf = nullptr;
    const DWORD flags = FORMAT_MESSAGE_ALLOCATE_BUFFER |
                        FORMAT_MESSAGE_FROM_SYSTEM |
                        FORMAT_MESSAGE_IGNORE_INSERTS;
    const DWORD len = FormatMessageW(
        flags, nullptr, code, MAKELANGID(LANG_NEUTRAL, SUBLANG_DEFAULT),
        static_cast<LPWSTR>(static_cast<void*>(&msg_buf)), 0, nullptr);

    if (len > 0 && msg_buf != nullptr)
    {
        std::wstring result(
            trimAsciiWhitespace(std::wstring_view(msg_buf, len)));
        LocalFree(msg_buf);
        return result;
    }
    return L"Windows error " + std::to_wstring(code);
}

std::wstring formatByteSize(uint64_t bytes)
{
    constexpr uint64_t k_kib = 1ull << 10;
    constexpr uint64_t k_mib = 1ull << 20;
    constexpr uint64_t k_gib = 1ull << 30;
    // Promote slightly before exact binary boundaries so rounding never
    // displays "1024 KB" or "1024.0 MB".
    constexpr uint64_t k_mib_promote = k_mib - (k_kib / 2u);
    constexpr uint64_t k_gib_promote = k_gib - (k_mib / 20u);

    if (bytes < k_kib)
    {
        return std::to_wstring(bytes) + L" B";
    }

    std::array<wchar_t, 64> buf{};
    if (bytes >= k_gib_promote)
    {
        std::swprintf(buf.data(), buf.size(), L"%.1f GB",
                      static_cast<double>(bytes) / static_cast<double>(k_gib));
    }
    else if (bytes >= k_mib_promote)
    {
        std::swprintf(buf.data(), buf.size(), L"%.1f MB",
                      static_cast<double>(bytes) / static_cast<double>(k_mib));
    }
    else
    {
        std::swprintf(buf.data(), buf.size(), L"%.0f KB",
                      static_cast<double>(bytes) / static_cast<double>(k_kib));
    }
    return std::wstring(buf.data());
}

std::wstring_view trimAsciiWhitespace(std::wstring_view text) noexcept
{
    const size_t first = text.find_first_not_of(L" \t\r\n");
    if (first == std::wstring_view::npos)
    {
        return {};
    }
    const size_t last = text.find_last_not_of(L" \t\r\n");
    return text.substr(first, last - first + 1);
}

bool isUncPath(std::wstring_view path) noexcept
{
    if (path.size() < 5 || !pmc::isPathSeparator(path[0]) ||
        !pmc::isPathSeparator(path[1]))
    {
        return false;
    }
    if (path[2] == L'?' || path[2] == L'.' || pmc::isPathSeparator(path[2]))
    {
        return false;
    }
    const size_t sep = path.find_first_of(L"\\/", 2);
    return sep != std::wstring_view::npos && sep + 1 < path.size() &&
           !pmc::isPathSeparator(path[sep + 1]);
}

bool isAbsoluteDrivePath(std::wstring_view path) noexcept
{
    if (path.size() < 3)
    {
        return false;
    }
    const wchar_t drive = path[0];
    const bool ascii_alpha =
        (drive >= L'A' && drive <= L'Z') || (drive >= L'a' && drive <= L'z');
    return ascii_alpha && path[1] == L':' && pmc::isPathSeparator(path[2]);
}

std::wstring normalizePath(std::wstring_view path)
{
    const std::wstring_view trimmed_view = trimAsciiWhitespace(path);
    if (trimmed_view.empty())
    {
        return {};
    }

    std::wstring trimmed(trimmed_view);
    std::replace(trimmed.begin(), trimmed.end(), L'/', L'\\');
    trimmed = pmc::fs::getFullPathName(trimmed);

    const size_t min_len =
        isAbsoluteDrivePath(trimmed) ? 3u : (isUncPath(trimmed) ? 2u : 1u);
    while (trimmed.size() > min_len && trimmed.back() == L'\\')
    {
        trimmed.pop_back();
    }
    if (isAbsoluteDrivePath(trimmed) &&
        trimmed.find(L'~') != std::wstring::npos)
    {
        trimmed = expandShortExistingPrefix(trimmed);
    }
    return trimmed;
}

std::wstring joinPath(std::wstring_view base, std::wstring_view rel)
{
    if (base.empty())
    {
        std::wstring out(rel);
        std::replace(out.begin(), out.end(), L'/', L'\\');
        return out;
    }
    if (rel.empty())
    {
        return std::wstring(base);
    }

    std::wstring out(base);
    while (!out.empty() && pmc::isPathSeparator(out.back()))
    {
        out.pop_back();
    }
    out.push_back(L'\\');

    std::wstring_view rest = rel;
    while (!rest.empty() && pmc::isPathSeparator(rest.front()))
    {
        rest.remove_prefix(1);
    }
    const size_t offset = out.size();
    out.append(rest);
    std::replace(out.begin() + static_cast<ptrdiff_t>(offset), out.end(), L'/',
                 L'\\');
    return out;
}

std::wstring_view fileNamePart(std::wstring_view path) noexcept
{
    const size_t sep = path.find_last_of(L"\\/");
    return sep != std::wstring_view::npos ? path.substr(sep + 1) : path;
}

std::wstring toForwardSlashes(std::wstring_view path)
{
    std::wstring out(path);
    std::replace(out.begin(), out.end(), L'\\', L'/');
    return out;
}

bool isPathInside(std::wstring_view child, std::wstring_view root)
{
    return pmc::fs::isPathInsideOrdinal(normalizePath(child),
                                        normalizePath(root));
}

bool fileExists(std::wstring_view path) noexcept
{
    const std::wstring ext = pmc::fs::toExtendedPath(path);
    const DWORD attrs = GetFileAttributesW(ext.c_str());
    return attrs != INVALID_FILE_ATTRIBUTES &&
           (attrs & FILE_ATTRIBUTE_DIRECTORY) == 0;
}

bool directoryExists(std::wstring_view path) noexcept
{
    const std::wstring ext = pmc::fs::toExtendedPath(path);
    const DWORD attrs = GetFileAttributesW(ext.c_str());
    return attrs != INVALID_FILE_ATTRIBUTES &&
           (attrs & FILE_ATTRIBUTE_DIRECTORY) != 0;
}

bool hasReparsePointInChain(std::wstring_view path, std::wstring_view stoproot)
{
    std::wstring current = normalizePath(path);
    const std::wstring norm_stop =
        stoproot.empty() ? std::wstring{} : normalizePath(stoproot);

    while (!current.empty())
    {
        if (pmc::fs::isReparsePointPath(current))
        {
            return true;
        }
        if (!norm_stop.empty() && equalsIgnoreCase(current, norm_stop))
        {
            break;
        }
        const std::wstring next = pmc::fs::parentDirectory(current);
        if (next.empty() || equalsIgnoreCase(next, current))
        {
            break;
        }
        current = next;
    }
    return false;
}

std::wstring findNearestExistingDirectory(std::wstring_view path)
{
    std::wstring probe = normalizePath(path);
    while (!probe.empty() && !directoryExists(probe))
    {
        const std::wstring next = pmc::fs::parentDirectory(probe);
        if (next.empty() || equalsIgnoreCase(next, probe))
        {
            break;
        }
        probe = next;
    }
    return probe;
}

std::wstring generateUniqueId()
{
    GUID guid{};
    (void)CoCreateGuid(&guid);
    const auto bytes = pmc::bitCast<std::array<uint8_t, 16>>(guid);
    constexpr wchar_t k_hex[] = L"0123456789abcdef";
    std::wstring out;
    out.reserve(32);
    for (uint8_t byte : bytes)
    {
        out.push_back(k_hex[(byte >> 4u) & 0x0Fu]);
        out.push_back(k_hex[byte & 0x0Fu]);
    }
    return out;
}

std::wstring getSystemDirectoryPath()
{
    std::array<wchar_t, MAX_PATH> sys_dir{};
    const UINT len =
        GetSystemDirectoryW(sys_dir.data(), static_cast<UINT>(sys_dir.size()));
    if (len == 0 || len >= sys_dir.size())
    {
        return {};
    }
    return normalizePath(std::wstring_view(sys_dir.data(), len));
}

Result<void> ensureDirectoryRecursive(std::wstring_view dir)
{
    const std::wstring norm = normalizePath(dir);
    if (norm.empty())
    {
        return Unexpected(std::wstring(L"Directory path is empty."));
    }
    if (hasReparsePointInChain(norm))
    {
        return Unexpected(L"Refusing to access directory through reparse "
                          L"point: '" +
                          norm + L"'.");
    }
    if (directoryExists(norm))
    {
        return {};
    }

    std::vector<std::wstring> missing;
    std::wstring current = norm;
    while (!current.empty() && !directoryExists(current))
    {
        missing.push_back(current);
        const std::wstring next = pmc::fs::parentDirectory(current);
        if (next.empty() || equalsIgnoreCase(next, current))
        {
            break;
        }
        current = next;
    }

    if (!current.empty() && hasReparsePointInChain(current))
    {
        return Unexpected(L"Refusing to create directory through reparse "
                          L"point: '" +
                          current + L"'.");
    }

    return createDirectoryChain(missing);
}

Result<void> ensureDirectorySafe(std::wstring_view dir, std::wstring_view root)
{
    const std::wstring norm_dir = normalizePath(dir);
    const std::wstring norm_root = normalizePath(root);
    if (norm_dir.empty() || norm_root.empty())
    {
        return Unexpected(std::wstring(L"Directory path is empty."));
    }
    if (!pmc::fs::isPathInsideOrdinal(norm_dir, norm_root, true))
    {
        return Unexpected(L"Target directory escapes installation root: '" +
                          norm_dir + L"'.");
    }
    if (hasReparsePointInChain(norm_dir, norm_root))
    {
        return Unexpected(L"Refusing to traverse symbolic link or junction: '" +
                          norm_dir + L"'.");
    }

    std::vector<std::wstring> chain;
    std::wstring current = norm_dir;
    while (!equalsIgnoreCase(current, norm_root))
    {
        chain.push_back(current);
        const std::wstring next = pmc::fs::parentDirectory(current);
        if (next.empty() || equalsIgnoreCase(next, current))
        {
            break;
        }
        current = next;
    }

    PTRY(createDirectoryChain(chain));

    const std::wstring canon_dir =
        normalizePath(pmc::fs::resolveExistingPath(norm_dir, false));
    const std::wstring canon_root =
        normalizePath(pmc::fs::resolveCanonicalExistingPrefix(norm_root));
    if (canon_dir.empty() || canon_root.empty() ||
        !pmc::fs::isPathInsideOrdinal(canon_dir, canon_root, true))
    {
        return Unexpected(L"Target directory resolves outside installation "
                          L"root: '" +
                          norm_dir + L"'.");
    }
    return {};
}

Result<UniqueHandle> createUniqueTempFile(std::wstring_view dir,
                                          std::wstring_view prefix,
                                          std::wstring& outpath,
                                          std::wstring_view canonroot)
{
    const std::wstring norm_dir = normalizePath(dir);
    if (norm_dir.empty() || pmc::fs::isReparsePointPath(norm_dir))
    {
        return Unexpected(L"Refusing to create temporary file in invalid or "
                          L"redirected folder: '" +
                          norm_dir + L"'.");
    }

    const std::wstring_view safe_prefix =
        prefix.size() > 64 ? prefix.substr(0, 64) : prefix;
    DWORD last_err = ERROR_ALREADY_EXISTS;
    for (int attempt = 0; attempt < 8; ++attempt)
    {
        const std::wstring name =
            std::wstring(safe_prefix) + L"." + generateUniqueId() + L".tmp";
        const std::wstring candidate = joinPath(norm_dir, name);
        const std::wstring ext = pmc::fs::toExtendedPath(candidate);
        UniqueHandle file(CreateFileW(
            ext.c_str(), GENERIC_READ | GENERIC_WRITE, 0, nullptr, CREATE_NEW,
            FILE_ATTRIBUTE_NORMAL | FILE_FLAG_OPEN_REPARSE_POINT, nullptr));
        if (!file)
        {
            last_err = GetLastError();
            if (last_err == ERROR_FILE_EXISTS ||
                last_err == ERROR_ALREADY_EXISTS)
            {
                continue;
            }
            return Unexpected(L"Failed to create temporary file '" + candidate +
                              L"': " + formatWin32Error(last_err));
        }

        if (!canonroot.empty())
        {
            const std::wstring final_path =
                normalizePath(pmc::fs::getFinalPathByHandle(file.get(), false));
            if (final_path.empty() || !isPathInside(final_path, canonroot))
            {
                file.reset();
                DeleteFileW(ext.c_str());
                return Unexpected(L"Refusing to write temporary file outside "
                                  L"target directory: '" +
                                  candidate + L"'.");
            }
        }

        outpath = candidate;
        return file;
    }
    return Unexpected(L"Failed to allocate unique temporary file in '" +
                      norm_dir + L"': " + formatWin32Error(last_err));
}

Result<std::wstring> getCurrentExecutablePath()
{
    std::wstring buf(MAX_PATH, L'\0');
    for (;;)
    {
        const DWORD written = GetModuleFileNameW(
            nullptr, buf.data(), static_cast<DWORD>(buf.size()));
        if (written == 0)
        {
            return Unexpected(L"Failed to query executable path: " +
                              formatWin32Error(GetLastError()));
        }
        if (written < buf.size() - 1)
        {
            buf.resize(written);
            return normalizePath(buf);
        }
        if (buf.size() >= 32768)
        {
            return Unexpected(std::wstring(L"Executable path is too long."));
        }
        buf.resize(buf.size() * 2);
    }
}

bool isProcessElevated() noexcept
{
    UniqueHandle token;
    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, token.put()))
    {
        return false;
    }

    TOKEN_ELEVATION elevation{};
    DWORD size = 0;
    if (!GetTokenInformation(token.get(), TokenElevation, &elevation,
                             sizeof(elevation), &size))
    {
        return false;
    }
    return elevation.TokenIsElevated != 0;
}

std::wstring quoteCommandArg(std::wstring_view arg)
{
    const bool needs_quotes =
        arg.empty() ||
        arg.find_first_of(L" \t\n\v\"") != std::wstring_view::npos;
    if (!needs_quotes)
    {
        return std::wstring(arg);
    }

    std::wstring out;
    out.push_back(L'"');
    size_t backslashes = 0;
    for (wchar_t ch : arg)
    {
        if (ch == L'\\')
        {
            ++backslashes;
        }
        else if (ch == L'"')
        {
            out.append(backslashes * 2 + 1, L'\\');
            out.push_back(L'"');
            backslashes = 0;
        }
        else
        {
            if (backslashes > 0)
            {
                out.append(backslashes, L'\\');
                backslashes = 0;
            }
            out.push_back(ch);
        }
    }
    if (backslashes > 0)
    {
        out.append(backslashes * 2, L'\\');
    }
    out.push_back(L'"');
    return out;
}

Result<std::vector<std::wstring>> splitCommandLineArgv(
    std::wstring_view cmdline)
{
    const std::wstring_view trimmed = trimAsciiWhitespace(cmdline);
    std::vector<std::wstring> args;
    if (trimmed.empty())
    {
        return args;
    }

    const std::wstring wide(trimmed);
    int argc = 0;
    LPWSTR* raw = CommandLineToArgvW(wide.c_str(), &argc);
    if (raw == nullptr)
    {
        return Unexpected(L"Failed to parse command line: " +
                          formatWin32Error(GetLastError()));
    }

    args.reserve(static_cast<size_t>(argc));
    for (int i = 0; i < argc; ++i)
    {
        args.emplace_back(raw[i]);
    }
    LocalFree(raw);
    return args;
}

Result<void> deleteFileWithRetry(std::wstring_view path)
{
    DWORD last_err = ERROR_SUCCESS;
    if (pmc::fs::deleteEntryNoFollow(pmc::fs::toExtendedPath(path),
                                     k_io_retry_count, k_io_retry_delay_ms,
                                     &last_err))
    {
        return {};
    }
    return Unexpected(L"Failed to delete '" + std::wstring(path) + L"': " +
                      formatWin32Error(last_err));
}

void removeEmptyDirectoriesUpTo(std::wstring_view dir, std::wstring_view stop)
{
    std::wstring current = normalizePath(dir);
    const std::wstring norm_stop = normalizePath(stop);
    const std::wstring canon_stop =
        normalizePath(pmc::fs::resolveCanonicalExistingPrefix(norm_stop));

    while (!current.empty())
    {
        if (!pmc::fs::isPathInsideOrdinal(current, norm_stop))
        {
            break;
        }
        if (hasReparsePointInChain(current, norm_stop))
        {
            break;
        }
        const std::wstring canon_cur =
            normalizePath(pmc::fs::resolveCanonicalExistingPrefix(current));
        if (canon_cur.empty() ||
            !pmc::fs::isPathInsideOrdinal(canon_cur, canon_stop))
        {
            break;
        }

        const std::wstring ext = pmc::fs::toExtendedPath(current);
        if (!RemoveDirectoryW(ext.c_str()))
        {
            break;
        }

        const std::wstring next = pmc::fs::parentDirectory(current);
        if (next.empty() || equalsIgnoreCase(next, current))
        {
            break;
        }
        current = next;
    }
}

Result<void> writeExact(HANDLE file, std::span<const uint8_t> data)
{
    size_t offset = 0;
    while (offset < data.size())
    {
        const size_t remaining = data.size() - offset;
        const DWORD chunk = remaining > 0x40000000u
                                ? 0x40000000u
                                : static_cast<DWORD>(remaining);
        DWORD written = 0;
        if (!WriteFile(file, data.data() + offset, chunk, &written, nullptr) ||
            written == 0)
        {
            return Unexpected(L"File write failed: " +
                              formatWin32Error(GetLastError()));
        }
        offset += written;
    }
    return {};
}

Result<void> readExact(HANDLE file, std::span<uint8_t> data)
{
    size_t offset = 0;
    while (offset < data.size())
    {
        const size_t remaining = data.size() - offset;
        const DWORD chunk = remaining > 0x40000000u
                                ? 0x40000000u
                                : static_cast<DWORD>(remaining);
        DWORD read_now = 0;
        if (!ReadFile(file, data.data() + offset, chunk, &read_now, nullptr))
        {
            return Unexpected(L"File read failed: " +
                              formatWin32Error(GetLastError()));
        }
        if (read_now == 0)
        {
            return Unexpected(std::wstring(L"Unexpected end of file."));
        }
        offset += read_now;
    }
    return {};
}

Result<void> seekFile(HANDLE file, uint64_t offset)
{
    LARGE_INTEGER pos{};
    pos.QuadPart = static_cast<LONGLONG>(offset);
    if (!SetFilePointerEx(file, pos, nullptr, FILE_BEGIN))
    {
        return Unexpected(L"File seek failed: " +
                          formatWin32Error(GetLastError()));
    }
    return {};
}

Result<uint64_t> getFileSize(HANDLE file)
{
    LARGE_INTEGER size{};
    if (!GetFileSizeEx(file, &size) || size.QuadPart < 0)
    {
        return Unexpected(L"Failed to query file size: " +
                          formatWin32Error(GetLastError()));
    }
    return static_cast<uint64_t>(size.QuadPart);
}

}  // namespace Installer
