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

enum class InstallScope
{
    User,
    Machine,
};

struct ManifestFile
{
    std::wstring m_rel_path;
    uint64_t m_size = 0;
    uint32_t m_crc32 = 0;
};

struct InstallManifest
{
    std::wstring m_version;
    InstallScope m_scope = InstallScope::User;
    std::vector<std::wstring> m_shortcuts;
    std::vector<ManifestFile> m_files;
};

[[nodiscard]] Result<std::string> serializeManifest(
    const InstallManifest& manifest);
[[nodiscard]] Result<InstallManifest> parseManifest(std::string_view data);
[[nodiscard]] Result<InstallManifest> readManifestFile(std::wstring_view dir);
[[nodiscard]] Result<void> writeManifestFile(std::wstring_view dir,
                                             const InstallManifest& manifest);
[[nodiscard]] std::vector<std::wstring> computeStaleFiles(
    const InstallManifest& prev, const InstallManifest& next);

}  // namespace Installer
