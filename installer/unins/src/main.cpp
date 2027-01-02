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
#include <shlobj.h>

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

void writeConsoleLine(DWORD std_handle, std::wstring_view text) noexcept
{
    static bool s_attached = false;
    if (!s_attached)
    {
        s_attached = true;
        (void)AttachConsole(ATTACH_PARENT_PROCESS);
    }
    HANDLE h = GetStdHandle(std_handle);
    if (h == nullptr || h == INVALID_HANDLE_VALUE)
    {
        return;
    }
    std::wstring line(text);
    line.append(L"\r\n");
    DWORD mode = 0;
    if (GetConsoleMode(h, &mode))
    {
        DWORD written = 0;
        WriteConsoleW(h, line.c_str(), static_cast<DWORD>(line.size()),
                      &written, nullptr);
        return;
    }
    if (auto utf8 = Installer::wideToUtf8(line))
    {
        DWORD written = 0;
        WriteFile(h, utf8.value().data(),
                  static_cast<DWORD>(utf8.value().size()), &written, nullptr);
    }
}

void printUninstallerUsage()
{
    writeConsoleLine(
        STD_OUTPUT_HANDLE,
        L"Usage: uninstall.exe [--silent] [--all-users | --current-user] "
        L"[--remove-data] [--help]");
}

[[nodiscard]] std::wstring getSystemTempDirectory()
{
    std::array<wchar_t, MAX_PATH> win_dir{};
    const UINT len =
        GetWindowsDirectoryW(win_dir.data(), static_cast<UINT>(win_dir.size()));
    if (len == 0 || len >= win_dir.size())
    {
        return {};
    }
    const std::wstring candidate = Installer::normalizePath(
        Installer::joinPath(std::wstring_view(win_dir.data(), len), L"Temp"));
    if (!candidate.empty() && Installer::directoryExists(candidate) &&
        !Installer::hasReparsePointInChain(candidate))
    {
        return candidate;
    }
    return {};
}

[[nodiscard]] Installer::Result<std::wstring> getTempDirectory()
{
    const DWORD needed = GetTempPathW(0, nullptr);
    if (needed == 0)
    {
        return Unexpected(
            L"Failed to resolve temporary folder: " +
            Installer::formatWin32Error(GetLastError()));
    }
    std::wstring buf(needed, L'\0');
    const DWORD written = GetTempPathW(needed, buf.data());
    if (written == 0 || written >= needed)
    {
        return Unexpected(
            L"Failed to resolve temporary folder: " +
            Installer::formatWin32Error(GetLastError()));
    }
    buf.resize(written);
    return Installer::normalizePath(buf);
}

