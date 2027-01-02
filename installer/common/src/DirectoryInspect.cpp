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

#include "DirectoryInspect.h"

#include <shlobj.h>

#include <array>
#include <set>

#include <pmc/Path.h>
#include <pmc/WinFileSystem.h>

#include "Config.h"
#include "Registry.h"
#include "ResourceIds.h"
#include "UICommon.h"
#include "WinUtil.h"

namespace Installer
{

namespace
{

constexpr uint32_t k_max_untracked_scan = 256;
constexpr size_t k_max_untracked_samples = 5;

constexpr std::array<std::wstring_view, 8> k_legacy_subdirs = {
    L"generic",
    L"iconengines",
    L"imageformats",
    L"jars",
    L"networkinformation",
    L"platforms",
    L"styles",
    L"tls",
};

[[nodiscard]] bool isLegacyTopLevelDir(std::wstring_view name) noexcept
{
    for (std::wstring_view subdir : k_legacy_subdirs)
    {
        if (equalsIgnoreCase(name, subdir))
        {
            return true;
        }
    }
    return false;
}

[[nodiscard]] bool isLegacyOwnedRelativePath(std::wstring_view rel) noexcept
{
    const size_t slash = rel.find(L'/');
    if (slash == std::wstring_view::npos)
    {
        return equalsIgnoreCase(rel, InstallerConfig::k_binary_name) ||
               equalsIgnoreCase(rel, InstallerConfig::k_cli_binary_name) ||
               equalsIgnoreCase(rel, InstallerConfig::k_uninstaller_name) ||
               equalsIgnoreCase(rel, L"qt.conf") ||
               equalsIgnoreCase(rel, L"legacy-jar-security.properties") ||
               endsWithIgnoreCase(rel, L".dll");
    }
    if (!isLegacyTopLevelDir(rel.substr(0, slash)))
    {
        return false;
    }
    return endsWithIgnoreCase(rel, L".dll") || endsWithIgnoreCase(rel, L".jar");
}

// Validate raw path syntax before GetFullPathNameW can strip trailing dots
// or spaces (e.g. C:\Test\Foo.\App) or hide reserved device segments.
[[nodiscard]] bool hasValidInstallPathSegments(std::wstring_view rawdir) noexcept
{
    const std::wstring_view trimmed = trimAsciiWhitespace(rawdir);
    if (!isAbsoluteDrivePath(trimmed))
    {
        return false;
    }

    std::wstring_view tail = trimmed.substr(3);
    while (!tail.empty() && pmc::isPathSeparator(tail.back()))
    {
        tail.remove_suffix(1);
    }
    return pmc::isStrictRelativePath<wchar_t>(tail, true);
}

[[nodiscard]] bool isFileWritableOrInUse(std::wstring_view path) noexcept
{
    const std::wstring ext = pmc::fs::toExtendedPath(path);
    const DWORD attrs = GetFileAttributesW(ext.c_str());
    if (attrs == INVALID_FILE_ATTRIBUTES ||
        (attrs & FILE_ATTRIBUTE_DIRECTORY) != 0)
    {
        return true;
    }
    UniqueHandle file(CreateFileW(
        ext.c_str(), FILE_WRITE_DATA | DELETE,
        FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr,
        OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL | FILE_FLAG_OPEN_REPARSE_POINT,
        nullptr));
    if (file)
    {
        return true;
    }
    const DWORD err = GetLastError();
    return err == ERROR_SHARING_VIOLATION || err == ERROR_LOCK_VIOLATION ||
           err == ERROR_FILE_NOT_FOUND || err == ERROR_PATH_NOT_FOUND;
}

void recordUntracked(DirectoryInspection& info, std::wstring_view rel)
{
    if (info.m_untracked_count < k_max_untracked_scan)
    {
        ++info.m_untracked_count;
        if (info.m_untracked_samples.size() < k_max_untracked_samples)
        {
            info.m_untracked_samples.emplace_back(rel);
        }
    }
    else
    {
        info.m_untracked_truncated = true;
    }
}

void scanUntrackedEntries(
    std::wstring_view root, std::wstring_view rel,
    const std::set<std::wstring, PathLessIgnoreCase>& tracked, bool legacymode,
    DirectoryInspection& info)
{
    if (info.m_untracked_truncated)
    {
        return;
    }

    const std::wstring dir =
        rel.empty() ? std::wstring(root) : joinPath(root, rel);
    const std::wstring pattern = pmc::fs::toExtendedPath(joinPath(dir, L"*"));

    WIN32_FIND_DATAW fdata{};
    UniqueFind find(FindFirstFileW(pattern.c_str(), &fdata));
    if (!find)
    {
        return;
    }

    do
    {
        const std::wstring_view name(fdata.cFileName);
        if (name == L"." || name == L"..")
        {
            continue;
        }
        const bool is_dir =
            (fdata.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0;
        if (rel.empty() && !is_dir &&
            equalsIgnoreCase(name, InstallerConfig::k_manifest_name))
        {
            continue;
        }

        const std::wstring child_rel =
            rel.empty() ? std::wstring(name)
                        : std::wstring(rel) + L"/" + std::wstring(name);
        const bool is_link = pmc::fs::isFindEntrySurrogateReparsePoint(
            fdata, pmc::fs::toExtendedPath(joinPath(dir, name)));

        if (info.m_has_manifest)
        {
            if (is_dir && !is_link)
            {
                const std::wstring prefix = child_rel + L"/";
                const auto it = tracked.lower_bound(prefix);
                const bool has_tracked_inside =
                    it != tracked.end() && it->size() > prefix.size() &&
                    equalsIgnoreCase(
                        std::wstring_view(*it).substr(0, prefix.size()),
                        prefix);
                if (has_tracked_inside)
                {
                    scanUntrackedEntries(root, child_rel, tracked, false, info);
                    continue;
                }
            }
            else if (tracked.find(child_rel) != tracked.end())
            {
                continue;
            }
            recordUntracked(info, child_rel);
            continue;
        }

        if (legacymode)
        {
            if (is_dir && !is_link && rel.empty() && isLegacyTopLevelDir(name))
            {
                scanUntrackedEntries(root, child_rel, tracked, true, info);
                continue;
            }
            if (!is_dir && isLegacyOwnedRelativePath(child_rel))
            {
                continue;
            }
        }
        recordUntracked(info, child_rel);
    } while (!info.m_untracked_truncated && FindNextFileW(find.get(), &fdata));

    if (!info.m_untracked_truncated && GetLastError() != ERROR_NO_MORE_FILES)
    {
        info.m_untracked_truncated = true;
    }
}

void scanLegacyDirectory(std::wstring_view dir, std::wstring_view rel,
                         std::vector<std::wstring>& out,
                         std::vector<std::wstring>* subdirs)
{
    const std::wstring pattern = pmc::fs::toExtendedPath(joinPath(dir, L"*"));
    WIN32_FIND_DATAW fdata{};
    UniqueFind find(FindFirstFileW(pattern.c_str(), &fdata));
    if (!find)
    {
        return;
    }

    do
    {
        const std::wstring_view name(fdata.cFileName);
        if (name == L"." || name == L"..")
        {
            continue;
        }
        const std::wstring full_disk = joinPath(dir, name);
        if (pmc::fs::isFindEntrySurrogateReparsePoint(
                fdata, pmc::fs::toExtendedPath(full_disk)))
        {
            continue;
        }
        const std::wstring child_rel =
            rel.empty() ? std::wstring(name)
                        : std::wstring(rel) + L"/" + std::wstring(name);
        if ((fdata.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0)
        {
            if (subdirs != nullptr && isLegacyTopLevelDir(name))
            {
                subdirs->push_back(child_rel);
            }
        }
        else if (isLegacyOwnedRelativePath(child_rel))
        {
            out.push_back(child_rel);
        }
    } while (FindNextFileW(find.get(), &fdata));
}

}  // namespace

bool isForbiddenInstallDir(std::wstring_view dir)
{
    const std::wstring norm = normalizePath(dir);
    if (!isAbsoluteDrivePath(norm) || norm.size() <= 3)
    {
        return true;
    }

    const std::wstring canon =
        normalizePath(pmc::fs::resolveCanonicalExistingPrefix(norm));
    const bool check_canon = !canon.empty() && !equalsIgnoreCase(canon, norm);
    if (check_canon && (!isAbsoluteDrivePath(canon) || canon.size() <= 3))
    {
        return true;
    }

    if (auto win_dir = getKnownFolderPath(FOLDERID_Windows))
    {
        const std::wstring_view win = win_dir.value();
        if (pmc::fs::isPathInsideOrdinal(norm, win, true) ||
            (check_canon && pmc::fs::isPathInsideOrdinal(canon, win, true)))
        {
            return true;
        }
    }

    const std::array<GUID, 14> blocked = {
        FOLDERID_ProgramFiles,
        FOLDERID_ProgramFilesX86,
        FOLDERID_ProgramFilesCommon,
        FOLDERID_ProgramFilesCommonX86,
        FOLDERID_ProgramData,
        FOLDERID_LocalAppData,
        FOLDERID_RoamingAppData,
        FOLDERID_UserProgramFiles,
        FOLDERID_UserProfiles,
        FOLDERID_Public,
        FOLDERID_Profile,
        FOLDERID_Desktop,
        FOLDERID_Documents,
        FOLDERID_Downloads,
    };
    for (const GUID& folderid : blocked)
    {
        if (auto known = getKnownFolderPath(folderid))
        {
            const std::wstring_view known_dir = known.value();
            if (equalsIgnoreCase(norm, known_dir) ||
                (check_canon && equalsIgnoreCase(canon, known_dir)))
            {
                return true;
            }
        }
    }
    return false;
}

Result<uint64_t> getFreeDiskSpace(std::wstring_view dir)
{
    const std::wstring probe = findNearestExistingDirectory(dir);
    std::wstring ext = pmc::fs::toExtendedPath(probe);
    if (!ext.empty() && ext.back() != L'\\')
    {
        ext.push_back(L'\\');
    }

    ULARGE_INTEGER available{};
    if (!GetDiskFreeSpaceExW(ext.c_str(), &available, nullptr, nullptr))
    {
        return Unexpected(L"Failed to query free disk space for '" + probe +
                          L"': " + formatWin32Error(GetLastError()));
    }
    return available.QuadPart;
}

bool isDirectoryWritable(std::wstring_view dir)
{
    const std::wstring norm = normalizePath(dir);
    const std::wstring probe_dir = findNearestExistingDirectory(norm);
    if (probe_dir.empty())
    {
        return false;
    }

    const std::wstring ext = pmc::fs::toExtendedPath(probe_dir);
    UniqueHandle handle(CreateFileW(
        ext.c_str(), FILE_ADD_FILE | FILE_ADD_SUBDIRECTORY,
        FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr,
        OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS, nullptr));
    if (!handle.valid())
    {
        return false;
    }

    if (equalsIgnoreCase(probe_dir, norm))
    {
        if (!isFileWritableOrInUse(
                joinPath(norm, InstallerConfig::k_binary_name)) ||
            !isFileWritableOrInUse(
                joinPath(norm, InstallerConfig::k_cli_binary_name)) ||
            !isFileWritableOrInUse(
                joinPath(norm, InstallerConfig::k_manifest_name)))
        {
            return false;
        }
    }
    return true;
}

bool reportProgress(const ProgressSink& sink, std::wstring_view status,
                    int percent)
{
    if (sink.m_callback == nullptr)
    {
        return true;
    }
    OperationProgress prog;
    prog.m_status = std::wstring(status);
    prog.m_percent = percent < 0 ? 0 : (percent > 100 ? 100 : percent);
    return sink.m_callback(sink.m_ctx, prog);
}

std::vector<std::wstring> collectLegacyFiles(std::wstring_view root)
{
    std::vector<std::wstring> out;
    std::vector<std::wstring> subdirs;
    scanLegacyDirectory(root, L"", out, &subdirs);
    for (const std::wstring& sub : subdirs)
    {
        scanLegacyDirectory(joinPath(root, sub), sub, out, nullptr);
    }
    return out;
}

uint32_t countTopLevelEntries(std::wstring_view dir)
{
    const std::wstring pattern = pmc::fs::toExtendedPath(joinPath(dir, L"*"));
    WIN32_FIND_DATAW fdata{};
    UniqueFind find(FindFirstFileW(pattern.c_str(), &fdata));
    if (!find)
    {
        return 0;
    }

    uint32_t count = 0;
    do
    {
        const std::wstring_view name(fdata.cFileName);
        if (name == L"." || name == L"..")
        {
            continue;
        }
        ++count;
    } while (FindNextFileW(find.get(), &fdata));
    return count;
}

void addUniquePath(std::vector<std::wstring>& list, std::wstring_view path)
{
    const std::wstring norm = normalizePath(path);
    for (const std::wstring& existing : list)
    {
        if (equalsIgnoreCase(existing, norm))
        {
            return;
        }
    }
    list.push_back(norm);
}

bool shortcutPointsToExe(std::wstring_view linkpath, std::wstring_view exe)
{
    if (!fileExists(linkpath) || pmc::fs::isReparsePointPath(linkpath))
    {
        return false;
    }
    auto target = readShortcutTarget(linkpath);
    if (!target)
    {
        return false;
    }
    const std::wstring norm_target = normalizePath(target.value());
    const std::wstring norm_exe = normalizePath(exe);
    if (equalsIgnoreCase(norm_target, norm_exe))
    {
        return true;
    }
    const std::wstring canon_target =
        normalizePath(pmc::fs::resolveCanonicalExistingPrefix(norm_target));
    const std::wstring canon_exe =
        normalizePath(pmc::fs::resolveCanonicalExistingPrefix(norm_exe));
    return !canon_target.empty() && !canon_exe.empty() &&
           equalsIgnoreCase(canon_target, canon_exe);
}

bool hasExistingInstallFiles(std::wstring_view dir)
{
    return fileExists(joinPath(dir, InstallerConfig::k_manifest_name)) ||
           fileExists(joinPath(dir, InstallerConfig::k_binary_name)) ||
           fileExists(joinPath(dir, InstallerConfig::k_cli_binary_name));
}

DirectoryInspection inspectInstallDirectory(std::wstring_view dir,
                                            uint64_t requiredbytes,
                                            DWORD excludepid)
{
    DirectoryInspection info;
    info.m_normalized_dir = normalizePath(dir);

    if (info.m_normalized_dir.empty())
    {
        info.m_valid = false;
        info.m_error_message = loadString(IDS_DIR_EMPTY_PATH);
        return info;
    }

    if (isForbiddenInstallDir(info.m_normalized_dir))
    {
        info.m_valid = false;
        info.m_forbidden = true;
        info.m_error_message =
            formatString(IDS_DIR_FORBIDDEN, {InstallerConfig::k_app_name});
        return info;
    }

    if (!hasValidInstallPathSegments(dir))
    {
        info.m_valid = false;
        info.m_error_message = loadString(IDS_DIR_INVALID_PATH);
        return info;
    }

    const std::wstring drive_root = info.m_normalized_dir.substr(0, 3);
    const UINT drive_type = GetDriveTypeW(drive_root.c_str());
    if (drive_type == DRIVE_UNKNOWN || drive_type == DRIVE_NO_ROOT_DIR ||
        !directoryExists(drive_root))
    {
        info.m_valid = false;
        info.m_error_message = loadString(IDS_DIR_DRIVE_MISSING);
        return info;
    }

    if (hasReparsePointInChain(info.m_normalized_dir))
    {
        info.m_valid = false;
        info.m_error_message = loadString(IDS_DIR_REPARSE_POINT);
        return info;
    }

    const DWORD dir_attrs = GetFileAttributesW(
        pmc::fs::toExtendedPath(info.m_normalized_dir).c_str());
    if (dir_attrs != INVALID_FILE_ATTRIBUTES &&
        (dir_attrs & FILE_ATTRIBUTE_DIRECTORY) == 0)
    {
        info.m_valid = false;
        info.m_error_message = loadString(IDS_DIR_IS_FILE);
        return info;
    }

    info.m_exists = dir_attrs != INVALID_FILE_ATTRIBUTES;
    info.m_writable = isDirectoryWritable(info.m_normalized_dir);

    auto space = getFreeDiskSpace(info.m_normalized_dir);
    if (space)
    {
        info.m_has_free_space = true;
        info.m_free_bytes = space.value();
        if (requiredbytes > 0 && info.m_free_bytes < requiredbytes)
        {
            info.m_valid = false;
            const std::wstring req_str = formatByteSize(requiredbytes);
            const std::wstring free_str = formatByteSize(info.m_free_bytes);
            info.m_error_message =
                formatString(IDS_DIR_NO_SPACE, {req_str, free_str});
        }
    }

    if (!info.m_exists)
    {
        return info;
    }

    info.m_has_portable_marker = fileExists(
        joinPath(info.m_normalized_dir, InstallerConfig::k_portable_marker));
    info.m_running_processes =
        findProcessesInDirectory(info.m_normalized_dir, excludepid);

    std::set<std::wstring, PathLessIgnoreCase> tracked;
    auto manifest = readManifestFile(info.m_normalized_dir);
    if (manifest)
    {
        info.m_has_manifest = true;
        info.m_tracked_file_count =
            static_cast<uint32_t>(manifest.value().m_files.size());
        for (const ManifestFile& entry : manifest.value().m_files)
        {
            tracked.insert(toForwardSlashes(entry.m_rel_path));
        }
        info.m_manifest = std::move(manifest).value();
    }
    else
    {
        const bool has_exe =
            fileExists(
                joinPath(info.m_normalized_dir, InstallerConfig::k_binary_name)) ||
            fileExists(joinPath(info.m_normalized_dir,
                                InstallerConfig::k_cli_binary_name));
        const bool has_qt_conf =
            fileExists(joinPath(info.m_normalized_dir, L"qt.conf"));
        const bool has_uninst = fileExists(joinPath(
            info.m_normalized_dir, InstallerConfig::k_uninstaller_name));
        if (has_exe && (has_qt_conf || has_uninst))
        {
            info.m_is_legacy_install = true;
        }
    }

    scanUntrackedEntries(info.m_normalized_dir, L"", tracked,
                         info.m_is_legacy_install, info);
    return info;
}

}  // namespace Installer
