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

#include "ProcessUtil.h"

#include <tlhelp32.h>

#include <utility>

#include <pmc/BitCast.h>

#include "WinUtil.h"

namespace Installer
{

namespace
{

BOOL CALLBACK closeProcessWindowProc(HWND hwnd, LPARAM lparam)
{
    const auto* targets =
        pmc::bitCast<const std::vector<RunningProcess>*>(lparam);
    if (targets == nullptr)
    {
        return FALSE;
    }
    if (!IsWindowVisible(hwnd))
    {
        return TRUE;
    }

    DWORD pid = 0;
    GetWindowThreadProcessId(hwnd, &pid);
    for (const RunningProcess& proc : *targets)
    {
        if (proc.m_pid == pid)
        {
            PostMessageW(hwnd, WM_CLOSE, 0, 0);
            break;
        }
    }
    return TRUE;
}

[[nodiscard]] std::wstring queryProcessPathByHandle(HANDLE proc)
{
    if (proc == nullptr || proc == INVALID_HANDLE_VALUE)
    {
        return {};
    }

    std::wstring buf(MAX_PATH, L'\0');
    for (;;)
    {
        DWORD size = static_cast<DWORD>(buf.size());
        if (QueryFullProcessImageNameW(proc, 0, buf.data(), &size))
        {
            buf.resize(size);
            return normalizePath(buf);
        }
        if (GetLastError() != ERROR_INSUFFICIENT_BUFFER || buf.size() >= 32768)
        {
            return {};
        }
        buf.resize(buf.size() * 2);
    }
}

[[nodiscard]] bool imageMatchesDirectory(std::wstring_view image,
                                         std::wstring_view normdir,
                                         std::wstring_view canondir)
{
    if (image.empty())
    {
        return false;
    }
    if (isPathInside(image, normdir))
    {
        return true;
    }
    return !canondir.empty() && isPathInside(image, canondir);
}

[[nodiscard]] std::vector<UniqueHandle> openMatchingProcessHandles(
    const std::vector<RunningProcess>& procs, DWORD access,
    std::wstring_view normdir, std::wstring_view canondir)
{
    std::vector<UniqueHandle> handles;
    handles.reserve(procs.size());
    for (const RunningProcess& proc : procs)
    {
        UniqueHandle handle(OpenProcess(access, FALSE, proc.m_pid));
        if (!handle)
        {
            continue;
        }
        // Re-verify process image on the opened handle to avoid waiting on or
        // killing an unrelated process after PID reuse.
        const std::wstring live_image = queryProcessPathByHandle(handle.get());
        if (imageMatchesDirectory(live_image, normdir, canondir))
        {
            handles.push_back(std::move(handle));
        }
    }
    return handles;
}

[[nodiscard]] bool waitForAllHandlesUntil(
    const std::vector<UniqueHandle>& handles, ULONGLONG deadline) noexcept
{
    for (const UniqueHandle& handle : handles)
    {
        const ULONGLONG now = GetTickCount64();
        const DWORD remaining =
            now < deadline ? static_cast<DWORD>(deadline - now) : 0u;
        if (WaitForSingleObject(handle.get(), remaining) != WAIT_OBJECT_0)
        {
            return false;
        }
    }
    return true;
}

}  // namespace

std::vector<RunningProcess> findProcessesInDirectory(std::wstring_view dir,
                                                     DWORD excludepid)
{
    std::vector<RunningProcess> matches;
    const std::wstring norm_dir = normalizePath(dir);
    if (norm_dir.empty() || !directoryExists(norm_dir))
    {
        return matches;
    }
    const std::wstring canon_dir =
        normalizePath(pmc::fs::resolveCanonicalExistingPrefix(norm_dir));

    const DWORD self_pid = GetCurrentProcessId();
    UniqueHandle snap(CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0));
    if (!snap)
    {
        return matches;
    }

    PROCESSENTRY32W entry{};
    entry.dwSize = sizeof(entry);
    if (!Process32FirstW(snap.get(), &entry))
    {
        return matches;
    }

    do
    {
        if (entry.th32ProcessID == 0 || entry.th32ProcessID == self_pid ||
            (excludepid != 0 && entry.th32ProcessID == excludepid))
        {
            continue;
        }
        UniqueHandle proc(OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE,
                                      entry.th32ProcessID));
        const std::wstring image = queryProcessPathByHandle(proc.get());
        if (imageMatchesDirectory(image, norm_dir, canon_dir))
        {
            RunningProcess rp;
            rp.m_pid = entry.th32ProcessID;
            rp.m_image_path = image;
            matches.push_back(std::move(rp));
        }
    } while (Process32NextW(snap.get(), &entry));

    return matches;
}

std::vector<RunningProcess> closeProcessesInDirectory(std::wstring_view dir,
                                                      bool forceterminate,
                                                      DWORD timeoutms,
                                                      DWORD excludepid)
{
    const std::wstring norm_dir = normalizePath(dir);
    const std::wstring canon_dir =
        normalizePath(pmc::fs::resolveCanonicalExistingPrefix(norm_dir));

    std::vector<RunningProcess> running =
        findProcessesInDirectory(norm_dir, excludepid);
    if (running.empty())
    {
        return running;
    }

    const ULONGLONG deadline = GetTickCount64() + timeoutms;
    while (!running.empty())
    {
        const std::vector<UniqueHandle> wait_handles =
            openMatchingProcessHandles(
                running, SYNCHRONIZE | PROCESS_QUERY_LIMITED_INFORMATION,
                norm_dir, canon_dir);
        EnumWindows(closeProcessWindowProc, pmc::bitCast<LPARAM>(&running));

        if (wait_handles.empty())
        {
            running = findProcessesInDirectory(norm_dir, excludepid);
            break;
        }

        const bool all_exited = waitForAllHandlesUntil(wait_handles, deadline);
        running = findProcessesInDirectory(norm_dir, excludepid);
        if (!all_exited || GetTickCount64() >= deadline)
        {
            break;
        }
    }

    if (!running.empty() && forceterminate)
    {
        const std::vector<UniqueHandle> term_handles =
            openMatchingProcessHandles(
                running,
                PROCESS_TERMINATE | SYNCHRONIZE |
                    PROCESS_QUERY_LIMITED_INFORMATION,
                norm_dir, canon_dir);
        for (const UniqueHandle& handle : term_handles)
        {
            TerminateProcess(handle.get(), 1);
        }
        if (!term_handles.empty())
        {
            (void)waitForAllHandlesUntil(term_handles,
                                         GetTickCount64() + 2000u);
        }
        running = findProcessesInDirectory(norm_dir, excludepid);
    }
    return running;
}

}  // namespace Installer
