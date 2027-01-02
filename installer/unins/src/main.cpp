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

#include <windows.h>
#include <objbase.h>
#include <sddl.h>

#include <array>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include <pmc/WinFileSystem.h>

#include "Config.h"
#include "DirectoryInspect.h"
#include "Manifest.h"
#include "Registry.h"
#include "ResourceIds.h"
#include "UICommon.h"
#include "UninstallCLI.h"
#include "UninstallEngine.h"
#include "UninstallerWindow.h"
#include "WinUtil.h"

namespace
{

void printUninstallerUsage()
{
    Installer::writeConsoleLine(
        STD_OUTPUT_HANDLE,
        L"Usage: uninstall.exe [--silent] [--all-users | --current-user] "
        L"[--remove-data] [--help]");
}

[[nodiscard]] std::wstring getSystemTempDirectory()
{
    std::array<wchar_t, MAX_PATH> win_dir{};
    const UINT len =
        GetWindowsDirectoryW(win_dir.data(), static_cast<UINT>(win_dir.size()));
    const std::wstring candidate = Installer::normalizePath(
        Installer::joinPath(std::wstring_view(win_dir.data(), len), L"Temp"));
    return Installer::directoryExists(candidate) ? candidate : std::wstring{};
}

[[nodiscard]] std::wstring getTempDirectory()
{
    std::array<wchar_t, MAX_PATH + 2> buf{};
    const DWORD written =
        GetTempPathW(static_cast<DWORD>(buf.size()), buf.data());
    return Installer::normalizePath(std::wstring_view(buf.data(), written));
}

[[nodiscard]] Installer::Result<std::wstring> createPrivateTempDirectory(
    std::wstring_view prefix)
{
    const bool elevated = Installer::isProcessElevated();
    std::wstring temp_root =
        elevated ? getSystemTempDirectory() : std::wstring{};
    if (temp_root.empty())
    {
        temp_root = getTempDirectory();
    }
    if (Installer::hasReparsePointInChain(temp_root))
    {
        return Unexpected(L"Refusing to stage uninstaller inside reparse "
                          L"point temporary directory: '" +
                          temp_root + L"'.");
    }

    PSECURITY_DESCRIPTOR sd = nullptr;
    SECURITY_ATTRIBUTES sa{};
    SECURITY_ATTRIBUTES* sa_ptr = nullptr;
    if (elevated)
    {
        // Admin-only DACL + High Mandatory Integrity Label so unelevated
        // same-user processes cannot tamper with the staged executable.
        constexpr wchar_t k_admin_sddl[] =
            L"D:P(A;OICI;GA;;;SY)(A;OICI;GA;;;BA)S:(ML;OICI;NW;;;HI)";
        if (!ConvertStringSecurityDescriptorToSecurityDescriptorW(
                k_admin_sddl, SDDL_REVISION_1, &sd, nullptr) ||
            sd == nullptr)
        {
            return Unexpected(
                L"Failed to construct secure temporary folder ACL: " +
                Installer::formatWin32Error(GetLastError()));
        }
        sa.nLength = sizeof(sa);
        sa.lpSecurityDescriptor = sd;
        sa.bInheritHandle = FALSE;
        sa_ptr = &sa;
    }

    const std::wstring candidate = Installer::joinPath(
        temp_root,
        std::wstring(prefix) + L"-" + Installer::generateUniqueId());
    const std::wstring ext = pmc::fs::toExtendedPath(candidate);
    const BOOL ok = CreateDirectoryW(ext.c_str(), sa_ptr);
    const DWORD last_err = ok ? ERROR_SUCCESS : GetLastError();

    if (sd != nullptr)
    {
        LocalFree(sd);
    }

    if (!ok)
    {
        return Unexpected(
            L"Failed to create private temporary directory: " +
            Installer::formatWin32Error(last_err));
    }
    return candidate;
}

void scheduleTempSelfDelete(std::wstring_view path)
{
    const std::wstring norm = Installer::normalizePath(path);
    const std::wstring_view fname = Installer::fileNamePart(norm);
    const std::wstring expected_prefix =
        std::wstring(InstallerConfig::k_app_name) + L"-Uninstall-";
    if (fname.size() <= expected_prefix.size() ||
        !Installer::equalsIgnoreCase(fname.substr(0, expected_prefix.size()),
                                     expected_prefix) ||
        !Installer::endsWithIgnoreCase(fname, L".exe"))
    {
        return;
    }

    const std::wstring canon_norm =
        Installer::normalizePath(pmc::fs::resolveCanonicalExistingPrefix(norm));
    const std::wstring parent = pmc::fs::parentDirectory(norm);
    const std::wstring grandparent = pmc::fs::parentDirectory(parent);

    // Refuse to self-delete binaries outside a real OS temporary directory
    // (guards against accidental deletion if invoked directly with --worker).
    bool in_temp = false;
    bool remove_parent_dir = false;
    const std::array<std::wstring, 2> allowed_temps = {
        getTempDirectory(),
        getSystemTempDirectory(),
    };
    for (const std::wstring& temp_root : allowed_temps)
    {
        if (temp_root.empty())
        {
            continue;
        }
        const std::wstring canon_temp = Installer::normalizePath(
            pmc::fs::resolveCanonicalExistingPrefix(temp_root));
        if (pmc::fs::isPathInsideOrdinal(norm, temp_root) ||
            (!canon_norm.empty() && !canon_temp.empty() &&
             pmc::fs::isPathInsideOrdinal(canon_norm, canon_temp)))
        {
            in_temp = true;
            if (pmc::fs::isPathInsideOrdinal(parent, temp_root) &&
                Installer::equalsIgnoreCase(grandparent, temp_root))
            {
                remove_parent_dir = true;
            }
            break;
        }
    }
    if (!in_temp)
    {
        return;
    }

    const std::wstring ext = pmc::fs::toExtendedPath(norm);
    const std::wstring sys_dir = Installer::getSystemDirectoryPath();
    const std::wstring target_for_cmd = norm.size() >= 240 ? ext : norm;
    const std::wstring dir_for_cmd =
        parent.size() >= 240 ? pmc::fs::toExtendedPath(parent) : parent;
    const std::wstring cmd_exe = Installer::joinPath(sys_dir, L"cmd.exe");

    // Pass target paths through environment variables and invoke cmd.exe with
    // /d /v:off and lpCurrentDirectory = System32 so shell metacharacters are
    // expanded verbatim once and unqualified ping.exe resolves in System32.
    const wchar_t* env_target = L"UNINST_SELF_DELETE_TARGET";
    const wchar_t* env_dir = L"UNINST_SELF_DELETE_DIR";
    SetEnvironmentVariableW(env_target, target_for_cmd.c_str());
    if (remove_parent_dir)
    {
        SetEnvironmentVariableW(env_dir, dir_for_cmd.c_str());
    }

    const std::wstring cleanup_clause =
        remove_parent_dir
            ? L"rd /q \"%UNINST_SELF_DELETE_DIR%\" 2>nul & "
            : std::wstring{};
    std::wstring cmdline =
        Installer::quoteCommandArg(cmd_exe) +
        L" /d /v:off /c \"for /l %i in (1,1,20) do @(del /f /q "
        L"\"%UNINST_SELF_DELETE_TARGET%\" 2>nul & if not exist "
        L"\"%UNINST_SELF_DELETE_TARGET%\" (" +
        cleanup_clause + L"exit /b 0) else (ping.exe -n 2 127.0.0.1 >nul))\"";

    STARTUPINFOW si{};
    si.cb = sizeof(si);
    PROCESS_INFORMATION pi{};
    const BOOL started = CreateProcessW(
        cmd_exe.c_str(), cmdline.data(), nullptr, nullptr, FALSE,
        CREATE_NO_WINDOW | DETACHED_PROCESS, nullptr, sys_dir.c_str(), &si,
        &pi);
    SetEnvironmentVariableW(env_target, nullptr);
    if (remove_parent_dir)
    {
        SetEnvironmentVariableW(env_dir, nullptr);
    }
    if (started)
    {
        CloseHandle(pi.hThread);
        CloseHandle(pi.hProcess);
        return;
    }

    if (Installer::isProcessElevated())
    {
        MoveFileExW(ext.c_str(), nullptr, MOVEFILE_DELAY_UNTIL_REBOOT);
    }
}

[[nodiscard]] Installer::InstallScope detectScopeForDir(
    std::wstring_view dir, const Installer::UninstallerCLIOptions& cli)
{
    if (cli.m_scope.has_value() &&
        *cli.m_scope == Installer::InstallScope::Machine)
    {
        return Installer::InstallScope::Machine;
    }
    auto manifest = Installer::readManifestFile(dir);
    if (manifest)
    {
        return manifest.value().m_scope;
    }
    if (cli.m_scope.has_value())
    {
        return *cli.m_scope;
    }
    auto machine =
        Installer::findExistingInstall(Installer::InstallScope::Machine);
    if (machine && Installer::equalsIgnoreCase(*machine,
                                               Installer::normalizePath(dir)))
    {
        return Installer::InstallScope::Machine;
    }
    return Installer::InstallScope::User;
}

[[nodiscard]] int launchTempWorkerFromStage1(
    std::wstring_view selfexe, const Installer::UninstallerCLIOptions& cli)
{
    const std::wstring install_dir = pmc::fs::parentDirectory(selfexe);
    const Installer::InstallScope scope = detectScopeForDir(install_dir, cli);

    if (cli.m_silent && !Installer::isProcessElevated() &&
        (scope == Installer::InstallScope::Machine ||
         !Installer::isDirectoryWritable(install_dir)))
    {
        Installer::writeConsoleLine(
            STD_ERROR_HANDLE,
            L"Administrator privileges are required to uninstall this "
            L"installation.");
        return 3;
    }

    std::wstring stage_ext;
    std::wstring temp_ext;
    bool copied = false;
    std::wstring err;
    Installer::UniqueHandle done_event;
    Installer::UniqueHandle child_proc;

    do
    {
        auto stage_dir_res = createPrivateTempDirectory(
            std::wstring(InstallerConfig::k_app_name) + L"-Uninstall");
        if (!stage_dir_res)
        {
            err = stage_dir_res.error();
            break;
        }
        const std::wstring stage_dir = std::move(stage_dir_res).value();
        stage_ext = pmc::fs::toExtendedPath(stage_dir);

        const std::wstring unique_id = Installer::generateUniqueId();
        const std::wstring temp_exe = Installer::joinPath(
            stage_dir, std::wstring(InstallerConfig::k_app_name) +
                           L"-Uninstall-" + unique_id + L".exe");
        temp_ext = pmc::fs::toExtendedPath(temp_exe);

        const std::wstring self_ext = pmc::fs::toExtendedPath(selfexe);
        if (!CopyFileW(self_ext.c_str(), temp_ext.c_str(), TRUE))
        {
            const std::wstring win_err =
                Installer::formatWin32Error(GetLastError());
            err = Installer::formatString(IDS_UNINST_STAGE_FAILED, {win_err});
            break;
        }
        copied = true;

        Installer::UninstallerCLIOptions worker_opts = cli;
        worker_opts.m_worker_dir = install_dir;
        worker_opts.m_parent_pid = GetCurrentProcessId();
        worker_opts.m_scope = scope;
        worker_opts.m_done_event = L"Local\\" +
                                   std::wstring(InstallerConfig::k_app_name) +
                                   L"UninstDone_" + unique_id;

        done_event.reset(CreateEventW(nullptr, TRUE, FALSE,
                                      worker_opts.m_done_event.c_str()));

        const std::wstring sys_dir = Installer::getSystemDirectoryPath();
        std::wstring cmdline =
            Installer::quoteCommandArg(temp_exe) + L" " +
            Installer::buildUninstallerWorkerArgs(worker_opts);

        STARTUPINFOW si{};
        si.cb = sizeof(si);
        PROCESS_INFORMATION pi{};
        if (!CreateProcessW(temp_exe.c_str(), cmdline.data(), nullptr, nullptr,
                            FALSE, 0, nullptr, sys_dir.c_str(), &si, &pi))
        {
            const std::wstring win_err =
                Installer::formatWin32Error(GetLastError());
            err = Installer::formatString(IDS_UNINST_START_WORKER_FAILED,
                                          {win_err});
            break;
        }

        CloseHandle(pi.hThread);
        child_proc.reset(pi.hProcess);
    } while (false);

    if (!err.empty())
    {
        if (copied && !temp_ext.empty())
        {
            DeleteFileW(temp_ext.c_str());
        }
        if (!stage_ext.empty())
        {
            RemoveDirectoryW(stage_ext.c_str());
        }
        Installer::writeConsoleLine(STD_ERROR_HANDLE, err);
        if (!cli.m_silent)
        {
            Installer::showErrorBox(nullptr, err);
        }
        return 1;
    }

    // Wait for Stage 2 to finish uninstalling (or exit if cancelled/failed).
    // No artificial timeout so large --remove-data deletions never time out.
    std::array<HANDLE, 2> waits = {done_event.get(), child_proc.get()};
    const DWORD wait_res =
        WaitForMultipleObjects(2, waits.data(), FALSE, INFINITE);
    if (wait_res == WAIT_OBJECT_0)
    {
        return 0;
    }
    if (wait_res == WAIT_OBJECT_0 + 1)
    {
        DWORD exit_code = 1;
        GetExitCodeProcess(child_proc.get(), &exit_code);
        return static_cast<int>(exit_code);
    }
    return 1;
}

[[nodiscard]] int runSilentWorker(const Installer::UninstallerSession& session)
{
    if (session.needsElevation())
    {
        Installer::writeConsoleLine(
            STD_ERROR_HANDLE,
            L"Administrator privileges are required to uninstall this "
            L"installation.");
        return 3;
    }

    Installer::UninstallPlan plan;
    plan.m_install_dir = session.m_install_dir;
    plan.m_user_data_dir = session.m_user_data_dir;
    plan.m_scope = session.m_scope;
    plan.m_remove_user_data = session.m_cli.m_remove_data;
    plan.m_defer_uninstaller_binary = !session.m_cli.m_done_event.empty();
    plan.m_force_close_running = true;
    plan.m_exclude_pid = session.m_cli.m_parent_pid;

    Installer::ProgressSink sink;
    auto res = Installer::performUninstall(plan, sink);
    if (!res)
    {
        Installer::writeConsoleLine(STD_ERROR_HANDLE, res.error());
        return 1;
    }

    if (!session.m_cli.m_done_event.empty())
    {
        Installer::finalizeDeferredUninstallCleanup(
            session.m_install_dir, session.m_self_exe,
            session.m_cli.m_done_event, session.m_cli.m_parent_pid);
    }
    return 0;
}

}  // namespace

