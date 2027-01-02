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

#include "InstallEngine.h"

#include <objbase.h>
#include <oleauto.h>
#include <shlobj.h>
#include <shobjidl.h>
#include <exdisp.h>
#include <shldisp.h>
#include <wrl/client.h>

#include <array>
#include <set>
#include <string_view>

#include <pmc/WinFileSystem.h>
#include <pmc/WinHandle.h>

#include "Archive.h"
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

using FnCreateEnvironmentBlock = BOOL(WINAPI*)(LPVOID* env, HANDLE token,
                                               BOOL inherit);
using FnDestroyEnvironmentBlock = BOOL(WINAPI*)(LPVOID env);

struct UniqueVariant
{
    VARIANT m_var{};

    UniqueVariant() noexcept
    {
        VariantInit(&m_var);
    }
    ~UniqueVariant() noexcept
    {
        VariantClear(&m_var);
    }
    UniqueVariant(const UniqueVariant&) = delete;
    UniqueVariant& operator=(const UniqueVariant&) = delete;
};

struct ShortcutTargetSpec
{
    bool m_create = false;
    Result<std::wstring> (*m_path_fn)(InstallScope) = nullptr;
};

[[nodiscard]] bool tryLaunchViaExplorerShell(const std::wstring& exe,
                                             const std::wstring& workdir)
{
    Microsoft::WRL::ComPtr<IShellWindows> shell_windows;
    HRESULT hr = CoCreateInstance(CLSID_ShellWindows, nullptr,
                                  CLSCTX_LOCAL_SERVER, IID_IShellWindows,
                                  &shell_windows);
    if (FAILED(hr) || !shell_windows)
    {
        return false;
    }

    UniqueVariant loc;
    UniqueVariant empty;
    long hwnd_val = 0;
    Microsoft::WRL::ComPtr<IDispatch> disp;
    hr = shell_windows->FindWindowSW(&loc.m_var, &empty.m_var, SWC_DESKTOP,
                                     &hwnd_val, SWFO_NEEDDISPATCH, &disp);
    if (FAILED(hr) || !disp)
    {
        return false;
    }

    Microsoft::WRL::ComPtr<IServiceProvider> service_provider;
    hr = disp.As(&service_provider);
    if (FAILED(hr) || !service_provider)
    {
        return false;
    }

    Microsoft::WRL::ComPtr<IShellBrowser> browser;
    hr = service_provider->QueryService(SID_STopLevelBrowser, IID_IShellBrowser,
                                        &browser);
    if (FAILED(hr) || !browser)
    {
        return false;
    }

    Microsoft::WRL::ComPtr<IShellView> view;
    hr = browser->QueryActiveShellView(&view);
    if (FAILED(hr) || !view)
    {
        return false;
    }

    Microsoft::WRL::ComPtr<IDispatch> bg_disp;
    hr = view->GetItemObject(SVGIO_BACKGROUND, IID_IDispatch, &bg_disp);
    if (FAILED(hr) || !bg_disp)
    {
        return false;
    }

    Microsoft::WRL::ComPtr<IShellFolderViewDual> folder_view;
    hr = bg_disp.As(&folder_view);
    if (FAILED(hr) || !folder_view)
    {
        return false;
    }

    Microsoft::WRL::ComPtr<IDispatch> app_disp;
    hr = folder_view->get_Application(&app_disp);
    if (FAILED(hr) || !app_disp)
    {
        return false;
    }

    Microsoft::WRL::ComPtr<IShellDispatch2> shell_disp;
    hr = app_disp.As(&shell_disp);
    if (FAILED(hr) || !shell_disp)
    {
        return false;
    }

    BSTR bstr_exe = SysAllocString(exe.c_str());
    if (bstr_exe == nullptr)
    {
        return false;
    }

    UniqueVariant var_args;
    UniqueVariant var_dir;
    if (!workdir.empty())
    {
        BSTR bstr_dir = SysAllocString(workdir.c_str());
        if (bstr_dir == nullptr)
        {
            SysFreeString(bstr_exe);
            return false;
        }
        var_dir.m_var.vt = VT_BSTR;
        var_dir.m_var.bstrVal = bstr_dir;
    }
    UniqueVariant var_op;
    BSTR bstr_op = SysAllocString(L"open");
    if (bstr_op == nullptr)
    {
        SysFreeString(bstr_exe);
        return false;
    }
    var_op.m_var.vt = VT_BSTR;
    var_op.m_var.bstrVal = bstr_op;
    UniqueVariant var_show;
    var_show.m_var.vt = VT_I4;
    var_show.m_var.lVal = SW_SHOWNORMAL;

    hr = shell_disp->ShellExecute(bstr_exe, var_args.m_var, var_dir.m_var,
                                  var_op.m_var, var_show.m_var);
    SysFreeString(bstr_exe);
    return SUCCEEDED(hr);
}

