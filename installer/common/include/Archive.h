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

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

#include "Types.h"

namespace Installer
{

inline constexpr uint32_t k_entry_flag_none = 0u;
inline constexpr uint32_t k_entry_flag_uninstaller = 1u << 0;

struct ArchiveEntry
{
    std::wstring m_rel_path;
    uint32_t m_flags = k_entry_flag_none;
    uint64_t m_size = 0;
    uint32_t m_crc32 = 0;
};

struct ArchiveMetadata
{
    uint64_t m_data_offset = 0;
    uint64_t m_compressed_size = 0;
    uint32_t m_compressed_crc32 = 0;
    uint64_t m_total_uncompressed = 0;
    std::vector<ArchiveEntry> m_entries;
};

struct PackRequest
{
    std::wstring m_stub_exe;
    std::wstring m_uninstaller_exe;
    std::wstring m_input_dir;
    std::wstring m_output_exe;
};

struct PackStats
{
    uint32_t m_file_count = 0;
    uint64_t m_uncompressed_bytes = 0;
    uint64_t m_compressed_bytes = 0;
    uint64_t m_output_bytes = 0;
};

struct ExtractProgress
{
    std::wstring_view m_current_file;
    uint32_t m_file_index = 0;
    uint32_t m_file_count = 0;
    uint64_t m_bytes_done = 0;
    uint64_t m_bytes_total = 0;
};

using ExtractProgressFn = bool (*)(void* ctx, const ExtractProgress& progress);

struct ExtractBackupEntry
{
    std::wstring m_dest_path;
    std::wstring m_backup_path;
    bool m_had_existing = false;
};

struct ExtractRequest
{
    std::wstring m_archive_path;
    std::wstring m_dest_dir;
    bool m_skip_uninstaller = false;
    bool m_defer_backup_cleanup = false;
    ExtractProgressFn m_on_progress = nullptr;
    void* m_progress_ctx = nullptr;
};

struct ExtractResult
{
    std::vector<ArchiveEntry> m_written_entries;
    std::vector<ExtractBackupEntry> m_committed_files;
    uint64_t m_bytes_written = 0;
};

[[nodiscard]] Result<ArchiveMetadata> readArchiveMetadata(
    std::wstring_view path);
[[nodiscard]] Result<PackStats> packArchive(const PackRequest& req);
[[nodiscard]] Result<ExtractResult> extractArchive(const ExtractRequest& req);
void cleanupExtractBackups(const std::vector<ExtractBackupEntry>& committed);
void rollbackExtractFiles(const std::vector<ExtractBackupEntry>& committed,
                          std::wstring_view destdir);

}  // namespace Installer
