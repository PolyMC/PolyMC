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

#include <pmc/WinFileSystem.h>

#ifdef _WIN32

#include <algorithm>
#include <climits>
#include <cwchar>
#include <utility>
#include <vector>

#include <pmc/Path.h>
#include <pmc/WinHandle.h>

namespace pmc::fs
{

namespace
{

struct DeleteFrame
{
    std::wstring m_path;
    DWORD m_attrs = 0;
    bool m_surrogate = false;
    bool m_expanded = false;
};

[[nodiscard]] bool isNotFoundError(DWORD err) noexcept
{
    return err == ERROR_FILE_NOT_FOUND || err == ERROR_PATH_NOT_FOUND;
}

[[nodiscard]] bool isRetryableDeleteError(DWORD err, bool isdir,
                                          bool surrogate) noexcept
{
    if (surrogate)
    {
        return false;
    }
    return err == ERROR_SHARING_VIOLATION || err == ERROR_LOCK_VIOLATION ||
           err == ERROR_ACCESS_DENIED || (isdir && err == ERROR_DIR_NOT_EMPTY);
}

void recordFirstError(DWORD* out, DWORD err) noexcept
{
    if (out != nullptr && *out == ERROR_SUCCESS)
    {
        *out = err;
    }
}

[[nodiscard]] std::wstring callGetLongPathName(std::wstring_view extpath)
{
    const std::wstring wide(extpath);
    const DWORD needed = GetLongPathNameW(wide.c_str(), nullptr, 0);
    if (needed == 0)
    {
        return {};
    }
    std::wstring buf(needed, L'\0');
    const DWORD written = GetLongPathNameW(wide.c_str(), buf.data(), needed);
    if (written == 0 || written >= needed)
    {
        return {};
    }
    buf.resize(written);
    return stripExtendedPrefix(buf);
}

[[nodiscard]] bool expandDeleteFrame(const std::wstring& parentdir,
                                     std::vector<DeleteFrame>& stack,
                                     DWORD* error) noexcept
{
    std::wstring pattern = parentdir;
    if (!pattern.empty() && pattern.back() != L'\\')
    {
        pattern.push_back(L'\\');
    }
    pattern.push_back(L'*');

    WIN32_FIND_DATAW data{};
    UniqueFind find(FindFirstFileExW(pattern.c_str(), FindExInfoBasic, &data,
                                     FindExSearchNameMatch, nullptr,
                                     FIND_FIRST_EX_LARGE_FETCH));
    if (!find)
    {
        const DWORD find_error = GetLastError();
        if (!isNotFoundError(find_error) && find_error != ERROR_NO_MORE_FILES)
        {
            recordFirstError(error, find_error);
            return false;
        }
        return true;
    }

    do
    {
        if (std::wcscmp(data.cFileName, L".") == 0 ||
            std::wcscmp(data.cFileName, L"..") == 0)
        {
            continue;
        }

        std::wstring child = parentdir;
        if (!child.empty() && child.back() != L'\\')
        {
            child.push_back(L'\\');
        }
        child.append(data.cFileName);

        const bool child_surrogate =
            isFindEntrySurrogateReparsePoint(data, child);
        stack.push_back(DeleteFrame{std::move(child), data.dwFileAttributes,
                                    child_surrogate, false});
    } while (FindNextFileW(find.get(), &data));

    const DWORD next_error = GetLastError();
    if (next_error != ERROR_NO_MORE_FILES)
    {
        recordFirstError(error, next_error);
        return false;
    }
    return true;
}

[[nodiscard]] bool deleteTreeNoFollow(const std::wstring& path, DWORD attrs,
                                      bool surrogate, DWORD* error) noexcept
{
    std::vector<DeleteFrame> stack;
    stack.push_back(DeleteFrame{path, attrs, surrogate, false});

    bool ok = true;
    while (!stack.empty())
    {
        DeleteFrame& top = stack.back();
        if (!top.m_expanded && (top.m_attrs & FILE_ATTRIBUTE_DIRECTORY) != 0 &&
            !top.m_surrogate)
        {
            top.m_expanded = true;
            const std::wstring parent_dir = top.m_path;
            if (!expandDeleteFrame(parent_dir, stack, error))
            {
                ok = false;
            }
            continue;
        }

        DeleteFrame frame = std::move(stack.back());
        stack.pop_back();
        if (!removeEntry(frame.m_path, frame.m_attrs, frame.m_surrogate, 8, 10,
                         error))
        {
            ok = false;
        }
    }
    return ok;
}

[[nodiscard]] bool deleteTargetNoFollow(std::wstring_view path, bool recursive,
                                        int maxattempts, DWORD retrydelay,
                                        DWORD* error) noexcept
{
    if (error != nullptr)
    {
        *error = ERROR_SUCCESS;
    }
    if (path.empty())
    {
        return true;
    }

    const std::wstring wide(path);
    const DWORD attrs = GetFileAttributesW(wide.c_str());
    if (attrs == INVALID_FILE_ATTRIBUTES)
    {
        const DWORD attr_error = GetLastError();
        if (isNotFoundError(attr_error))
        {
            return true;
        }
        if (error != nullptr)
        {
            *error = attr_error;
        }
        return false;
    }

    const bool surrogate = (attrs & FILE_ATTRIBUTE_REPARSE_POINT) != 0 &&
                           isNameSurrogateReparsePoint(wide);
    if (recursive)
    {
        return deleteTreeNoFollow(wide, attrs, surrogate, error);
    }
    return removeEntry(wide, attrs, surrogate, maxattempts, retrydelay, error);
}

}  // namespace

int compareIgnoreCase(std::wstring_view lhs, std::wstring_view rhs) noexcept
{
    if (lhs.empty() && rhs.empty())
    {
        return 0;
    }
    if (lhs.size() > static_cast<size_t>(INT_MAX) ||
        rhs.size() > static_cast<size_t>(INT_MAX))
    {
        return lhs < rhs ? -1 : (lhs > rhs ? 1 : 0);
    }
    const int cmp = CompareStringOrdinal(
        lhs.empty() ? L"" : lhs.data(), static_cast<int>(lhs.size()),
        rhs.empty() ? L"" : rhs.data(), static_cast<int>(rhs.size()), TRUE);
    if (cmp == CSTR_LESS_THAN)
    {
        return -1;
    }
    if (cmp == CSTR_GREATER_THAN)
    {
        return 1;
    }
    return 0;
}

bool equalsIgnoreCase(std::wstring_view lhs, std::wstring_view rhs) noexcept
{
    return lhs.size() == rhs.size() && compareIgnoreCase(lhs, rhs) == 0;
}

bool endsWithIgnoreCase(std::wstring_view text,
                        std::wstring_view suffix) noexcept
{
    return text.size() >= suffix.size() &&
           equalsIgnoreCase(text.substr(text.size() - suffix.size()), suffix);
}

std::wstring getFullPathName(std::wstring_view path)
{
    if (path.empty())
    {
        return {};
    }
    const std::wstring wide(path);
    const DWORD needed = GetFullPathNameW(wide.c_str(), 0, nullptr, nullptr);
    if (needed == 0)
    {
        return wide;
    }
    std::wstring full(needed, L'\0');
    const DWORD written =
        GetFullPathNameW(wide.c_str(), needed, full.data(), nullptr);
    if (written == 0 || written >= needed)
    {
        return wide;
    }
    full.resize(written);
    return full;
}

std::wstring toExtendedPath(std::wstring_view path)
{
    if (path.empty())
    {
        return {};
    }

    std::wstring native(path);
    std::replace(native.begin(), native.end(), L'/', L'\\');
    if (native.starts_with(L"\\\\?\\") || native.starts_with(L"\\\\.\\"))
    {
        return native;
    }

    native = getFullPathName(native);
    while (native.size() > 3 && native.back() == L'\\')
    {
        native.pop_back();
    }
    if (native.starts_with(L"\\\\"))
    {
        return L"\\\\?\\UNC\\" + native.substr(2);
    }
    if (native.size() >= 3 && native[1] == L':' && native[2] == L'\\')
    {
        return L"\\\\?\\" + native;
    }
    return native;
}

std::wstring stripExtendedPrefix(std::wstring_view path)
{
    if (path.size() >= 8 &&
        equalsIgnoreCase(path.substr(0, 8), L"\\\\?\\UNC\\"))
    {
        return L"\\\\" + std::wstring(path.substr(8));
    }
    if (path.size() >= 6 && path.starts_with(L"\\\\?\\") && path[5] == L':')
    {
        return std::wstring(path.substr(4));
    }
    return std::wstring(path);
}

std::wstring parentDirectory(std::wstring_view path)
{
    if (path.empty())
    {
        return {};
    }
    if (path.size() <= 3 && path.size() >= 2 && path[1] == L':')
    {
        return {};
    }
    if (path.starts_with(L"\\\\"))
    {
        const size_t share_sep = path.find(L'\\', 2);
        if (share_sep == std::wstring_view::npos)
        {
            return {};
        }
        const size_t sub_sep = path.find(L'\\', share_sep + 1);
        if (sub_sep == std::wstring_view::npos)
        {
            return {};
        }
        const size_t last = path.find_last_of(L'\\');
        return std::wstring(path.substr(0, last));
    }
    const size_t pos = path.find_last_of(L'\\');
    if (pos == std::wstring_view::npos)
    {
        return {};
    }
    if (pos == 2 && path.size() >= 3 && path[1] == L':')
    {
        return std::wstring(path.substr(0, 3));
    }
    return std::wstring(path.substr(0, pos));
}

bool isPathInsideOrdinal(std::wstring_view child, std::wstring_view root,
                         bool allowequal) noexcept
{
    if (child.empty() || root.empty())
    {
        return false;
    }
    if (equalsIgnoreCase(child, root))
    {
        return allowequal;
    }
    if (child.size() <= root.size())
    {
        return false;
    }

    const bool root_has_sep = isPathSeparator(root.back());
    const size_t prefix_len = root.size();
    if (!root_has_sep)
    {
        if (child.size() <= prefix_len + 1 ||
            !isPathSeparator(child[prefix_len]))
        {
            return false;
        }
    }
    if (!equalsIgnoreCase(child.substr(0, prefix_len), root))
    {
        return false;
    }

    const size_t rel_start = root_has_sep ? prefix_len : prefix_len + 1;
    const std::wstring_view rel = child.substr(rel_start);
    return isSafeRelativePath(rel);
}

std::wstring getFinalPathByHandle(HANDLE handle, bool allownt)
{
    if (handle == nullptr || handle == INVALID_HANDLE_VALUE)
    {
        return {};
    }

    DWORD name_kind = VOLUME_NAME_DOS;
    std::wstring buf(MAX_PATH, L'\0');
    DWORD len = 0;
    while (true)
    {
        const DWORD cap = static_cast<DWORD>(buf.size());
        len = GetFinalPathNameByHandleW(handle, buf.data(), cap,
                                        FILE_NAME_NORMALIZED | name_kind);
        if (len == 0)
        {
            if (allownt && GetLastError() == ERROR_PATH_NOT_FOUND &&
                name_kind == VOLUME_NAME_DOS)
            {
                // Volume has no DOS drive letter (e.g. RAM disk, virtual
                // mount, or volume-GUID mount); fall back to NT namespace.
                name_kind = VOLUME_NAME_NT;
                continue;
            }
            return {};
        }
        if (len < cap)
        {
            break;
        }
        buf.resize(static_cast<size_t>(len) + 1);
    }
    buf.resize(len);
    if (name_kind == VOLUME_NAME_NT)
    {
        return L"\\\\?\\GLOBALROOT" + buf;
    }
    return stripExtendedPrefix(buf);
}

std::wstring resolveExistingPath(std::wstring_view path, bool allownt)
{
    if (path.empty())
    {
        return {};
    }
    const std::wstring ext = toExtendedPath(path);
    // Open without FILE_FLAG_OPEN_REPARSE_POINT and with desiredAccess = 0 so
    // the kernel resolves symlinks, NTFS junctions, mount points, SUBST drives,
    // and 8.3 names even when the file is locked exclusively.
    UniqueHandle handle(CreateFileW(
        ext.c_str(), 0,
        FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr,
        OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS, nullptr));
    if (!handle)
    {
        return {};
    }
    return getFinalPathByHandle(handle.get(), allownt);
}

std::wstring resolveCanonicalExistingPrefix(std::wstring_view path,
                                            bool allownt)
{
    if (path.empty())
    {
        return {};
    }

    std::wstring probe(path);
    std::replace(probe.begin(), probe.end(), L'/', L'\\');
    while (probe.size() > 3 && probe.back() == L'\\')
    {
        probe.pop_back();
    }

    std::wstring tail;
    while (!probe.empty())
    {
        const std::wstring ext = toExtendedPath(probe);
        if (GetFileAttributesW(ext.c_str()) != INVALID_FILE_ATTRIBUTES ||
            GetLastError() == ERROR_SHARING_VIOLATION)
        {
            std::wstring resolved = resolveExistingPath(ext, allownt);
            if (resolved.empty())
            {
                resolved = callGetLongPathName(ext);
            }
            if (!resolved.empty())
            {
                while (resolved.size() > 3 && resolved.back() == L'\\')
                {
                    resolved.pop_back();
                }
                if (tail.empty())
                {
                    return resolved;
                }
                if (resolved.back() != L'\\')
                {
                    resolved.push_back(L'\\');
                }
                resolved.append(tail);
                return resolved;
            }
            break;
        }

        const std::wstring next = parentDirectory(probe);
        if (next.empty() || equalsIgnoreCase(next, probe))
        {
            break;
        }
        const size_t sep = probe.find_last_of(L'\\');
        if (sep == std::wstring::npos || sep + 1 >= probe.size())
        {
            break;
        }
        const std::wstring_view seg = std::wstring_view(probe).substr(sep + 1);
        tail = tail.empty() ? std::wstring(seg)
                            : std::wstring(seg) + L"\\" + tail;
        probe = next;
    }
    return std::wstring(path);
}

bool isNameSurrogateReparsePoint(std::wstring_view path) noexcept
{
    const std::wstring wide(path);
    UniqueHandle handle(CreateFileW(
        wide.c_str(), FILE_READ_ATTRIBUTES,
        FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr,
        OPEN_EXISTING,
        FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OPEN_REPARSE_POINT, nullptr));
    if (!handle)
    {
        return true;
    }

    FILE_ATTRIBUTE_TAG_INFO info{};
    const BOOL ok = GetFileInformationByHandleEx(
        handle.get(), FileAttributeTagInfo, &info, sizeof(info));
    if (!ok)
    {
        return true;
    }

    return (info.FileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) != 0 &&
           IsReparseTagNameSurrogate(info.ReparseTag);
}

bool isReparsePointPath(std::wstring_view path) noexcept
{
    if (path.empty())
    {
        return false;
    }
    const std::wstring ext = toExtendedPath(path);
    const DWORD attrs = GetFileAttributesW(ext.c_str());
    if (attrs == INVALID_FILE_ATTRIBUTES ||
        (attrs & FILE_ATTRIBUTE_REPARSE_POINT) == 0)
    {
        return false;
    }
    return isNameSurrogateReparsePoint(ext);
}

bool isFindEntrySurrogateReparsePoint(const WIN32_FIND_DATAW& data,
                                      std::wstring_view extpath) noexcept
{
    if ((data.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) == 0)
    {
        return false;
    }
    if (data.dwReserved0 != 0)
    {
        return IsReparseTagNameSurrogate(data.dwReserved0);
    }
    return isNameSurrogateReparsePoint(extpath);
}

bool removeEntry(std::wstring_view path, DWORD attrs, bool surrogate,
                 int maxattempts, DWORD retrydelay, DWORD* error) noexcept
{
    const std::wstring wide(path);
    const bool is_dir = (attrs & FILE_ATTRIBUTE_DIRECTORY) != 0;
    const int attempts = (!surrogate && maxattempts > 0) ? maxattempts : 1;

    DWORD last_error = ERROR_SUCCESS;
    for (int attempt = 0; attempt < attempts; ++attempt)
    {
        if (attempt > 0)
        {
            Sleep(retrydelay);
        }

#ifdef FILE_DISPOSITION_FLAG_IGNORE_READONLY_ATTRIBUTE
        // Prefer POSIX-semantics delete + ignore-readonly (Windows 10 1903+):
        // unlinks immediately even while AV/indexers hold shared read handles
        // and never follows reparse points.
        UniqueHandle handle(CreateFileW(
            wide.c_str(), DELETE,
            FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr,
            OPEN_EXISTING,
            FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OPEN_REPARSE_POINT,
            nullptr));
        if (handle)
        {
            FILE_DISPOSITION_INFO_EX info_ex{
                FILE_DISPOSITION_FLAG_DELETE |
                FILE_DISPOSITION_FLAG_POSIX_SEMANTICS |
                FILE_DISPOSITION_FLAG_IGNORE_READONLY_ATTRIBUTE};
            const BOOL ok = SetFileInformationByHandle(
                handle.get(), FileDispositionInfoEx, &info_ex, sizeof(info_ex));
            last_error = ok ? ERROR_SUCCESS : GetLastError();
            handle.reset();
            if (ok || isNotFoundError(last_error))
            {
                return true;
            }
            const bool readonly_fallback =
                last_error == ERROR_ACCESS_DENIED &&
                (attrs & FILE_ATTRIBUTE_READONLY) != 0 && !surrogate;
            if (!readonly_fallback &&
                last_error != ERROR_INVALID_PARAMETER &&
                last_error != ERROR_INVALID_FUNCTION &&
                last_error != ERROR_NOT_SUPPORTED)
            {
                if (isRetryableDeleteError(last_error, is_dir, surrogate))
                {
                    continue;
                }
                break;
            }
        }
        else
        {
            last_error = GetLastError();
            if (isNotFoundError(last_error))
            {
                return true;
            }
        }
#endif

        if ((attrs & FILE_ATTRIBUTE_READONLY) != 0 && !surrogate)
        {
            SetFileAttributesW(wide.c_str(), attrs & ~FILE_ATTRIBUTE_READONLY);
        }

        const BOOL removed =
            is_dir ? RemoveDirectoryW(wide.c_str()) : DeleteFileW(wide.c_str());
        if (removed)
        {
            return true;
        }
        last_error = GetLastError();
        if (isNotFoundError(last_error))
        {
            return true;
        }
        if (!isRetryableDeleteError(last_error, is_dir, surrogate))
        {
            break;
        }
    }

    recordFirstError(error, last_error);
    return false;
}

bool deleteEntryNoFollow(std::wstring_view path, int maxattempts,
                         DWORD retrydelay, DWORD* error) noexcept
{
    return deleteTargetNoFollow(path, false, maxattempts, retrydelay, error);
}

bool deletePathNoFollow(std::wstring_view path, DWORD* error) noexcept
{
    return deleteTargetNoFollow(path, true, 8, 10, error);
}

bool movePath(std::wstring_view from, std::wstring_view to, DWORD flags,
              int maxattempts, DWORD retrydelay, DWORD* error) noexcept
{
    if (error != nullptr)
    {
        *error = ERROR_SUCCESS;
    }
    if (from.empty() || to.empty())
    {
        if (error != nullptr)
        {
            *error = ERROR_INVALID_PARAMETER;
        }
        return false;
    }

    const std::wstring from_str(from);
    const std::wstring to_str(to);
    const bool replace_existing = (flags & MOVEFILE_REPLACE_EXISTING) != 0;
    const int attempts = maxattempts > 0 ? maxattempts : 1;

    DWORD last_err = ERROR_SUCCESS;
    bool cleared_readonly = false;
    for (int attempt = 0; attempt < attempts; ++attempt)
    {
        if (MoveFileExW(from_str.c_str(), to_str.c_str(), flags) != 0)
        {
            return true;
        }
        last_err = GetLastError();

        if (replace_existing && last_err == ERROR_ACCESS_DENIED &&
            !cleared_readonly)
        {
            cleared_readonly = true;
            const DWORD attrs = GetFileAttributesW(to_str.c_str());
            if (attrs != INVALID_FILE_ATTRIBUTES &&
                (attrs & FILE_ATTRIBUTE_READONLY) != 0 &&
                (attrs & FILE_ATTRIBUTE_DIRECTORY) == 0 &&
                ((attrs & FILE_ATTRIBUTE_REPARSE_POINT) == 0 ||
                 !isNameSurrogateReparsePoint(to_str)))
            {
                SetFileAttributesW(to_str.c_str(),
                                   attrs & ~FILE_ATTRIBUTE_READONLY);
                if (MoveFileExW(from_str.c_str(), to_str.c_str(), flags) != 0)
                {
                    return true;
                }
                last_err = GetLastError();
            }
        }

        const bool transient = last_err == ERROR_SHARING_VIOLATION ||
                               last_err == ERROR_LOCK_VIOLATION ||
                               last_err == ERROR_ACCESS_DENIED;
        if (attempt + 1 >= attempts || !transient)
        {
            break;
        }
        Sleep(retrydelay);
    }

    if (error != nullptr)
    {
        *error = last_err;
    }
    return false;
}

}  // namespace pmc::fs

#endif  // _WIN32
