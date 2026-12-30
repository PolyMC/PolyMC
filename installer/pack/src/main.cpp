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

#include <cstdio>
#include <string>
#include <string_view>

#include "Archive.h"
#include "Config.h"
#include "WinUtil.h"

namespace
{

void printUsage(const wchar_t* prog)
{
    const std::wstring fallback =
        std::wstring(InstallerConfig::k_binary_stem) + L"-pack";
    const wchar_t* name =
        (prog != nullptr && prog[0] != L'\0') ? prog : fallback.c_str();
    std::fwprintf(
        stderr,
        L"Usage: %ls --input <dir> --output <setup.exe> "
        L"[--stub <installer-stub.exe>] [--uninstaller <uninstall.exe>]\n",
        name);
}

}  // namespace

int wmain(int argc, wchar_t** argv)
{
    Installer::hardenDllSearchOrder();
    const wchar_t* prog = (argc > 0 && argv != nullptr) ? argv[0] : nullptr;
    Installer::PackRequest req;

    for (int i = 1; i < argc; ++i)
    {
        const std::wstring_view arg(argv[i]);
        if (Installer::equalsIgnoreCase(arg, L"--stub") && i + 1 < argc)
        {
            req.m_stub_exe = argv[++i];
        }
        else if (Installer::equalsIgnoreCase(arg, L"--uninstaller") &&
                 i + 1 < argc)
        {
            req.m_uninstaller_exe = argv[++i];
        }
        else if (Installer::equalsIgnoreCase(arg, L"--input") && i + 1 < argc)
        {
            req.m_input_dir = argv[++i];
        }
        else if (Installer::equalsIgnoreCase(arg, L"--output") && i + 1 < argc)
        {
            req.m_output_exe = argv[++i];
        }
        else if (Installer::equalsIgnoreCase(arg, L"--help") ||
                 Installer::equalsIgnoreCase(arg, L"-h"))
        {
            printUsage(prog);
            return 0;
        }
        else
        {
            std::fwprintf(stderr, L"Unknown or incomplete argument: %ls\n",
                          argv[i]);
            printUsage(prog);
            return 1;
        }
    }

    if (req.m_input_dir.empty() || req.m_output_exe.empty())
    {
        printUsage(prog);
        return 1;
    }

    auto res = Installer::packArchive(req);
    if (!res)
    {
        std::fwprintf(stderr, L"Error: %ls\n", res.error().c_str());
        return 1;
    }

    const Installer::PackStats& stats = res.value();
    const double ratio =
        stats.m_uncompressed_bytes > 0
            ? (100.0 * static_cast<double>(stats.m_compressed_bytes)) /
                  static_cast<double>(stats.m_uncompressed_bytes)
            : 100.0;
    std::wprintf(L"Packed %u files (%ls -> %ls, %.1f%%), output %ls: %ls\n",
                 stats.m_file_count,
                 Installer::formatByteSize(stats.m_uncompressed_bytes).c_str(),
                 Installer::formatByteSize(stats.m_compressed_bytes).c_str(),
                 ratio, req.m_output_exe.c_str(),
                 Installer::formatByteSize(stats.m_output_bytes).c_str());
    return 0;
}
