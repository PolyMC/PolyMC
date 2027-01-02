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

#include <windows.h>

#include <stdint.h>

#include <span>
#include <string>
#include <string_view>
#include <vector>

#include <pmc/WinFileSystem.h>
#include <pmc/WinHandle.h>

#include "Types.h"

namespace Installer
{

using pmc::UniqueFind;
using pmc::UniqueHandle;
using pmc::UniqueHKey;
using pmc::UniqueModule;
using pmc::fs::compareIgnoreCase;
using pmc::fs::endsWithIgnoreCase;
using pmc::fs::equalsIgnoreCase;

constexpr int k_io_retry_count = 12;
constexpr DWORD k_io_retry_delay_ms = 50;

void hardenDllSearchOrder() noexcept;
void writeConsoleLine(DWORD std_handle, std::wstring_view text) noexcept;

[[nodiscard]] Result<std::wstring> utf8ToWide(std::string_view text);
[[nodiscard]] Result<std::string> wideToUtf8(std::wstring_view text);
[[nodiscard]] std::wstring formatWin32Error(DWORD code);
[[nodiscard]] std::wstring formatByteSize(uint64_t bytes);
[[nodiscard]] std::wstring_view trimAsciiWhitespace(
    std::wstring_view text) noexcept;

struct PathLessIgnoreCase
{
    using is_transparent = void;

    [[nodiscard]] bool operator()(std::wstring_view lhs,
                                  std::wstring_view rhs) const noexcept
    {
        return compareIgnoreCase(lhs, rhs) < 0;
    }
};

[[nodiscard]] std::wstring normalizePath(std::wstring_view path);
[[nodiscard]] std::wstring joinPath(std::wstring_view base,
                                    std::wstring_view rel);
[[nodiscard]] std::wstring_view fileNamePart(std::wstring_view path) noexcept;
[[nodiscard]] std::wstring toForwardSlashes(std::wstring_view path);
[[nodiscard]] bool isPathInside(std::wstring_view child,
                                std::wstring_view root);
[[nodiscard]] bool isAbsoluteDrivePath(std::wstring_view path) noexcept;
[[nodiscard]] bool isUncPath(std::wstring_view path) noexcept;

[[nodiscard]] bool fileExists(std::wstring_view path) noexcept;
[[nodiscard]] bool directoryExists(std::wstring_view path) noexcept;
[[nodiscard]] bool hasReparsePointInChain(std::wstring_view path,
                                          std::wstring_view stoproot = {});
[[nodiscard]] std::wstring findNearestExistingDirectory(std::wstring_view path);

[[nodiscard]] std::wstring generateUniqueId();
[[nodiscard]] std::wstring getSystemDirectoryPath();
[[nodiscard]] Result<void> ensureDirectoryRecursive(std::wstring_view dir);
[[nodiscard]] Result<void> ensureDirectorySafe(std::wstring_view dir,
                                               std::wstring_view root);
[[nodiscard]] Result<UniqueHandle> createUniqueTempFile(
    std::wstring_view dir, std::wstring_view prefix, std::wstring& outpath,
    std::wstring_view canonroot = {});

[[nodiscard]] Result<std::wstring> getCurrentExecutablePath();
[[nodiscard]] bool isProcessElevated() noexcept;
[[nodiscard]] std::wstring quoteCommandArg(std::wstring_view arg);
[[nodiscard]] Result<std::vector<std::wstring>> splitCommandLineArgv(
    std::wstring_view cmdline);

[[nodiscard]] Result<void> deleteFileWithRetry(std::wstring_view path);
void removeEmptyDirectoriesUpTo(std::wstring_view dir, std::wstring_view stop);

[[nodiscard]] Result<void> writeExact(HANDLE file,
                                      std::span<const uint8_t> data);
[[nodiscard]] Result<void> readExact(HANDLE file, std::span<uint8_t> data);
[[nodiscard]] Result<void> seekFile(HANDLE file, uint64_t offset);
[[nodiscard]] Result<uint64_t> getFileSize(HANDLE file);

}  // namespace Installer
