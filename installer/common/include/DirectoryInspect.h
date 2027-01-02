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

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "Manifest.h"
#include "ProcessUtil.h"

namespace Installer
{

struct DirectoryInspection
{
    std::wstring m_normalized_dir;
    bool m_valid = true;
    bool m_forbidden = false;
    bool m_exists = false;
    bool m_writable = false;
    bool m_has_free_space = false;
    bool m_has_manifest = false;
    bool m_is_legacy_install = false;
    bool m_has_portable_marker = false;
    uint64_t m_free_bytes = 0;
    uint32_t m_tracked_file_count = 0;
    uint32_t m_untracked_count = 0;
    bool m_untracked_truncated = false;
    std::vector<std::wstring> m_untracked_samples;
    std::optional<InstallManifest> m_manifest;
    std::vector<RunningProcess> m_running_processes;
    std::wstring m_error_message;
};

struct OperationProgress
{
    std::wstring m_status;
    int m_percent = 0;
};

using OperationProgressFn = bool (*)(void* ctx,
                                     const OperationProgress& progress);

struct ProgressSink
{
    OperationProgressFn m_callback = nullptr;
    void* m_ctx = nullptr;
};

[[nodiscard]] bool isForbiddenInstallDir(std::wstring_view dir);
[[nodiscard]] bool hasExistingInstallFiles(std::wstring_view dir);
[[nodiscard]] Result<uint64_t> getFreeDiskSpace(std::wstring_view dir);
[[nodiscard]] bool isDirectoryWritable(std::wstring_view dir);

[[nodiscard]] DirectoryInspection inspectInstallDirectory(
    std::wstring_view dir, uint64_t requiredbytes = 0, DWORD excludepid = 0);

[[nodiscard]] bool reportProgress(const ProgressSink& sink,
                                  std::wstring_view status, int percent);

[[nodiscard]] std::vector<std::wstring> collectLegacyFiles(
    std::wstring_view root);

[[nodiscard]] uint32_t countTopLevelEntries(std::wstring_view dir);

void addUniquePath(std::vector<std::wstring>& list, std::wstring_view path);

[[nodiscard]] bool shortcutPointsToExe(std::wstring_view linkpath,
                                       std::wstring_view exe);

}  // namespace Installer
