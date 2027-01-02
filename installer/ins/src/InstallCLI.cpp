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

#include "InstallCLI.h"

#include <vector>

#include "WinUtil.h"

namespace Installer
{

Result<InstallerCLIOptions> parseInstallerCommandLine(std::wstring_view cmdline,
                                                      bool* silentout)
{
    InstallerCLIOptions opts;
    PTRY_VAR(const std::vector<std::wstring> args,
             splitCommandLineArgv(cmdline));
    std::wstring first_err;
    // Skip argv[0] (executable path).
    for (size_t i = 1; i < args.size(); ++i)
    {
        const std::wstring_view arg = args[i];
        if (equalsIgnoreCase(arg, L"--help") || equalsIgnoreCase(arg, L"-h"))
        {
            opts.m_show_help = true;
            if (silentout != nullptr)
            {
                *silentout = true;
            }
        }
        else if (equalsIgnoreCase(arg, L"--silent"))
        {
            opts.m_silent = true;
            if (silentout != nullptr)
            {
                *silentout = true;
            }
        }
        else if (equalsIgnoreCase(arg, L"--elevated"))
        {
            opts.m_elevated = true;
        }
        else if (equalsIgnoreCase(arg, L"--all-users"))
        {
            opts.m_scope = InstallScope::Machine;
        }
        else if (equalsIgnoreCase(arg, L"--current-user"))
        {
            opts.m_scope = InstallScope::User;
        }
        else if (equalsIgnoreCase(arg, L"--no-shortcuts"))
        {
            opts.m_start_menu = false;
            opts.m_desktop = false;
        }
        else if (equalsIgnoreCase(arg, L"--start-menu"))
        {
            opts.m_start_menu = true;
        }
        else if (equalsIgnoreCase(arg, L"--no-start-menu"))
        {
            opts.m_start_menu = false;
        }
        else if (equalsIgnoreCase(arg, L"--desktop"))
        {
            opts.m_desktop = true;
        }
        else if (equalsIgnoreCase(arg, L"--no-desktop"))
        {
            opts.m_desktop = false;
        }
        else if (equalsIgnoreCase(arg, L"--no-uninstaller"))
        {
            opts.m_no_uninstaller = true;
        }
        else if (equalsIgnoreCase(arg, L"--launch"))
        {
            opts.m_launch_after = true;
        }
        else if (equalsIgnoreCase(arg, L"--dir"))
        {
            if (i + 1 >= args.size() || args[i + 1].empty())
            {
                if (first_err.empty())
                {
                    first_err = L"Missing path argument after --dir.";
                }
                if (i + 1 < args.size())
                {
                    ++i;
                }
            }
            else
            {
                opts.m_install_dir = args[++i];
            }
        }
        else if (arg.size() >= 6 &&
                 equalsIgnoreCase(arg.substr(0, 6), L"--dir="))
        {
            const std::wstring_view val = arg.substr(6);
            if (val.empty())
            {
                if (first_err.empty())
                {
                    first_err = L"Missing path argument after --dir=.";
                }
            }
            else
            {
                opts.m_install_dir = std::wstring(val);
            }
        }
        else if (first_err.empty())
        {
            first_err =
                L"Unknown installer option: '" + std::wstring(arg) + L"'.";
        }
    }
    if (!first_err.empty())
    {
        return Unexpected(std::move(first_err));
    }
    return opts;
}

std::wstring buildInstallerRelaunchArgs(const InstallerCLIOptions& opts)
{
    std::wstring args = L"--elevated";
    if (opts.m_silent)
    {
        args += L" --silent";
    }
    if (opts.m_scope.has_value())
    {
        args += (*opts.m_scope == InstallScope::Machine) ? L" --all-users"
                                                         : L" --current-user";
    }
    if (opts.m_start_menu.has_value())
    {
        args += *opts.m_start_menu ? L" --start-menu" : L" --no-start-menu";
    }
    if (opts.m_desktop.has_value())
    {
        args += *opts.m_desktop ? L" --desktop" : L" --no-desktop";
    }
    if (opts.m_no_uninstaller)
    {
        args += L" --no-uninstaller";
    }
    if (opts.m_launch_after)
    {
        args += L" --launch";
    }
    if (!opts.m_install_dir.empty())
    {
        args += L" --dir " + quoteCommandArg(opts.m_install_dir);
    }
    return args;
}

}  // namespace Installer