int WINAPI wWinMain(HINSTANCE instance, HINSTANCE prev, LPWSTR cmdline,
                    int showcmd)
{
    (void)prev;
    (void)cmdline;

    Installer::hardenDllSearchOrder();
    Installer::initCommonControls();

    bool silent = false;
    auto cli_res = Installer::parseUninstallerCommandLine(GetCommandLineW(),
                                                          &silent);
    if (!cli_res)
    {
        Installer::writeConsoleLine(STD_ERROR_HANDLE, cli_res.error());
        if (!silent)
        {
            Installer::showErrorBox(nullptr, cli_res.error());
        }
        return 2;
    }
    const Installer::UninstallerCLIOptions cli = std::move(cli_res).value();
    if (cli.m_show_help)
    {
        printUninstallerUsage();
        return 0;
    }
    const std::wstring self_exe = Installer::getCurrentExecutablePath().value();

    // Stage 1: invoked from <InstallDir>\uninstall.exe; copy into a private
    // %TEMP% subdirectory and run Stage 2 so the original binary and install
    // folder can be deleted cleanly.
    if (cli.m_worker_dir.empty())
    {
        return launchTempWorkerFromStage1(self_exe, cli);
    }

    // Stage 2: running from staged %TEMP% copy.
    if (cli.m_done_event.empty() && cli.m_parent_pid != 0)
    {
        Installer::waitForPidExit(cli.m_parent_pid, 3000);
    }

    Installer::UninstallerSession session;
    session.m_self_exe = self_exe;
    session.m_cli = cli;
    session.m_install_dir = cli.m_worker_dir;
    session.m_is_elevated = Installer::isProcessElevated();
    session.m_scope = detectScopeForDir(session.m_install_dir, cli);
    session.m_inspection = Installer::inspectInstallDirectory(
        session.m_install_dir, 0, cli.m_parent_pid);

    if (!cli.m_user_data_dir.empty())
    {
        session.m_user_data_dir = cli.m_user_data_dir;
        session.m_user_data_exists =
            Installer::directoryExists(session.m_user_data_dir);
    }
    else
    {
        std::wstring resolved_data;
        if (session.m_is_elevated)
        {
            if (auto shell_data = Installer::getDesktopShellUserDataDir())
            {
                resolved_data = std::move(*shell_data);
            }
        }
        if (resolved_data.empty())
        {
            if (auto data_res = Installer::getUserDataDir())
            {
                resolved_data = std::move(data_res).value();
            }
        }
        if (!resolved_data.empty())
        {
            session.m_user_data_dir = std::move(resolved_data);
            session.m_user_data_exists =
                Installer::directoryExists(session.m_user_data_dir);
        }
    }

    const HRESULT com_hr = CoInitializeEx(
        nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
    int rc = 1;
    if (cli.m_silent)
    {
        rc = runSilentWorker(session);
    }
    else if (!session.m_inspection.m_valid || !session.m_inspection.m_exists)
    {
        const std::wstring err =
            !session.m_inspection.m_error_message.empty()
                ? session.m_inspection.m_error_message
                : Installer::formatString(IDS_UNINST_DIR_NOT_FOUND,
                                          {session.m_install_dir});
        Installer::showErrorBox(nullptr, err);
    }
    else
    {
        rc = Installer::runUninstallerWindow(instance, showcmd, session);
    }

    if (SUCCEEDED(com_hr))
    {
        CoUninitialize();
    }
    scheduleTempSelfDelete(session.m_self_exe);
    return rc;
}
