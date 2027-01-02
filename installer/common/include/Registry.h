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
#include <optional>
#include <string>
#include <string_view>

#include <pmc/WinHandle.h>

#include "Manifest.h"
#include "Types.h"

namespace Installer
{

struct RegistrationInfo
{
    InstallScope m_scope = InstallScope::User;
    std::wstring m_install_dir;
    uint64_t m_total_bytes = 0;
    bool m_register_uninstaller = true;
};

[[nodiscard]] Result<std::wstring> getKnownFolderPath(const GUID& folderid,
                                                      bool create = false,
                                                      HANDLE token = nullptr);
[[nodiscard]] Result<pmc::UniqueHandle> openDesktopShellToken(DWORD access);

[[nodiscard]] Result<std::wstring> getDefaultInstallDir(InstallScope scope);
[[nodiscard]] Result<std::wstring> getUserDataDir();
[[nodiscard]] std::optional<std::wstring> getDesktopShellUserDataDir();
[[nodiscard]] Result<std::wstring> getStartMenuShortcutPath(InstallScope scope);
[[nodiscard]] Result<std::wstring> getDesktopShortcutPath(InstallScope scope);

[[nodiscard]] std::optional<std::wstring> findExistingInstall(
    InstallScope scope);

[[nodiscard]] Result<void> registerInstallation(const RegistrationInfo& info);
[[nodiscard]] Result<void> unregisterInstallation(InstallScope scope,
                                                  std::wstring_view installdir);

[[nodiscard]] Result<void> createShortcut(std::wstring_view linkpath,
                                          std::wstring_view targetexe,
                                          std::wstring_view workdir,
                                          std::wstring_view desc);
[[nodiscard]] Result<std::wstring> readShortcutTarget(
    std::wstring_view linkpath);
[[nodiscard]] bool isManagedShortcutPath(std::wstring_view linkpath);

}  // namespace Installer
