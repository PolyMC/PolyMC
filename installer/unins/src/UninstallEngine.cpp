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

#include "UninstallEngine.h"

#include <shlobj.h>

#include <utility>
#include <vector>

#include <pmc/Path.h>
#include <pmc/WinFileSystem.h>

#include "Config.h"
#include "ProcessUtil.h"
#include "Registry.h"
#include "ResourceIds.h"
#include "UICommon.h"
#include "WinUtil.h"

namespace Installer
{

namespace
{

[[nodiscard]] bool isValidatedUserDataDir(std::wstring_view datadir)
{
    const std::wstring norm = normalizePath(datadir);
    if (norm.empty())
    {
        return false;
    }
    const bool is_drive = isAbsoluteDrivePath(norm);
    const bool is_unc = isUncPath(norm);
    if (!is_drive && !is_unc)
    {
        return false;
    }
    if (is_drive && isForbiddenInstallDir(norm))
    {
        return false;
    }
    if (hasReparsePointInChain(norm))
    {
        return false;
    }

    auto current_data = getUserDataDir();
    if (current_data &&
        equalsIgnoreCase(norm, normalizePath(current_data.value())))
    {
        return true;
    }

    if (isProcessElevated())
    {
        auto shell_token = openDesktopShellToken(
            TOKEN_QUERY | TOKEN_IMPERSONATE | TOKEN_DUPLICATE);
        if (shell_token)
        {
            auto shell_roaming = getKnownFolderPath(
                FOLDERID_RoamingAppData, false, shell_token.value().get());
            if (shell_roaming)
            {
                const std::wstring shell_data = joinPath(
                    shell_roaming.value(), InstallerConfig::k_app_name);
                if (equalsIgnoreCase(norm, normalizePath(shell_data)))
                {
                    return true;
                }
            }
        }
    }

    return false;
}

void moveFileNameLast(std::vector<std::wstring>& files,
                      std::wstring_view filename) noexcept
{
    size_t write = 0;
    for (size_t i = 0; i < files.size(); ++i)
    {
        if (!equalsIgnoreCase(files[i], filename))
        {
            if (write != i)
            {
                std::swap(files[write], files[i]);
            }
            ++write;
        }
    }
}

[[nodiscard]] bool shortcutTargetsInstalledExe(std::wstring_view linkpath,
                                               std::wstring_view gui_exe,
                                               std::wstring_view cli_exe)
{
    if (shortcutPointsToExe(linkpath, gui_exe))
    {
        return true;
    }
    return !equalsIgnoreCase(cli_exe, gui_exe) &&
           shortcutPointsToExe(linkpath, cli_exe);
}

[[nodiscard]] uint32_t removeTrackedShortcuts(
    std::vector<std::wstring>& shortcuts, InstallScope scope,
    std::wstring_view destdir)
{
    const std::wstring exe_path =
        joinPath(destdir, InstallerConfig::k_binary_name);
    const std::wstring cli_path =
        joinPath(destdir, InstallerConfig::k_cli_binary_name);

    if (auto sm_default = getStartMenuShortcutPath(scope);
        sm_default &&
        shortcutTargetsInstalledExe(sm_default.value(), exe_path, cli_path))
    {
        addUniquePath(shortcuts, sm_default.value());
    }
    if (auto desk_default = getDesktopShortcutPath(scope);
        desk_default &&
        shortcutTargetsInstalledExe(desk_default.value(), exe_path, cli_path))
    {
        addUniquePath(shortcuts, desk_default.value());
    }

    uint32_t removed = 0;
    for (const std::wstring& link : shortcuts)
    {
        if (isManagedShortcutPath(link) &&
            shortcutTargetsInstalledExe(link, exe_path, cli_path) &&
            deleteFileWithRetry(link))
        {
            ++removed;
            const std::wstring link_parent = pmc::fs::parentDirectory(link);
            if (!link_parent.empty())
            {
                SHChangeNotify(SHCNE_UPDATEDIR, SHCNF_PATHW,
                               link_parent.c_str(), nullptr);
            }
        }
    }
    return removed;
}

[[nodiscard]] Result<bool> removeUserDataDirectory(std::wstring_view reqdir)
{
    std::wstring data_dir;
    if (!reqdir.empty())
    {
        data_dir = normalizePath(reqdir);
        if (!isValidatedUserDataDir(data_dir))
        {
            return Unexpected(
                L"Refusing to remove unsafe user data directory: '" + data_dir +
                L"'.");
        }
    }
    else
    {
        PTRY_VAR(const std::wstring default_data, getUserDataDir());
        PTRY_VAR(const std::wstring roaming,
                 getKnownFolderPath(FOLDERID_RoamingAppData, false));
        if (isPathInside(default_data, roaming) &&
            !hasReparsePointInChain(default_data))
        {
            data_dir = default_data;
        }
    }

    if (data_dir.empty() || !directoryExists(data_dir))
    {
        return false;
    }
    DWORD err = ERROR_SUCCESS;
    if (!pmc::fs::deletePathNoFollow(pmc::fs::toExtendedPath(data_dir), &err))
    {
        return Unexpected(L"Failed to remove directory '" + data_dir + L"': " +
                          formatWin32Error(err));
    }
    return true;
}

}  // namespace

void waitForPidExit(DWORD pid, DWORD timeoutms) noexcept
{
    if (pid == 0)
    {
        return;
    }
    UniqueHandle proc(OpenProcess(SYNCHRONIZE, FALSE, pid));
    if (proc)
    {
        WaitForSingleObject(proc.get(), timeoutms);
    }
}

void finalizeDeferredUninstallCleanup(std::wstring_view installdir,
                                      std::wstring_view selfexe,
                                      std::wstring_view doneevent,
                                      DWORD parentpid)
{
    const std::wstring norm_dir = normalizePath(installdir);
    const std::wstring uninst_bin =
        joinPath(norm_dir, InstallerConfig::k_uninstaller_name);
    const std::wstring ext_dir = pmc::fs::toExtendedPath(norm_dir);

    // Same-volume NTFS rename lets us remove uninstall.exe and the empty
    // install directory BEFORE signaling Stage 1, eliminating the completion
    // race while Stage 1 is still waiting.
    std::wstring moved_bin;
    bool moved_out = false;
    if (!hasReparsePointInChain(uninst_bin, norm_dir) && fileExists(uninst_bin))
    {
        const std::wstring stage_dir = pmc::fs::parentDirectory(selfexe);
        if (!stage_dir.empty() && directoryExists(stage_dir) &&
            !pmc::fs::isReparsePointPath(stage_dir))
        {
            moved_bin =
                joinPath(stage_dir, L"orig-" + generateUniqueId() + L".exe");
            const std::wstring ext_uninst =
                pmc::fs::toExtendedPath(uninst_bin);
            const std::wstring ext_moved = pmc::fs::toExtendedPath(moved_bin);
            if (MoveFileExW(ext_uninst.c_str(), ext_moved.c_str(), 0))
            {
                moved_out = true;
                RemoveDirectoryW(ext_dir.c_str());
            }
        }
    }
    else if (!fileExists(uninst_bin))
    {
        moved_out = true;
        RemoveDirectoryW(ext_dir.c_str());
    }

    if (!doneevent.empty())
    {
        const std::wstring ev_name(doneevent);
        UniqueHandle ev(
            OpenEventW(EVENT_MODIFY_STATE, FALSE, ev_name.c_str()));
        if (ev)
        {
            SetEvent(ev.get());
        }
    }

    waitForPidExit(parentpid, 15000);
    if (moved_out)
    {
        if (!moved_bin.empty())
        {
            (void)deleteFileWithRetry(moved_bin);
        }
    }
    else if (!hasReparsePointInChain(uninst_bin, norm_dir))
    {
        if (!deleteFileWithRetry(uninst_bin) && isProcessElevated())
        {
            (void)MoveFileExW(pmc::fs::toExtendedPath(uninst_bin).c_str(),
                              nullptr, MOVEFILE_DELAY_UNTIL_REBOOT);
        }
    }
    RemoveDirectoryW(ext_dir.c_str());
}

Result<UninstallReport> performUninstall(const UninstallPlan& plan,
                                         const ProgressSink& sink)
{
    const std::wstring dest_dir = normalizePath(plan.m_install_dir);
    if (dest_dir.empty() || isForbiddenInstallDir(dest_dir))
    {
        return Unexpected(L"Refusing to uninstall from unsafe directory '" +
                          dest_dir + L"'.");
    }
    if (hasReparsePointInChain(dest_dir))
    {
        return Unexpected(L"Refusing to uninstall through symbolic link or "
                          L"junction: '" +
                          dest_dir + L"'.");
    }
    if (!directoryExists(dest_dir))
    {
        return Unexpected(L"Installation directory does not exist: '" +
                          dest_dir + L"'.");
    }

    const std::wstring check_msg =
        formatString(IDS_PROG_CHECK_RUNNING, {InstallerConfig::k_app_name});
    if (!reportProgress(sink, check_msg, 5))
    {
        return Unexpected(loadString(IDS_ERR_UNINSTALL_CANCELLED));
    }

    std::vector<RunningProcess> remaining = closeProcessesInDirectory(
        dest_dir, plan.m_force_close_running, 4000, plan.m_exclude_pid);
    if (plan.m_defer_uninstaller_binary && !remaining.empty())
    {
        // Ignore staging instances of uninstall.exe itself (e.g. unelevated
        // Stage 1 waiting on elevated Stage 3/4 during UAC handoff).
        std::vector<RunningProcess> filtered;
        for (RunningProcess& proc : remaining)
        {
            if (!equalsIgnoreCase(fileNamePart(proc.m_image_path),
                                  InstallerConfig::k_uninstaller_name))
            {
                filtered.push_back(std::move(proc));
            }
        }
        remaining = std::move(filtered);
    }
    if (!remaining.empty())
    {
        return Unexpected(formatString(
            IDS_ERR_STILL_RUNNING, {InstallerConfig::k_app_name, dest_dir}));
    }

    UninstallReport report;
    report.m_install_dir = dest_dir;

    std::vector<std::wstring> files_to_delete;
    std::vector<std::wstring> shortcuts_to_delete;
    InstallScope scope = plan.m_scope;

    auto manifest = readManifestFile(dest_dir);
    if (manifest)
    {
        scope = manifest.value().m_scope;
        for (const ManifestFile& mf : manifest.value().m_files)
        {
            files_to_delete.push_back(toForwardSlashes(mf.m_rel_path));
        }
        shortcuts_to_delete = manifest.value().m_shortcuts;
    }
    else
    {
        if (!fileExists(joinPath(dest_dir, InstallerConfig::k_binary_name)) &&
            !fileExists(joinPath(dest_dir, InstallerConfig::k_cli_binary_name)))
        {
            return Unexpected(
                L"No " + std::wstring(InstallerConfig::k_app_name) +
                L" install manifest or launcher binary was found in '" +
                dest_dir + L"'. Aborting to avoid deleting unrelated files.");
        }
        files_to_delete = collectLegacyFiles(dest_dir);
    }

    // Delete the main launcher binaries and uninstaller last so a transient
    // deletion failure on an earlier DLL/JAR never bricks uninstall retries.
    moveFileNameLast(files_to_delete, InstallerConfig::k_cli_binary_name);
    moveFileNameLast(files_to_delete, InstallerConfig::k_binary_name);
    moveFileNameLast(files_to_delete, InstallerConfig::k_uninstaller_name);

    const size_t total_files = files_to_delete.size();
    for (size_t i = 0; i < total_files; ++i)
    {
        const std::wstring& rel = files_to_delete[i];
        if (!pmc::isStrictRelativePath<wchar_t>(rel))
        {
            continue;
        }
        if (plan.m_defer_uninstaller_binary &&
            equalsIgnoreCase(rel, InstallerConfig::k_uninstaller_name))
        {
            continue;
        }

        const int pct =
            total_files > 0
                ? 10 + static_cast<int>(((i + 1) * 70u) / total_files)
                : 80;
        if (!reportProgress(sink, formatString(IDS_PROG_REMOVE_FILE, {rel}),
                            pct))
        {
            return Unexpected(loadString(IDS_ERR_UNINSTALL_CANCELLED));
        }

        const std::wstring full = joinPath(dest_dir, rel);
        if (!isPathInside(full, dest_dir) ||
            hasReparsePointInChain(full, dest_dir))
        {
            continue;
        }
        if (fileExists(full))
        {
            PTRY(deleteFileWithRetry(full));
            ++report.m_files_removed;
        }
        removeEmptyDirectoriesUpTo(pmc::fs::parentDirectory(full), dest_dir);
    }

    (void)reportProgress(sink, loadString(IDS_PROG_REMOVE_SHORTCUTS), 85);
    report.m_shortcuts_removed =
        removeTrackedShortcuts(shortcuts_to_delete, scope, dest_dir);
    if (plan.m_scope != scope)
    {
        std::vector<std::wstring> extra_shortcuts;
        report.m_shortcuts_removed +=
            removeTrackedShortcuts(extra_shortcuts, plan.m_scope, dest_dir);
    }

    (void)reportProgress(sink, loadString(IDS_PROG_REMOVE_REGISTRY), 90);
    PTRY(unregisterInstallation(scope, dest_dir));
    if (plan.m_scope != scope)
    {
        PTRY(unregisterInstallation(plan.m_scope, dest_dir));
    }

    if (plan.m_remove_user_data)
    {
        (void)reportProgress(sink, loadString(IDS_PROG_REMOVE_USER_DATA), 94);
        PTRY_ASSIGN(report.m_user_data_removed,
                    removeUserDataDirectory(plan.m_user_data_dir));
    }

    // Remove install-manifest.txt and uninstall.exe only after registry and
    // user-data removal succeed so any failure above remains cleanly retryable.
    const std::wstring manifest_path =
        joinPath(dest_dir, InstallerConfig::k_manifest_name);
    if (!hasReparsePointInChain(manifest_path, dest_dir) &&
        fileExists(manifest_path))
    {
        PTRY(deleteFileWithRetry(manifest_path));
    }

    if (!plan.m_defer_uninstaller_binary)
    {
        const std::wstring uninst_path =
            joinPath(dest_dir, InstallerConfig::k_uninstaller_name);
        if (!hasReparsePointInChain(uninst_path, dest_dir) &&
            fileExists(uninst_path))
        {
            PTRY(deleteFileWithRetry(uninst_path));
        }
    }

    if (!plan.m_defer_uninstaller_binary)
    {
        if (!RemoveDirectoryW(pmc::fs::toExtendedPath(dest_dir).c_str()))
        {
            report.m_remaining_user_entries = countTopLevelEntries(dest_dir);
        }
    }

    (void)reportProgress(sink, loadString(IDS_PROG_UNINSTALL_DONE), 100);
    return report;
}

}  // namespace Installer