[[nodiscard]] bool tryLaunchViaDesktopToken(const std::wstring& exe,
                                            const std::wstring& workdir)
{
    const DWORD access = TOKEN_ASSIGN_PRIMARY | TOKEN_DUPLICATE | TOKEN_QUERY |
                         TOKEN_ADJUST_DEFAULT | TOKEN_ADJUST_SESSIONID;
    auto token_res = openDesktopShellToken(access);
    if (!token_res)
    {
        return false;
    }

    UniqueModule userenv(pmc::loadSystemLibrary(L"userenv.dll"));
    if (!userenv)
    {
        return false;
    }

    const auto create_env = pmc::loadProc<FnCreateEnvironmentBlock>(
        userenv.get(), "CreateEnvironmentBlock");
    const auto destroy_env = pmc::loadProc<FnDestroyEnvironmentBlock>(
        userenv.get(), "DestroyEnvironmentBlock");
    if (create_env == nullptr || destroy_env == nullptr)
    {
        return false;
    }

    LPVOID env = nullptr;
    if (!create_env(&env, token_res.value().get(), FALSE) || env == nullptr)
    {
        return false;
    }

    std::wstring cmdline = quoteCommandArg(exe);
    STARTUPINFOW si{};
    si.cb = sizeof(si);
    PROCESS_INFORMATION pi{};
    const BOOL ok = CreateProcessWithTokenW(
        token_res.value().get(), LOGON_WITH_PROFILE, exe.c_str(),
        cmdline.data(), CREATE_UNICODE_ENVIRONMENT, env,
        workdir.empty() ? nullptr : workdir.c_str(), &si, &pi);

    destroy_env(env);
    if (!ok)
    {
        return false;
    }
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    return true;
}

bool onExtractProgress(void* ctx, const ExtractProgress& prog)
{
    const auto* sink = static_cast<const ProgressSink*>(ctx);
    if (sink == nullptr)
    {
        return true;
    }

    int pct = 10;
    if (prog.m_bytes_total > 0)
    {
        const uint64_t scaled = (prog.m_bytes_done * 75u) / prog.m_bytes_total;
        pct = 10 + static_cast<int>(scaled > 75u ? 75u : scaled);
    }
    else if (prog.m_file_count > 0)
    {
        const uint64_t scaled =
            (static_cast<uint64_t>(prog.m_file_index) * 75u) /
            prog.m_file_count;
        pct = 10 + static_cast<int>(scaled > 75u ? 75u : scaled);
    }

    std::wstring status;
    if (!prog.m_current_file.empty())
    {
        const std::wstring cur = std::to_wstring(prog.m_file_index + 1);
        const std::wstring total = std::to_wstring(prog.m_file_count);
        status = formatString(IDS_PROG_EXTRACT_FILE,
                              {prog.m_current_file, cur, total});
    }
    else
    {
        status = loadString(IDS_PROG_FINALIZE_EXTRACT);
    }

    return reportProgress(*sink, status, pct);
}

[[nodiscard]] bool shortcutMatchesApp(std::wstring_view linkpath,
                                      std::wstring_view gui_exe,
                                      std::wstring_view cli_exe,
                                      bool& is_legacy_cli)
{
    is_legacy_cli = false;
    if (shortcutPointsToExe(linkpath, gui_exe))
    {
        return true;
    }
    if (!equalsIgnoreCase(cli_exe, gui_exe) &&
        shortcutPointsToExe(linkpath, cli_exe))
    {
        is_legacy_cli = true;
        return true;
    }
    return false;
}

