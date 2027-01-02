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

#include "UninstallCLI.h"

#include <cerrno>
#include <cwchar>
#include <vector>

#include "WinUtil.h"

namespace Installer
{

namespace
{

[[nodiscard]] bool parseDword(const std::wstring& text, DWORD& out) noexcept
{
    if (text.empty() || text[0] < L'0' || text[0] > L'9')
    {
        return false;
    }
    errno = 0;
    wchar_t* end = nullptr;
    const unsigned long val = std::wcstoul(text.c_str(), &end, 10);
    if (errno != 0 || end != text.c_str() + text.size())
    {
        return false;
    }
    out = static_cast<DWORD>(val);
    return true;
}

}  // namespace

Result<UninstallerCLIOptions> parseUninstallerCommandLine(
    std::wstring_view cmdline, bool* silentout)
{
    UninstallerCLIOptions opts;
    PTRY_VAR(const std::vector<std::wstring> args,
             splitCommandLineArgv(cmdline));
    std::wstring first_err;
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
        else if (equalsIgnoreCase(arg, L"--remove-data"))
        {
            opts.m_remove_data = true;
        }
        else if (equalsIgnoreCase(arg, L"--worker"))
        {
            if (i + 1 >= args.size() || args[i + 1].empty())
            {
                if (first_err.empty())
                {
                    first_err = L"Missing directory after --worker.";
                }
                if (i + 1 < args.size())
                {
                    ++i;
                }
            }
            else
            {
                opts.m_worker_dir = normalizePath(args[++i]);
            }
        }
        else if (arg.size() >= 9 &&
                 equalsIgnoreCase(arg.substr(0, 9), L"--worker="))
        {
            const std::wstring_view val = arg.substr(9);
            if (val.empty())
            {
                if (first_err.empty())
                {
                    first_err = L"Missing directory after --worker=.";
                }
            }
            else
            {
                opts.m_worker_dir = normalizePath(val);
            }
        }
        else if (equalsIgnoreCase(arg, L"--parent-pid"))
        {
            if (i + 1 >= args.size() ||
                !parseDword(args[++i], opts.m_parent_pid))
            {
                if (first_err.empty())
                {
                    first_err = L"Invalid PID after --parent-pid.";
                }
            }
        }
        else if (arg.size() >= 13 &&
                 equalsIgnoreCase(arg.substr(0, 13), L"--parent-pid="))
        {
            const std::wstring val(arg.substr(13));
            if (!parseDword(val, opts.m_parent_pid) && first_err.empty())
            {
                first_err = L"Invalid PID after --parent-pid=.";
            }
        }
        else if (equalsIgnoreCase(arg, L"--done-event"))
        {
            if (i + 1 >= args.size() || args[i + 1].empty())
            {
                if (first_err.empty())
                {
                    first_err = L"Missing event name after --done-event.";
                }
                if (i + 1 < args.size())
                {
                    ++i;
                }
            }
            else
            {
                opts.m_done_event = args[++i];
            }
        }
        else if (arg.size() >= 13 &&
                 equalsIgnoreCase(arg.substr(0, 13), L"--done-event="))
        {
            const std::wstring_view val = arg.substr(13);
            if (val.empty())
            {
                if (first_err.empty())
                {
                    first_err = L"Missing event name after --done-event=.";
                }
            }
            else
            {
                opts.m_done_event = std::wstring(val);
            }
        }
        else if (equalsIgnoreCase(arg, L"--user-data-dir"))
        {
            if (i + 1 >= args.size() || args[i + 1].empty())
            {
                if (first_err.empty())
                {
                    first_err = L"Missing directory after --user-data-dir.";
                }
                if (i + 1 < args.size())
                {
                    ++i;
                }
            }
            else
            {
                opts.m_user_data_dir = normalizePath(args[++i]);
            }
        }
        else if (arg.size() >= 16 &&
                 equalsIgnoreCase(arg.substr(0, 16), L"--user-data-dir="))
        {
            const std::wstring_view val = arg.substr(16);
            if (val.empty())
            {
                if (first_err.empty())
                {
                    first_err = L"Missing directory after --user-data-dir=.";
                }
            }
            else
            {
                opts.m_user_data_dir = normalizePath(val);
            }
        }
        else if (first_err.empty())
        {
            first_err =
                L"Unknown uninstaller option: '" + std::wstring(arg) + L"'.";
        }
    }
    if (!first_err.empty())
    {
        return Unexpected(std::move(first_err));
    }
    return opts;
}

std::wstring buildUninstallerWorkerArgs(const UninstallerCLIOptions& opts)
{
    std::wstring args;
    if (!opts.m_worker_dir.empty())
    {
        args += L"--worker " + quoteCommandArg(opts.m_worker_dir);
    }
    if (opts.m_parent_pid != 0)
    {
        if (!args.empty())
        {
            args += L" ";
        }
        args += L"--parent-pid " + std::to_wstring(opts.m_parent_pid);
    }
    if (!opts.m_done_event.empty())
    {
        if (!args.empty())
        {
            args += L" ";
        }
        args += L"--done-event " + quoteCommandArg(opts.m_done_event);
    }
    if (opts.m_silent)
    {
        args += L" --silent";
    }
    if (opts.m_elevated)
    {
        args += L" --elevated";
    }
    if (opts.m_scope.has_value())
    {
        args += (*opts.m_scope == InstallScope::Machine) ? L" --all-users"
                                                         : L" --current-user";
    }
    if (opts.m_remove_data)
    {
        args += L" --remove-data";
        if (!opts.m_user_data_dir.empty())
        {
            args += L" --user-data-dir " + quoteCommandArg(opts.m_user_data_dir);
        }
    }
    return args;
}

}  // namespace Installer
