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

#include "Manifest.h"

#include <algorithm>
#include <array>
#include <charconv>
#include <cinttypes>
#include <cstdio>
#include <set>
#include <span>

#include <pmc/Path.h>
#include <pmc/WinFileSystem.h>

#include "Config.h"
#include "WinUtil.h"

namespace Installer
{

namespace
{

constexpr uint32_t k_manifest_format_version = 1;

[[nodiscard]] bool manifestFilePtrLess(const ManifestFile* lhs,
                                       const ManifestFile* rhs) noexcept
{
    return compareIgnoreCase(lhs->m_rel_path, rhs->m_rel_path) < 0;
}

[[nodiscard]] bool parseUint64(std::string_view text, uint64_t& out) noexcept
{
    if (text.empty())
    {
        return false;
    }
    const char* begin = text.data();
    const char* end = text.data() + text.size();
    const auto res = std::from_chars(begin, end, out, 10);
    return res.ec == std::errc{} && res.ptr == end;
}

[[nodiscard]] bool parseHexUint32(std::string_view text, uint32_t& out) noexcept
{
    if (text.empty() || text.size() > 8)
    {
        return false;
    }
    const char* begin = text.data();
    const char* end = text.data() + text.size();
    const auto res = std::from_chars(begin, end, out, 16);
    return res.ec == std::errc{} && res.ptr == end;
}

[[nodiscard]] Result<ManifestFile> parseFileLine(std::string_view value)
{
    const size_t first_colon = value.find(':');
    if (first_colon == std::string_view::npos)
    {
        return Unexpected(std::wstring(L"Malformed manifest file entry."));
    }
    const size_t second_colon = value.find(':', first_colon + 1);
    if (second_colon == std::string_view::npos)
    {
        return Unexpected(std::wstring(L"Malformed manifest file entry."));
    }

    const std::string_view size_str = value.substr(0, first_colon);
    const std::string_view crc_str =
        value.substr(first_colon + 1, second_colon - first_colon - 1);
    const std::string_view path_utf8 = value.substr(second_colon + 1);

    ManifestFile entry;
    if (!parseUint64(size_str, entry.m_size) ||
        !parseHexUint32(crc_str, entry.m_crc32))
    {
        return Unexpected(
            std::wstring(L"Invalid numeric metadata in manifest file entry."));
    }

    PTRY_VAR(std::wstring rel_path, utf8ToWide(path_utf8));
    rel_path = toForwardSlashes(rel_path);
    if (!pmc::isStrictRelativePath<wchar_t>(rel_path))
    {
        return Unexpected(L"Unsafe path rejected in manifest: '" + rel_path +
                          L"'.");
    }
    entry.m_rel_path = std::move(rel_path);
    return entry;
}

[[nodiscard]] Result<std::vector<uint8_t>> readFileBytes(std::wstring_view path)
{
    const std::wstring wide = normalizePath(path);
    if (wide.empty() || hasReparsePointInChain(wide))
    {
        return Unexpected(L"Refusing to read through reparse point: '" + wide +
                          L"'.");
    }
    const std::wstring ext = pmc::fs::toExtendedPath(wide);
    UniqueHandle file(CreateFileW(
        ext.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING,
        FILE_ATTRIBUTE_NORMAL | FILE_FLAG_OPEN_REPARSE_POINT, nullptr));
    if (!file)
    {
        return Unexpected(L"Failed to open '" + wide + L"': " +
                          formatWin32Error(GetLastError()));
    }

    FILE_ATTRIBUTE_TAG_INFO tag_info{};
    if (GetFileInformationByHandleEx(file.get(), FileAttributeTagInfo,
                                     &tag_info, sizeof(tag_info)) &&
        (tag_info.FileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) != 0)
    {
        if (IsReparseTagNameSurrogate(tag_info.ReparseTag))
        {
            return Unexpected(L"Refusing to read symbolic link: '" + wide +
                              L"'.");
        }
        // Non-surrogate reparse point (e.g. WOF compression or OneDrive):
        // reopen normally so filter drivers present the file contents.
        file.reset(CreateFileW(ext.c_str(), GENERIC_READ, FILE_SHARE_READ,
                               nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL,
                               nullptr));
        if (!file)
        {
            return Unexpected(L"Failed to open '" + wide + L"': " +
                              formatWin32Error(GetLastError()));
        }
    }

    PTRY_VAR(const uint64_t size, getFileSize(file.get()));
    if (size > 128ull * 1024ull * 1024ull)
    {
        return Unexpected(L"File '" + wide + L"' exceeds maximum read limit.");
    }

    std::vector<uint8_t> data(static_cast<uint32_t>(size));
    if (!data.empty())
    {
        PTRY(readExact(file.get(), data));
    }
    return data;
}

[[nodiscard]] Result<void> writeFileAtomic(std::wstring_view path,
                                           std::span<const uint8_t> data)
{
    const std::wstring norm_path = normalizePath(path);
    if (hasReparsePointInChain(norm_path))
    {
        return Unexpected(L"Refusing to overwrite through reparse point: '" +
                          norm_path + L"'.");
    }

    const std::wstring parent = pmc::fs::parentDirectory(norm_path);
    if (!parent.empty())
    {
        PTRY(ensureDirectoryRecursive(parent));
    }

    const std::wstring canon_parent =
        parent.empty()
            ? std::wstring{}
            : normalizePath(pmc::fs::resolveCanonicalExistingPrefix(parent));
    std::wstring temp_path;
    PTRY_VAR(UniqueHandle file,
             createUniqueTempFile(parent, fileNamePart(norm_path), temp_path,
                                  canon_parent));
    const std::wstring ext_temp = pmc::fs::toExtendedPath(temp_path);
    const std::wstring ext_dest = pmc::fs::toExtendedPath(norm_path);

    std::wstring err;
    do
    {
        if (!data.empty())
        {
            auto write_res = writeExact(file.get(), data);
            if (!write_res)
            {
                err = write_res.error();
                break;
            }
        }
        if (!FlushFileBuffers(file.get()))
        {
            err = L"Failed to flush temporary file '" + temp_path + L"': " +
                  formatWin32Error(GetLastError());
            break;
        }
        file.reset();

        DWORD last_err = ERROR_SUCCESS;
        if (!pmc::fs::movePath(
                ext_temp, ext_dest,
                MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH,
                k_io_retry_count, k_io_retry_delay_ms, &last_err))
        {
            err = L"Failed to write '" + norm_path + L"': " +
                  formatWin32Error(last_err);
            break;
        }
        return {};
    } while (false);

    file.reset();
    DeleteFileW(ext_temp.c_str());
    return Unexpected(std::move(err));
}

[[nodiscard]] bool hasManifestLineBreak(std::wstring_view val) noexcept
{
    return val.find_first_of(std::wstring_view(L"\r\n\0", 3)) !=
           std::wstring_view::npos;
}

}  // namespace

Result<std::string> serializeManifest(const InstallManifest& manifest)
{
    if (hasManifestLineBreak(manifest.m_version))
    {
        return Unexpected(
            std::wstring(L"Cannot serialize invalid manifest version."));
    }
    std::string out;
    out.reserve(4096);
    PTRY_VAR(const std::string app_utf8, wideToUtf8(InstallerConfig::k_app_name));
    PTRY_VAR(const std::string ver_utf8, wideToUtf8(manifest.m_version));
    out += "# ";
    out += app_utf8;
    out += " Install Manifest\nformat=";
    out += std::to_string(k_manifest_format_version);
    out += "\napp=";
    out += app_utf8;
    out += "\nversion=";
    out += ver_utf8;
    out += "\nscope=";
    out += manifest.m_scope == InstallScope::Machine ? "machine\n" : "user\n";

    for (const std::wstring& shortcut : manifest.m_shortcuts)
    {
        if (shortcut.empty())
        {
            continue;
        }
        if (hasManifestLineBreak(shortcut))
        {
            return Unexpected(
                std::wstring(L"Cannot serialize invalid manifest shortcut."));
        }
        PTRY_VAR(const std::string link_utf8, wideToUtf8(shortcut));
        out += "shortcut=";
        out += link_utf8;
        out += '\n';
    }

    std::vector<const ManifestFile*> sorted;
    sorted.reserve(manifest.m_files.size());
    for (const ManifestFile& entry : manifest.m_files)
    {
        sorted.push_back(&entry);
    }
    std::sort(sorted.begin(), sorted.end(), manifestFilePtrLess);

    for (const ManifestFile* entry : sorted)
    {
        const std::wstring normalized = toForwardSlashes(entry->m_rel_path);
        if (!pmc::isStrictRelativePath<wchar_t>(normalized))
        {
            return Unexpected(L"Cannot serialize unsafe manifest path: '" +
                              normalized + L"'.");
        }
        PTRY_VAR(const std::string path_utf8, wideToUtf8(normalized));

        std::array<char, 64> prefix{};
        std::snprintf(prefix.data(), prefix.size(),
                      "file=%" PRIu64 ":%08" PRIx32 ":", entry->m_size,
                      entry->m_crc32);
        out += prefix.data();
        out += path_utf8;
        out += '\n';
    }
    return out;
}

Result<InstallManifest> parseManifest(std::string_view data)
{
    InstallManifest manifest;
    bool has_format = false;
    bool has_app = false;
    bool has_scope = false;

    size_t pos = 0;
    while (pos < data.size())
    {
        size_t end = data.find('\n', pos);
        if (end == std::string_view::npos)
        {
            end = data.size();
        }
        std::string_view line = data.substr(pos, end - pos);
        pos = end + 1;

        if (!line.empty() && line.back() == '\r')
        {
            line.remove_suffix(1);
        }
        if (line.empty() || line.front() == '#')
        {
            continue;
        }

        const size_t eq = line.find('=');
        if (eq == std::string_view::npos)
        {
            return Unexpected(std::wstring(L"Malformed line in manifest."));
        }
        const std::string_view key = line.substr(0, eq);
        const std::string_view value = line.substr(eq + 1);

        if (key == "format")
        {
            uint64_t fmt = 0;
            if (!parseUint64(value, fmt) || fmt != k_manifest_format_version)
            {
                return Unexpected(
                    std::wstring(L"Unsupported manifest format version."));
            }
            has_format = true;
        }
        else if (key == "app")
        {
            PTRY_VAR(const std::wstring app_name, utf8ToWide(value));
            if (!equalsIgnoreCase(app_name, InstallerConfig::k_app_name))
            {
                return Unexpected(L"Manifest belongs to a different "
                                  L"application: '" +
                                  app_name + L"'.");
            }
            has_app = true;
        }
        else if (key == "version")
        {
            PTRY_ASSIGN(manifest.m_version, utf8ToWide(value));
        }
        else if (key == "scope")
        {
            if (value == "machine")
            {
                manifest.m_scope = InstallScope::Machine;
                has_scope = true;
            }
            else if (value == "user")
            {
                manifest.m_scope = InstallScope::User;
                has_scope = true;
            }
            else
            {
                return Unexpected(
                    std::wstring(L"Invalid installation scope in manifest."));
            }
        }
        else if (key == "shortcut")
        {
            PTRY_VAR(std::wstring link, utf8ToWide(value));
            if (!link.empty())
            {
                manifest.m_shortcuts.push_back(normalizePath(link));
            }
        }
        else if (key == "file")
        {
            PTRY_VAR(ManifestFile entry, parseFileLine(value));
            manifest.m_files.push_back(std::move(entry));
        }
    }

    if (!has_format)
    {
        return Unexpected(std::wstring(L"Manifest is missing format header."));
    }
    if (!has_app)
    {
        return Unexpected(std::wstring(L"Manifest is missing app header."));
    }
    if (!has_scope)
    {
        return Unexpected(std::wstring(L"Manifest is missing scope header."));
    }
    return manifest;
}

Result<InstallManifest> readManifestFile(std::wstring_view dir)
{
    const std::wstring path = joinPath(dir, InstallerConfig::k_manifest_name);
    PTRY_VAR(const std::vector<uint8_t> bytes, readFileBytes(path));
    const std::string_view text(
        static_cast<const char*>(static_cast<const void*>(bytes.data())),
        bytes.size());
    return parseManifest(text);
}

Result<void> writeManifestFile(std::wstring_view dir,
                               const InstallManifest& manifest)
{
    PTRY_VAR(const std::string text, serializeManifest(manifest));
    const std::wstring path = joinPath(dir, InstallerConfig::k_manifest_name);
    const std::span<const uint8_t> bytes(
        static_cast<const uint8_t*>(static_cast<const void*>(text.data())),
        text.size());
    return writeFileAtomic(path, bytes);
}

std::vector<std::wstring> computeStaleFiles(const InstallManifest& prev,
                                            const InstallManifest& next)
{
    std::set<std::wstring, PathLessIgnoreCase> next_paths;
    for (const ManifestFile& entry : next.m_files)
    {
        next_paths.insert(toForwardSlashes(entry.m_rel_path));
    }

    std::vector<std::wstring> stale;
    for (const ManifestFile& entry : prev.m_files)
    {
        const std::wstring rel = toForwardSlashes(entry.m_rel_path);
        if (next_paths.find(rel) == next_paths.end())
        {
            stale.push_back(rel);
        }
    }
    return stale;
}

}  // namespace Installer
