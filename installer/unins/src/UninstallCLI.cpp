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

[[nodiscard]] bool matchValueOption(const std::vector<std::wstring>& args,
                                    size_t& idx, std::wstring_view name,
                                    std::wstring& out, std::wstring& err)
{
    const std::wstring_view arg = args[idx];
    if (equalsIgnoreCase(arg, name))
    {
        if (idx + 1 >= args.size() || args[idx + 1].empty())
        {
            if (err.empty())
            {
                err = L"Missing value after " + std::wstring(name) + L".";
            }
            if (idx + 1 < args.size())
            {
                ++idx;
            }
            return true;
        }
        out = args[++idx];
        return true;
    }
    if (arg.size() > name.size() && arg[name.size()] == L'=' &&
        equalsIgnoreCase(arg.substr(0, name.size()), name))
    {
        const std::wstring_view val = arg.substr(name.size() + 1);
        if (val.empty())
        {
            if (err.empty())
            {
                err = L"Missing value after " + std::wstring(name) + L"=.";
            }
        }
        else
        {
            out = std::wstring(val);
        }
        return true;
    }
    return false;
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
        std::wstring opt_val;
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
        else if (matchValueOption(args, i, L"--worker", opt_val, first_err))
        {
            if (!opt_val.empty())
            {
                opts.m_worker_dir = normalizePath(opt_val);
            }
        }
        else if (matchValueOption(args, i, L"--parent-pid", opt_val, first_err))
        {
            if (!opt_val.empty() && !parseDword(opt_val, opts.m_parent_pid) &&
                first_err.empty())
            {
                first_err = L"Invalid PID after --parent-pid.";
            }
        }
        else if (matchValueOption(args, i, L"--done-event", opt_val, first_err))
        {
            if (!opt_val.empty())
            {
                opts.m_done_event = std::move(opt_val);
            }
        }
        else if (matchValueOption(args, i, L"--user-data-dir", opt_val,
                                  first_err))
        {
            if (!opt_val.empty())
            {
                opts.m_user_data_dir = normalizePath(opt_val);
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

[[nodiscard]] bool matchValueOption(const std::vector<std::wstring>& args,
                                    size_t& idx, std::wstring_view name,
                                    std::wstring& out, std::wstring& err)
{
    const std::wstring_view arg = args[idx];
    if (equalsIgnoreCase(arg, name))
    {
        if (idx + 1 >= args.size() || args[idx + 1].empty())
        {
            if (err.empty())
            {
                err = L"Missing value after " + std::wstring(name) + L".";
            }
            if (idx + 1 < args.size())
            {
                ++idx;
            }
            return true;
        }
        out = args[++idx];
        return true;
    }
    if (arg.size() > name.size() && arg[name.size()] == L'=' &&
        equalsIgnoreCase(arg.substr(0, name.size()), name))
    {
        const std::wstring_view val = arg.substr(name.size() + 1);
        if (val.empty())
        {
            if (err.empty())
            {
                err = L"Missing value after " + std::wstring(name) + L"=.";
            }
        }
        else
        {
            out = std::wstring(val);
        }
        return true;
    }
    return false;
}

}  // namespace Installer