[[nodiscard]] Installer::Result<std::wstring> createPrivateTempDirectory(
    std::wstring_view prefix)
{
    const bool elevated = Installer::isProcessElevated();
    std::wstring temp_root;
    if (elevated)
    {
        temp_root = getSystemTempDirectory();
    }
    if (temp_root.empty())
    {
        PTRY_ASSIGN(temp_root, getTempDirectory());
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

    DWORD last_err = ERROR_ALREADY_EXISTS;
    std::wstring created;
    for (int attempt = 0; attempt < 8; ++attempt)
    {
        const std::wstring candidate = Installer::joinPath(
            temp_root,
            std::wstring(prefix) + L"-" + Installer::generateUniqueId());
        const std::wstring ext = pmc::fs::toExtendedPath(candidate);
        if (CreateDirectoryW(ext.c_str(), sa_ptr))
        {
            created = candidate;
            break;
        }
        last_err = GetLastError();
        if (last_err != ERROR_ALREADY_EXISTS)
        {
            break;
        }
    }

    if (sd != nullptr)
    {
        LocalFree(sd);
    }

    if (created.empty())
    {
        return Unexpected(
            L"Failed to create private temporary directory: " +
            Installer::formatWin32Error(last_err));
    }
    return created;
}

void scheduleTempSelfDelete(std::wstring_view path)
{
    const std::wstring norm = Installer::normalizePath(path);
    if (norm.empty())
    {
        return;
    }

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
    std::vector<std::wstring> allowed_temps;
    if (auto temp_res = getTempDirectory())
    {
        allowed_temps.push_back(temp_res.value());
    }
    if (const std::wstring sys_temp = getSystemTempDirectory();
        !sys_temp.empty())
    {
        allowed_temps.push_back(sys_temp);
    }
    for (const std::wstring& temp_root : allowed_temps)
    {
        const std::wstring canon_temp = Installer::normalizePath(
            pmc::fs::resolveCanonicalExistingPrefix(temp_root));
        if (pmc::fs::isPathInsideOrdinal(norm, temp_root) ||
            (!canon_norm.empty() && !canon_temp.empty() &&
             pmc::fs::isPathInsideOrdinal(canon_norm, canon_temp)))
        {
            in_temp = true;
            if (!parent.empty() &&
                pmc::fs::isPathInsideOrdinal(parent, temp_root) &&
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
    if (sys_dir.empty())
    {
        if (Installer::isProcessElevated())
        {
            MoveFileExW(ext.c_str(), nullptr, MOVEFILE_DELAY_UNTIL_REBOOT);
        }
        return;
    }

    const std::wstring target_for_cmd = norm.size() >= 240 ? ext : norm;
    const std::wstring dir_for_cmd =
        parent.size() >= 240 ? pmc::fs::toExtendedPath(parent) : parent;
    const std::wstring cmd_exe = Installer::joinPath(sys_dir, L"cmd.exe");
    const std::wstring ping_exe = Installer::joinPath(sys_dir, L"ping.exe");

    // Pass paths through environment variables and invoke cmd.exe with
    // /d /v:off and lpCurrentDirectory = System32 so:
    // - '%', '&', '!', parentheses, and spaces are expanded verbatim once,
    // - DelayedExpansion=1 in the registry cannot expand '!',
    // - unqualified binaries are never searched in %TEMP% / C:\Windows\TEMP.
    const wchar_t* env_target = L"UNINST_SELF_DELETE_TARGET";
    const wchar_t* env_ping = L"UNINST_SELF_DELETE_PING";
    const wchar_t* env_dir = L"UNINST_SELF_DELETE_DIR";
    SetEnvironmentVariableW(env_target, target_for_cmd.c_str());
    SetEnvironmentVariableW(env_ping, ping_exe.c_str());
    if (remove_parent_dir)
    {
        SetEnvironmentVariableW(env_dir, dir_for_cmd.c_str());
    }

    std::wstring cleanup_clause;
    if (remove_parent_dir)
    {
        cleanup_clause =
            L"del /f /q \"%UNINST_SELF_DELETE_DIR%\\orig-*.exe\" 2>nul & "
            L"rd /q \"%UNINST_SELF_DELETE_DIR%\" 2>nul & ";
    }
    std::wstring cmdline =
        Installer::quoteCommandArg(cmd_exe) +
        L" /d /v:off /c \"for /l %i in (1,1,20) do @(del /f /q "
        L"\"%UNINST_SELF_DELETE_TARGET%\" 2>nul & if not exist "
        L"\"%UNINST_SELF_DELETE_TARGET%\" (" +
        cleanup_clause +
        L"exit /b 0) else (\"%UNINST_SELF_DELETE_PING%\" -n 2 127.0.0.1 "
        L">nul))\"";

    STARTUPINFOW si{};
    si.cb = sizeof(si);
    PROCESS_INFORMATION pi{};
    const BOOL started = CreateProcessW(
        cmd_exe.c_str(), cmdline.data(), nullptr, nullptr, FALSE,
        CREATE_NO_WINDOW | DETACHED_PROCESS, nullptr, sys_dir.c_str(), &si,
        &pi);
    SetEnvironmentVariableW(env_target, nullptr);
    SetEnvironmentVariableW(env_ping, nullptr);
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
        writeConsoleLine(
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
        if (!done_event)
        {
            const std::wstring win_err =
                Installer::formatWin32Error(GetLastError());
            err = Installer::formatString(IDS_UNINST_START_WORKER_FAILED,
                                          {win_err});
            break;
        }

        const std::wstring sys_dir = Installer::getSystemDirectoryPath();
        std::wstring cmdline =
            Installer::quoteCommandArg(temp_exe) + L" " +
            Installer::buildUninstallerWorkerArgs(worker_opts);

        STARTUPINFOW si{};
        si.cb = sizeof(si);
        PROCESS_INFORMATION pi{};
        if (!CreateProcessW(temp_exe.c_str(), cmdline.data(), nullptr, nullptr,
                            FALSE, 0, nullptr,
                            sys_dir.empty() ? nullptr : sys_dir.c_str(), &si,
                            &pi))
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
        writeConsoleLine(STD_ERROR_HANDLE, err);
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
    if (!session.m_is_elevated && session.needsElevation())
    {
        writeConsoleLine(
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
        writeConsoleLine(STD_ERROR_HANDLE, res.error());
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

    const std::wstring_view raw_cmdline(GetCommandLineW());
    bool silent = false;
    int init_rc = 1;
    Installer::UninstallerCLIOptions cli;
    std::wstring self_exe;
    std::wstring init_err;

    do
    {
        auto cli_res =
            Installer::parseUninstallerCommandLine(raw_cmdline, &silent);
        if (!cli_res)
        {
            init_err = cli_res.error();
            init_rc = 2;
            break;
        }
        cli = std::move(cli_res).value();
        if (cli.m_show_help)
        {
            printUninstallerUsage();
            return 0;
        }
        silent = cli.m_silent;

        auto self_res = Installer::getCurrentExecutablePath();
        if (!self_res)
        {
            init_err = self_res.error();
            break;
        }
        self_exe = std::move(self_res).value();
    } while (false);

    if (!init_err.empty())
    {
        writeConsoleLine(STD_ERROR_HANDLE, init_err);
        if (!silent)
        {
            Installer::showErrorBox(nullptr, init_err);
        }
        return init_rc;
    }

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
            auto shell_token = Installer::openDesktopShellToken(
                TOKEN_QUERY | TOKEN_IMPERSONATE | TOKEN_DUPLICATE);
            if (shell_token)
            {
                auto shell_roaming = Installer::getKnownFolderPath(
                    FOLDERID_RoamingAppData, false, shell_token.value().get());
                if (shell_roaming)
                {
                    resolved_data = Installer::joinPath(
                        shell_roaming.value(), InstallerConfig::k_app_name);
                }
            }
        }
        if (resolved_data.empty())
        {
            auto data_res = Installer::getUserDataDir();
            if (data_res)
            {
                resolved_data = data_res.value();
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
