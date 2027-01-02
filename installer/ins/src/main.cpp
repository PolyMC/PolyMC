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

void printInstallerUsage()
{
    Installer::writeConsoleLine(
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
        Installer::writeConsoleLine(STD_ERROR_HANDLE, check.m_error_message);
        return 1;
    }
    if (!session.m_is_elevated &&
        (session.m_scope == Installer::InstallScope::Machine ||
         !check.m_writable))
    {
        Installer::writeConsoleLine(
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
        Installer::writeConsoleLine(STD_ERROR_HANDLE, res.error());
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
            Installer::writeConsoleLine(STD_ERROR_HANDLE, launch_res.error());
            return 1;
        }
    }
    return 0;
}

int reportInitError(std::wstring_view err, bool silent, int rc)
{
    Installer::writeConsoleLine(STD_ERROR_HANDLE, err);
    if (!silent)
    {
        Installer::showErrorBox(nullptr, err);
    }
    return rc;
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

    bool silent = false;
    auto cli_res = Installer::parseInstallerCommandLine(GetCommandLineW(),
                                                        &silent);
    if (!cli_res)
    {
        return reportInitError(cli_res.error(), silent, 2);
    }
    session.m_cli = std::move(cli_res).value();
    if (session.m_cli.m_show_help)
    {
        printInstallerUsage();
        return 0;
    }
    silent = session.m_cli.m_silent;

    auto self_res = Installer::getCurrentExecutablePath();
    session.m_self_exe = std::move(self_res).value();

    auto meta_res = Installer::readArchiveMetadata(session.m_self_exe);
    if (!meta_res)
    {
        return reportInitError(meta_res.error(), silent, 1);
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
            return reportInitError(def_res.error(), silent, 1);
        }
        session.m_install_dir = std::move(def_res).value();
    }

    const bool is_existing =
        Installer::hasExistingInstallFiles(session.m_install_dir);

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