[[nodiscard]] uint32_t cleanStaleInstallFiles(
    const DirectoryInspection& before, InstallManifest& next,
    std::wstring_view destdir, const ProgressSink& sink,
    bool& retained_undeleted)
{
    retained_undeleted = false;
    std::vector<std::wstring> to_remove;
    if (before.m_has_manifest && before.m_manifest.has_value())
    {
        (void)reportProgress(sink, loadString(IDS_PROG_CLEAN_OBSOLETE), 99);
        to_remove = computeStaleFiles(*before.m_manifest, next);
    }
    else if (before.m_is_legacy_install)
    {
        (void)reportProgress(sink, loadString(IDS_PROG_CLEAN_LEGACY), 99);
        std::set<std::wstring, PathLessIgnoreCase> next_paths;
        for (const ManifestFile& entry : next.m_files)
        {
            next_paths.insert(entry.m_rel_path);
        }
        const std::vector<std::wstring> legacy_files =
            collectLegacyFiles(destdir);
        for (const std::wstring& rel : legacy_files)
        {
            if (next_paths.find(rel) == next_paths.end())
            {
                to_remove.push_back(rel);
            }
        }
    }

    if (to_remove.empty())
    {
        return 0;
    }

    uint32_t removed = 0;
    const bool elevated = isProcessElevated();
    for (const std::wstring& rel : to_remove)
    {
        const std::wstring full = joinPath(destdir, rel);
        if (!isPathInside(full, destdir) ||
            hasReparsePointInChain(full, destdir))
        {
            continue;
        }
        if (!fileExists(full))
        {
            continue;
        }
        if (deleteFileWithRetry(full))
        {
            ++removed;
            removeEmptyDirectoriesUpTo(pmc::fs::parentDirectory(full), destdir);
        }
        else
        {
            if (elevated)
            {
                (void)MoveFileExW(pmc::fs::toExtendedPath(full).c_str(),
                                  nullptr, MOVEFILE_DELAY_UNTIL_REBOOT);
            }
            // Keep locked stale files tracked in the manifest so future
            // updates or uninstalls can still remove them.
            ManifestFile mf;
            mf.m_rel_path = toForwardSlashes(rel);
            next.m_files.push_back(std::move(mf));
            retained_undeleted = true;
        }
    }
    return removed;
}

void rollbackFailedInstall(const std::vector<ExtractBackupEntry>& committed,
                           const std::vector<std::wstring>& createdshortcuts,
                           const DirectoryInspection& before,
                           bool manifestwritten, bool is_fresh,
                           InstallScope scope, std::wstring_view root)
{
    for (const std::wstring& link : createdshortcuts)
    {
        if (isManagedShortcutPath(link) && !hasReparsePointInChain(link) &&
            fileExists(link))
        {
            (void)deleteFileWithRetry(link);
        }
    }

    if (manifestwritten)
    {
        if (before.m_has_manifest && before.m_manifest.has_value())
        {
            (void)writeManifestFile(root, *before.m_manifest);
        }
        else
        {
            const std::wstring manifest_path =
                joinPath(root, InstallerConfig::k_manifest_name);
            if (!hasReparsePointInChain(manifest_path, root) &&
                fileExists(manifest_path))
            {
                (void)deleteFileWithRetry(manifest_path);
            }
        }
    }

    if (is_fresh)
    {
        (void)unregisterInstallation(scope, root);
    }

    rollbackExtractFiles(committed, root);
    if (is_fresh && !before.m_exists)
    {
        RemoveDirectoryW(pmc::fs::toExtendedPath(root).c_str());
    }
}

}  // namespace

Result<void> launchApplicationDeElevated(std::wstring_view exe,
                                         std::wstring_view workdir)
{
    const std::wstring exe_str = normalizePath(exe);
    const std::wstring workdir_str =
        workdir.empty() ? std::wstring{} : normalizePath(workdir);

    if (isProcessElevated())
    {
        if (tryLaunchViaExplorerShell(exe_str, workdir_str) ||
            tryLaunchViaDesktopToken(exe_str, workdir_str))
        {
            return {};
        }
        // Never silently fall back to launching the application elevated.
        return Unexpected(std::wstring(
            L"Could not launch the application without administrator "
            L"privileges."));
    }

    std::wstring cmdline = quoteCommandArg(exe_str);
    STARTUPINFOW si{};
    si.cb = sizeof(si);
    PROCESS_INFORMATION pi{};
    if (!CreateProcessW(exe_str.c_str(), cmdline.data(), nullptr, nullptr,
                        FALSE, 0, nullptr,
                        workdir_str.empty() ? nullptr : workdir_str.c_str(),
                        &si, &pi))
    {
        return Unexpected(L"Failed to launch '" + exe_str + L"': " +
                          formatWin32Error(GetLastError()));
    }
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    return {};
}

