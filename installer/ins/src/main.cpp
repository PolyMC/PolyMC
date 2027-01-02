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

#include <cstdio>
#include <string>
#include <utility>

#include "Archive.h"
#include "Config.h"
#include "DirectoryInspect.h"
#include "InstallCLI.h"
#include "InstallEngine.h"
#include "InstallerWindow.h"
#include "Registry.h"
#include "UICommon.h"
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

void printInstallerUsage()
{
    writeConsoleLine(
        STD_OUTPUT_HANDLE,
        L"Usage: setup.exe [--silent] [--all-users | --current-user] "
        L"[--dir <path>] [--start-menu | --no-start-menu] "
        L"[--desktop | --no-desktop] [--no-shortcuts] [--no-uninstaller] "
        L"[--launch] [--help]");
}

[[nodiscard]] int runSilentInstall(const Installer::InstallerSession& session)
{
    const Installer::DirectoryInspection check =
        Installer::inspectInstallDirectory(
            session.m_install_dir, session.m_archive.m_total_uncompressed);
    if (!check.m_valid)
    {
        writeConsoleLine(STD_ERROR_HANDLE, check.m_error_message);
        return 1;
    }
    if (!session.m_is_elevated &&
        (session.m_scope == Installer::InstallScope::Machine ||
         !check.m_writable))
    {
        writeConsoleLine(
            STD_ERROR_HANDLE,
            L"Administrator privileges are required for this installation.");
        return 3;
    }

    Installer::InstallPlan plan;
    plan.m_archive_path = session.m_self_exe;
    plan.m_install_dir = check.m_normalized_dir;
    plan.m_scope = session.m_scope;
    plan.m_create_start_menu = session.m_start_menu;
    plan.m_create_desktop = session.m_desktop;
    plan.m_create_uninstaller = session.m_create_uninstaller;
    plan.m_force_close_running = true;

    Installer::ProgressSink sink;
    auto res = Installer::performInstall(plan, sink);
    if (!res)
    {
        writeConsoleLine(STD_ERROR_HANDLE, res.error());
        return 1;
    }

    if (session.m_cli.m_launch_after)
    {
        const std::wstring exe = Installer::joinPath(
            plan.m_install_dir, InstallerConfig::k_binary_name);
        if (auto launch_res =
                Installer::launchApplicationDeElevated(exe, plan.m_install_dir);
            !launch_res)
        {
            writeConsoleLine(STD_ERROR_HANDLE, launch_res.error());
            return 1;
        }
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

    Installer::InstallerSession session;
    session.m_is_elevated = Installer::isProcessElevated();

    const std::wstring_view raw_cmdline(GetCommandLineW());
    bool silent = false;
    int init_rc = 1;
    std::wstring init_err;

    do
    {
        auto cli_res =
            Installer::parseInstallerCommandLine(raw_cmdline, &silent);
        if (!cli_res)
        {
            init_err = cli_res.error();
            init_rc = 2;
            break;
        }
        session.m_cli = std::move(cli_res).value();
        if (session.m_cli.m_show_help)
        {
            printInstallerUsage();
            return 0;
        }
        silent = session.m_cli.m_silent;

        auto self_res = Installer::getCurrentExecutablePath();
        if (!self_res)
        {
            init_err = self_res.error();
            break;
        }
        session.m_self_exe = std::move(self_res).value();

        auto meta_res = Installer::readArchiveMetadata(session.m_self_exe);
        if (!meta_res)
        {
            init_err = meta_res.error();
            break;
        }
        session.m_archive = std::move(meta_res).value();

        session.m_existing_user =
            Installer::findExistingInstall(Installer::InstallScope::User);
        session.m_existing_machine =
            Installer::findExistingInstall(Installer::InstallScope::Machine);

        if (session.m_cli.m_scope.has_value())
        {
            session.m_scope = *session.m_cli.m_scope;
        }
        else if (session.m_existing_machine.has_value() &&
                 !session.m_existing_user.has_value())
        {
            session.m_scope = Installer::InstallScope::Machine;
        }
        else
        {
            session.m_scope = Installer::InstallScope::User;
        }

        if (!session.m_cli.m_install_dir.empty())
        {
            session.m_install_dir = session.m_cli.m_install_dir;
            session.m_custom_dir_edited = true;
        }
        else if (session.m_scope == Installer::InstallScope::Machine &&
                 session.m_existing_machine.has_value())
        {
            session.m_install_dir = *session.m_existing_machine;
        }
        else if (session.m_scope == Installer::InstallScope::User &&
                 session.m_existing_user.has_value())
        {
            session.m_install_dir = *session.m_existing_user;
        }
        else
        {
            auto def_res = Installer::getDefaultInstallDir(session.m_scope);
            if (!def_res)
            {
                init_err = def_res.error();
                break;
            }
            session.m_install_dir = std::move(def_res).value();
        }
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

    const bool is_existing =
        Installer::fileExists(Installer::joinPath(
            session.m_install_dir, InstallerConfig::k_binary_name)) ||
        Installer::fileExists(Installer::joinPath(
            session.m_install_dir, InstallerConfig::k_cli_binary_name)) ||
        Installer::fileExists(Installer::joinPath(
            session.m_install_dir, InstallerConfig::k_manifest_name));

    session.m_start_menu = session.m_cli.m_start_menu.value_or(!is_existing);
    session.m_desktop = session.m_cli.m_desktop.value_or(false);
    session.m_create_uninstaller = !session.m_cli.m_no_uninstaller;
    session.m_launch_after =
        session.m_cli.m_silent ? session.m_cli.m_launch_after : true;

    const HRESULT com_hr = CoInitializeEx(
        nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
    const int rc = session.m_cli.m_silent
                       ? runSilentInstall(session)
                       : Installer::runInstallerWindow(instance, showcmd,
                                                       session);
    if (SUCCEEDED(com_hr))
    {
        CoUninitialize();
    }
    return rc;
}