Result<InstallReport> performInstall(const InstallPlan& plan,
                                     const ProgressSink& sink)
{
    PTRY_VAR(const ArchiveMetadata meta,
             readArchiveMetadata(plan.m_archive_path));

    const DirectoryInspection before = inspectInstallDirectory(
        plan.m_install_dir, meta.m_total_uncompressed);
    if (!before.m_valid)
    {
        return Unexpected(before.m_error_message);
    }

    const std::wstring dest_dir = before.m_normalized_dir;
    const bool is_fresh = !before.m_has_manifest && !before.m_is_legacy_install;
    if (!reportProgress(sink, loadString(IDS_PROG_PREPARE_DIR), 2))
    {
        return Unexpected(loadString(IDS_ERR_INSTALL_CANCELLED));
    }

    if (before.m_exists && !before.m_running_processes.empty())
    {
        const std::wstring close_msg = formatString(
            IDS_PROG_CLOSE_RUNNING, {InstallerConfig::k_app_name});
        if (!reportProgress(sink, close_msg, 5))
        {
            return Unexpected(loadString(IDS_ERR_INSTALL_CANCELLED));
        }
        const std::vector<RunningProcess> remaining = closeProcessesInDirectory(
            dest_dir, plan.m_force_close_running, 4000);
        if (!remaining.empty())
        {
            return Unexpected(formatString(
                IDS_ERR_STILL_RUNNING, {InstallerConfig::k_app_name, dest_dir}));
        }
    }

    ProgressSink sink_copy = sink;
    ExtractRequest ext_req;
    ext_req.m_archive_path = plan.m_archive_path;
    ext_req.m_dest_dir = dest_dir;
    ext_req.m_skip_uninstaller = !plan.m_create_uninstaller;
    ext_req.m_defer_backup_cleanup = true;
    ext_req.m_on_progress = onExtractProgress;
    ext_req.m_progress_ctx = &sink_copy;

    auto ext_res = extractArchive(ext_req);
    if (!ext_res)
    {
        if (is_fresh && !before.m_exists)
        {
            RemoveDirectoryW(pmc::fs::toExtendedPath(dest_dir).c_str());
        }
        return ext_res.takeError();
    }

    InstallManifest next_manifest;
    next_manifest.m_version = std::wstring(InstallerConfig::k_version_name);
    next_manifest.m_scope = plan.m_scope;
    next_manifest.m_files.reserve(ext_res.value().m_written_entries.size());
    for (const ArchiveEntry& entry : ext_res.value().m_written_entries)
    {
        ManifestFile mf;
        mf.m_rel_path = toForwardSlashes(entry.m_rel_path);
        mf.m_size = entry.m_size;
        mf.m_crc32 = entry.m_crc32;
        next_manifest.m_files.push_back(std::move(mf));
    }

    const std::wstring exe_path =
        joinPath(dest_dir, InstallerConfig::k_binary_name);
    const std::wstring cli_path =
        joinPath(dest_dir, InstallerConfig::k_cli_binary_name);
    const bool scope_changed = before.m_has_manifest &&
                               before.m_manifest.has_value() &&
                               before.m_manifest->m_scope != plan.m_scope;

    std::vector<std::wstring> created_shortcuts;
    std::vector<std::wstring> obsolete_scope_shortcuts;
    bool manifest_written = false;
    std::wstring final_err;

    do
    {
        // Carry forward existing managed shortcuts from previous manifest; if
        // they still point to the pre-split CLI binary, retarget them to the
        // GUI binary so upgrades never leave broken shortcuts.
        if (before.m_has_manifest && before.m_manifest.has_value())
        {
            for (const std::wstring& link : before.m_manifest->m_shortcuts)
            {
                bool is_legacy_cli = false;
                if (!isManagedShortcutPath(link) ||
                    !shortcutMatchesApp(link, exe_path, cli_path,
                                        is_legacy_cli))
                {
                    continue;
                }
                if (scope_changed)
                {
                    obsolete_scope_shortcuts.push_back(link);
                    continue;
                }
                if (is_legacy_cli)
                {
                    (void)createShortcut(link, exe_path, dest_dir,
                                         InstallerConfig::k_shortcut_description);
                }
                addUniquePath(next_manifest.m_shortcuts, link);
            }
        }

        (void)reportProgress(sink, loadString(IDS_PROG_CREATE_SHORTCUTS), 90);
        const std::array<ShortcutTargetSpec, 2> shortcut_specs = {{
            {plan.m_create_start_menu, getStartMenuShortcutPath},
            {plan.m_create_desktop, getDesktopShortcutPath},
        }};
        for (const ShortcutTargetSpec& spec : shortcut_specs)
        {
            if (spec.m_create)
            {
                auto path_res = spec.m_path_fn(plan.m_scope);
                if (!path_res)
                {
                    final_err = path_res.error();
                    break;
                }
                const std::wstring link_path = std::move(path_res).value();
                const bool had_link = fileExists(link_path);
                auto sc_res =
                    createShortcut(link_path, exe_path, dest_dir,
                                   InstallerConfig::k_shortcut_description);
                if (!sc_res)
                {
                    final_err = sc_res.error();
                    break;
                }
                if (!had_link)
                {
                    created_shortcuts.push_back(link_path);
                }
                addUniquePath(next_manifest.m_shortcuts, link_path);
            }
            else
            {
                auto path_res = spec.m_path_fn(plan.m_scope);
                bool is_legacy_cli = false;
                if (path_res &&
                    shortcutMatchesApp(path_res.value(), exe_path, cli_path,
                                       is_legacy_cli))
                {
                    if (is_legacy_cli)
                    {
                        (void)createShortcut(
                            path_res.value(), exe_path, dest_dir,
                            InstallerConfig::k_shortcut_description);
                    }
                    addUniquePath(next_manifest.m_shortcuts, path_res.value());
                }
            }
        }
        if (!final_err.empty())
        {
            break;
        }

        (void)reportProgress(sink, loadString(IDS_PROG_WRITE_MANIFEST), 94);
        auto manifest_res = writeManifestFile(dest_dir, next_manifest);
        if (!manifest_res)
        {
            final_err = manifest_res.error();
            break;
        }
        manifest_written = true;

        (void)reportProgress(sink, loadString(IDS_PROG_REGISTER), 97);
        RegistrationInfo reg;
        reg.m_scope = plan.m_scope;
        reg.m_install_dir = dest_dir;
        reg.m_total_bytes = ext_res.value().m_bytes_written;
        reg.m_register_uninstaller = plan.m_create_uninstaller;
        auto reg_res = registerInstallation(reg);
        if (!reg_res)
        {
            final_err = reg_res.error();
            break;
        }
    } while (false);

    if (!final_err.empty())
    {
        rollbackFailedInstall(ext_res.value().m_committed_files,
                              created_shortcuts, before, manifest_written,
                              is_fresh, plan.m_scope, dest_dir);
        return Unexpected(std::move(final_err));
    }

    // Installation succeeded: clean up deferred .bak backups, obsolete scope
    // shortcuts, and stale files from previous versions.
    cleanupExtractBackups(ext_res.value().m_committed_files);

    for (const std::wstring& old_link : obsolete_scope_shortcuts)
    {
        if (isManagedShortcutPath(old_link) && fileExists(old_link))
        {
            (void)deleteFileWithRetry(old_link);
        }
    }

    bool retained_undeleted = false;
    const uint32_t stale_removed = cleanStaleInstallFiles(
        before, next_manifest, dest_dir, sink, retained_undeleted);
    if (retained_undeleted)
    {
        (void)writeManifestFile(dest_dir, next_manifest);
    }

    (void)reportProgress(sink, loadString(IDS_PROG_INSTALL_DONE), 100);

    InstallReport report;
    report.m_install_dir = dest_dir;
    report.m_files_installed =
        static_cast<uint32_t>(ext_res.value().m_written_entries.size());
    report.m_stale_files_removed = stale_removed;
    report.m_bytes_installed = ext_res.value().m_bytes_written;
    report.m_was_upgrade = !is_fresh;
    return report;
}

}  // namespace Installer
