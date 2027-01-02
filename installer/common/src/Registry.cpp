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

#include "Registry.h"

#include <objbase.h>
#include <shlobj.h>
#include <shobjidl.h>
#include <wrl/client.h>

#include <array>
#include <cstdio>
#include <vector>

#include "Config.h"
#include "WinUtil.h"

namespace Installer
{

namespace
{

[[nodiscard]] std::wstring formatInstallDate()
{
    SYSTEMTIME st{};
    GetLocalTime(&st);
    std::array<wchar_t, 16> buf{};
    std::swprintf(buf.data(), buf.size(), L"%04u%02u%02u",
                  static_cast<unsigned>(st.wYear),
                  static_cast<unsigned>(st.wMonth),
                  static_cast<unsigned>(st.wDay));
    return std::wstring(buf.data());
}

[[nodiscard]] constexpr std::wstring uninstallSubKey()
{
    return L"Software\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\" +
           std::wstring(InstallerConfig::k_app_name);
}

[[nodiscard]] constexpr std::wstring appSubKey()
{
    return L"Software\\" + std::wstring(InstallerConfig::k_app_name);
}

[[nodiscard]] std::wstring appPathsSubKey(std::wstring_view binary_name)
{
    return L"Software\\Microsoft\\Windows\\CurrentVersion\\App Paths\\" +
           std::wstring(binary_name);
}

[[nodiscard]] Result<void> regWriteString(HKEY key, const wchar_t* name,
                                          std::wstring_view val)
{
    const std::wstring wide(val);
    const DWORD byte_len =
        static_cast<DWORD>((wide.size() + 1) * sizeof(wchar_t));
    const auto* raw =
        static_cast<const BYTE*>(static_cast<const void*>(wide.c_str()));
    const LSTATUS status = RegSetValueExW(key, name, 0, REG_SZ, raw, byte_len);
    if (status != ERROR_SUCCESS)
    {
        return Unexpected(L"Failed to write registry value '" +
                          std::wstring(name != nullptr ? name : L"(Default)") +
                          L"': " + formatWin32Error(static_cast<DWORD>(status)));
    }
    return {};
}

[[nodiscard]] Result<void> regWriteDword(HKEY key, const wchar_t* name,
                                         DWORD val)
{
    const auto* raw =
        static_cast<const BYTE*>(static_cast<const void*>(&val));
    const LSTATUS status =
        RegSetValueExW(key, name, 0, REG_DWORD, raw, sizeof(val));
    if (status != ERROR_SUCCESS)
    {
        return Unexpected(L"Failed to write registry DWORD '" +
                          std::wstring(name) + L"': " +
                          formatWin32Error(static_cast<DWORD>(status)));
    }
    return {};
}

[[nodiscard]] std::optional<std::wstring> regReadString(HKEY root,
                                                        std::wstring_view subkey,
                                                        const wchar_t* name,
                                                        REGSAM viewflag = 0)
{
    const std::wstring sub(subkey);
    UniqueHKey key;
    if (RegOpenKeyExW(root, sub.c_str(), 0, KEY_READ | viewflag, key.put()) !=
        ERROR_SUCCESS)
    {
        return std::nullopt;
    }

    DWORD type = 0;
    DWORD byte_len = 0;
    if (RegQueryValueExW(key.get(), name, nullptr, &type, nullptr, &byte_len) !=
            ERROR_SUCCESS ||
        (type != REG_SZ && type != REG_EXPAND_SZ) || byte_len == 0)
    {
        return std::nullopt;
    }

    const size_t alloc_chars =
        (static_cast<size_t>(byte_len) + sizeof(wchar_t) - 1) /
            sizeof(wchar_t) +
        1;
    std::wstring out(alloc_chars, L'\0');
    auto* raw_out = static_cast<BYTE*>(static_cast<void*>(out.data()));
    DWORD query_bytes = static_cast<DWORD>(out.size() * sizeof(wchar_t));
    if (RegQueryValueExW(key.get(), name, nullptr, &type, raw_out,
                         &query_bytes) != ERROR_SUCCESS)
    {
        return std::nullopt;
    }

    out.resize(query_bytes / sizeof(wchar_t));
    const size_t nul = out.find(L'\0');
    if (nul != std::wstring::npos)
    {
        out.resize(nul);
    }

    if (type == REG_EXPAND_SZ && !out.empty())
    {
        const DWORD needed = ExpandEnvironmentStringsW(out.c_str(), nullptr, 0);
        if (needed > 0)
        {
            std::wstring expanded(needed, L'\0');
            const DWORD written =
                ExpandEnvironmentStringsW(out.c_str(), expanded.data(), needed);
            if (written > 0 && written <= needed)
            {
                expanded.resize(written);
                while (!expanded.empty() && expanded.back() == L'\0')
                {
                    expanded.pop_back();
                }
                out = std::move(expanded);
            }
        }
    }
    return out;
}

[[nodiscard]] Result<void> regDeleteKeyView(HKEY root,
                                            const std::wstring& subkey,
                                            REGSAM viewflag)
{
    if (viewflag == 0)
    {
        const LSTATUS st = RegDeleteTreeW(root, subkey.c_str());
        if (st == ERROR_SUCCESS || st == ERROR_FILE_NOT_FOUND ||
            st == ERROR_PATH_NOT_FOUND)
        {
            return {};
        }
        return Unexpected(L"Failed to delete registry key '" + subkey + L"': " +
                          formatWin32Error(static_cast<DWORD>(st)));
    }

    UniqueHKey key;
    const LSTATUS open_st =
        RegOpenKeyExW(root, subkey.c_str(), 0,
                      KEY_READ | KEY_WRITE | DELETE | viewflag, key.put());
    if (open_st == ERROR_FILE_NOT_FOUND || open_st == ERROR_PATH_NOT_FOUND)
    {
        return {};
    }
    if (open_st != ERROR_SUCCESS)
    {
        return Unexpected(L"Failed to open registry key '" + subkey +
                          L"' for removal: " +
                          formatWin32Error(static_cast<DWORD>(open_st)));
    }

    const LSTATUS tree_st = RegDeleteTreeW(key.get(), nullptr);
    key.reset();
    if (tree_st != ERROR_SUCCESS && tree_st != ERROR_FILE_NOT_FOUND &&
        tree_st != ERROR_PATH_NOT_FOUND)
    {
        return Unexpected(L"Failed to clear registry key '" + subkey + L"': " +
                          formatWin32Error(static_cast<DWORD>(tree_st)));
    }

    const LSTATUS del_st = RegDeleteKeyExW(root, subkey.c_str(), viewflag, 0);
    if (del_st == ERROR_SUCCESS || del_st == ERROR_FILE_NOT_FOUND ||
        del_st == ERROR_PATH_NOT_FOUND)
    {
        return {};
    }
    return Unexpected(L"Failed to delete registry key '" + subkey + L"': " +
                      formatWin32Error(static_cast<DWORD>(del_st)));
}

void writeAppPathEntry(HKEY root, std::wstring_view binary_name,
                       const std::wstring& exe_path,
                       const std::wstring& norm_dir)
{
    const std::wstring sub = appPathsSubKey(binary_name);
    UniqueHKey key;
    const LSTATUS st =
        RegCreateKeyExW(root, sub.c_str(), 0, nullptr, 0, KEY_WRITE, nullptr,
                        key.put(), nullptr);
    if (st == ERROR_SUCCESS)
    {
        (void)regWriteString(key.get(), nullptr, exe_path);
        (void)regWriteString(key.get(), L"Path", norm_dir);
    }
}

[[nodiscard]] Result<void> deleteAppPathIfMatches(HKEY root,
                                                  std::wstring_view binary_name,
                                                  std::wstring_view normdir,
                                                  REGSAM viewflag)
{
    const std::wstring sub = appPathsSubKey(binary_name);
    const auto app_path = regReadString(root, sub, L"Path", viewflag);
    if (app_path && equalsIgnoreCase(normalizePath(*app_path), normdir))
    {
        return regDeleteKeyView(root, sub, viewflag);
    }
    const auto def_exe = regReadString(root, sub, nullptr, viewflag);
    if (def_exe &&
        equalsIgnoreCase(pmc::fs::parentDirectory(normalizePath(*def_exe)),
                         normdir))
    {
        return regDeleteKeyView(root, sub, viewflag);
    }
    return {};
}

[[nodiscard]] std::optional<std::wstring> resolveUninstallEntryDir(
    HKEY root, std::wstring_view subkey, REGSAM viewflag)
{
    auto loc = regReadString(root, subkey, L"InstallLocation", viewflag);
    if (loc && !loc->empty())
    {
        return normalizePath(*loc);
    }

    auto cmd = regReadString(root, subkey, L"UninstallString", viewflag);
    if (cmd && !cmd->empty())
    {
        auto argv = splitCommandLineArgv(*cmd);
        if (argv && !argv.value().empty())
        {
            const std::wstring dir =
                pmc::fs::parentDirectory(normalizePath(argv.value()[0]));
            if (!dir.empty())
            {
                return dir;
            }
        }
    }
    return std::nullopt;
}

[[nodiscard]] Result<void> unregisterInView(HKEY root,
                                            std::wstring_view normdir,
                                            REGSAM viewflag)
{
    const std::wstring uninst_sub = uninstallSubKey();
    const auto reg_loc = resolveUninstallEntryDir(root, uninst_sub, viewflag);
    if (reg_loc && equalsIgnoreCase(*reg_loc, normdir))
    {
        PTRY(regDeleteKeyView(root, uninst_sub, viewflag));
    }

    const std::wstring app_sub = appSubKey();
    const auto app_loc = regReadString(root, app_sub, L"InstallDir", viewflag);
    if (app_loc && equalsIgnoreCase(normalizePath(*app_loc), normdir))
    {
        PTRY(regDeleteKeyView(root, app_sub, viewflag));
    }

    if (viewflag == 0)
    {
        PTRY(deleteAppPathIfMatches(root, InstallerConfig::k_binary_name,
                                    normdir, viewflag));
        if (!equalsIgnoreCase(InstallerConfig::k_cli_binary_name,
                              InstallerConfig::k_binary_name))
        {
            PTRY(deleteAppPathIfMatches(root,
                                        InstallerConfig::k_cli_binary_name,
                                        normdir, viewflag));
        }
    }
    return {};
}

[[nodiscard]] std::optional<std::wstring> probeExistingInstallInView(
    HKEY root, REGSAM viewflag)
{
    auto install_dir =
        resolveUninstallEntryDir(root, uninstallSubKey(), viewflag);
    if (!install_dir || install_dir->empty())
    {
        install_dir =
            regReadString(root, appSubKey(), L"InstallDir", viewflag);
    }
    if (!install_dir || install_dir->empty())
    {
        return std::nullopt;
    }

    const std::wstring norm_dir = normalizePath(*install_dir);
    if (!directoryExists(norm_dir))
    {
        return std::nullopt;
    }

    if (readManifestFile(norm_dir) ||
        fileExists(joinPath(norm_dir, InstallerConfig::k_binary_name)) ||
        fileExists(joinPath(norm_dir, InstallerConfig::k_cli_binary_name)))
    {
        return norm_dir;
    }
    return std::nullopt;
}

}  // namespace

Result<std::wstring> getKnownFolderPath(const GUID& folderid, bool create,
                                        HANDLE token)
{
    PWSTR raw_path = nullptr;
    const DWORD flags = create ? KF_FLAG_CREATE : KF_FLAG_DONT_VERIFY;
    const HRESULT hr = SHGetKnownFolderPath(folderid, flags, token, &raw_path);
    std::wstring result;
    if (SUCCEEDED(hr) && raw_path != nullptr)
    {
        result = normalizePath(raw_path);
    }
    CoTaskMemFree(raw_path);
    if (FAILED(hr) || result.empty())
    {
        return Unexpected(L"Failed to resolve Windows known folder: " +
                          formatWin32Error(static_cast<DWORD>(hr)));
    }
    return result;
}

Result<UniqueHandle> openDesktopShellToken(DWORD access)
{
    HWND shell_wnd = GetShellWindow();
    if (shell_wnd == nullptr)
    {
        return Unexpected(std::wstring(L"Desktop shell window is unavailable."));
    }
    DWORD shell_pid = 0;
    GetWindowThreadProcessId(shell_wnd, &shell_pid);
    if (shell_pid == 0)
    {
        return Unexpected(std::wstring(L"Desktop shell process is unavailable."));
    }

    UniqueHandle shell_proc(
        OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, shell_pid));
    if (!shell_proc)
    {
        return Unexpected(L"Failed to open desktop shell process: " +
                          formatWin32Error(GetLastError()));
    }

    UniqueHandle shell_token;
    if (!OpenProcessToken(shell_proc.get(),
                          TOKEN_DUPLICATE | TOKEN_QUERY | TOKEN_IMPERSONATE,
                          shell_token.put()))
    {
        return Unexpected(L"Failed to open desktop shell token: " +
                          formatWin32Error(GetLastError()));
    }

    UniqueHandle dup_token;
    if (!DuplicateTokenEx(shell_token.get(), access, nullptr,
                          SecurityImpersonation, TokenPrimary,
                          dup_token.put()))
    {
        return Unexpected(L"Failed to duplicate desktop shell token: " +
                          formatWin32Error(GetLastError()));
    }
    return dup_token;
}

Result<std::wstring> getDefaultInstallDir(InstallScope scope)
{
    if (scope == InstallScope::Machine)
    {
        PTRY_VAR(const std::wstring base,
                 getKnownFolderPath(FOLDERID_ProgramFiles, false));
        return joinPath(base, InstallerConfig::k_app_name);
    }

    auto user_programs = getKnownFolderPath(FOLDERID_UserProgramFiles, false);
    if (user_programs)
    {
        return joinPath(user_programs.value(), InstallerConfig::k_app_name);
    }

    PTRY_VAR(const std::wstring local_app_data,
             getKnownFolderPath(FOLDERID_LocalAppData, false));
    return joinPath(joinPath(local_app_data, L"Programs"),
                    InstallerConfig::k_app_name);
}

Result<std::wstring> getUserDataDir()
{
    PTRY_VAR(const std::wstring roaming,
             getKnownFolderPath(FOLDERID_RoamingAppData, false));
    return joinPath(roaming, InstallerConfig::k_app_name);
}

Result<std::wstring> getStartMenuShortcutPath(InstallScope scope)
{
    if (scope == InstallScope::Machine)
    {
        PTRY_VAR(const std::wstring base,
                 getKnownFolderPath(FOLDERID_CommonPrograms, true));
        return joinPath(base,
                        std::wstring(InstallerConfig::k_app_name) + L".lnk");
    }
    if (isProcessElevated())
    {
        auto shell_token = openDesktopShellToken(
            TOKEN_QUERY | TOKEN_IMPERSONATE | TOKEN_DUPLICATE);
        if (shell_token)
        {
            auto shell_base = getKnownFolderPath(FOLDERID_Programs, true,
                                                 shell_token.value().get());
            if (shell_base)
            {
                return joinPath(
                    shell_base.value(),
                    std::wstring(InstallerConfig::k_app_name) + L".lnk");
            }
        }
    }
    PTRY_VAR(const std::wstring base,
             getKnownFolderPath(FOLDERID_Programs, true));
    return joinPath(base, std::wstring(InstallerConfig::k_app_name) + L".lnk");
}

Result<std::wstring> getDesktopShortcutPath(InstallScope scope)
{
    if (scope == InstallScope::Machine)
    {
        PTRY_VAR(const std::wstring base,
                 getKnownFolderPath(FOLDERID_PublicDesktop, false));
        return joinPath(base,
                        std::wstring(InstallerConfig::k_app_name) + L".lnk");
    }
    if (isProcessElevated())
    {
        auto shell_token = openDesktopShellToken(
            TOKEN_QUERY | TOKEN_IMPERSONATE | TOKEN_DUPLICATE);
        if (shell_token)
        {
            auto shell_base = getKnownFolderPath(FOLDERID_Desktop, false,
                                                 shell_token.value().get());
            if (shell_base)
            {
                return joinPath(
                    shell_base.value(),
                    std::wstring(InstallerConfig::k_app_name) + L".lnk");
            }
        }
    }
    PTRY_VAR(const std::wstring base,
             getKnownFolderPath(FOLDERID_Desktop, false));
    return joinPath(base, std::wstring(InstallerConfig::k_app_name) + L".lnk");
}

std::optional<std::wstring> findExistingInstall(InstallScope scope)
{
    const HKEY root =
        scope == InstallScope::Machine ? HKEY_LOCAL_MACHINE : HKEY_CURRENT_USER;
    if (auto native = probeExistingInstallInView(root, 0))
    {
        return native;
    }
    if (scope == InstallScope::Machine)
    {
        return probeExistingInstallInView(root, KEY_WOW64_32KEY);
    }
    return std::nullopt;
}

Result<void> registerInstallation(const RegistrationInfo& info)
{
    const HKEY root = info.m_scope == InstallScope::Machine ? HKEY_LOCAL_MACHINE
                                                            : HKEY_CURRENT_USER;
    const std::wstring norm_dir = normalizePath(info.m_install_dir);
    const std::wstring exe_path =
        joinPath(norm_dir, InstallerConfig::k_binary_name);

    // 1. Software\<AppName> -> InstallDir (compatible with existing tools & NSIS)
    {
        const std::wstring sub = appSubKey();
        UniqueHKey key;
        const LSTATUS st =
            RegCreateKeyExW(root, sub.c_str(), 0, nullptr, 0, KEY_WRITE,
                            nullptr, key.put(), nullptr);
        if (st != ERROR_SUCCESS)
        {
            return Unexpected(L"Failed to create registry key '" + sub +
                              L"': " + formatWin32Error(static_cast<DWORD>(st)));
        }
        PTRY(regWriteString(key.get(), L"InstallDir", norm_dir));
    }

    // 2. App Paths\<BinaryName> (+ CLI binary if present)
    writeAppPathEntry(root, InstallerConfig::k_binary_name, exe_path, norm_dir);
    if (!equalsIgnoreCase(InstallerConfig::k_cli_binary_name,
                          InstallerConfig::k_binary_name))
    {
        const std::wstring cli_path =
            joinPath(norm_dir, InstallerConfig::k_cli_binary_name);
        if (fileExists(cli_path))
        {
            writeAppPathEntry(root, InstallerConfig::k_cli_binary_name,
                              cli_path, norm_dir);
        }
        else
        {
            (void)deleteAppPathIfMatches(
                root, InstallerConfig::k_cli_binary_name, norm_dir, 0);
        }
    }

    if (info.m_register_uninstaller)
    {
        // 3. Uninstall ARP entry
        const std::wstring uninst_sub = uninstallSubKey();
        UniqueHKey uninst_key;
        const LSTATUS st =
            RegCreateKeyExW(root, uninst_sub.c_str(), 0, nullptr, 0, KEY_WRITE,
                            nullptr, uninst_key.put(), nullptr);
        if (st != ERROR_SUCCESS)
        {
            return Unexpected(L"Failed to create Uninstall registry key: " +
                              formatWin32Error(static_cast<DWORD>(st)));
        }

        const std::wstring uninst_exe =
            joinPath(norm_dir, InstallerConfig::k_uninstaller_name);
        const wchar_t* scope_flag = info.m_scope == InstallScope::Machine
                                        ? L"--all-users"
                                        : L"--current-user";
        const std::wstring uninst_cmd =
            L"\"" + uninst_exe + L"\" " + scope_flag;
        const std::wstring quiet_cmd = uninst_cmd + L" --silent";
        const std::wstring display_icon = exe_path + L",0";
        const uint64_t size_kib = (info.m_total_bytes + 1023u) / 1024u;
        const DWORD est_size = size_kib > 0xFFFFFFFFu
                                   ? 0xFFFFFFFFu
                                   : static_cast<DWORD>(size_kib);
        const DWORD version_dword =
            ((InstallerConfig::k_version_major & 0xFFu) << 24u) |
            ((InstallerConfig::k_version_minor & 0xFFu) << 16u);

        PTRY(regWriteString(uninst_key.get(), L"DisplayName",
                            InstallerConfig::k_app_name));
        PTRY(regWriteString(uninst_key.get(), L"DisplayIcon", display_icon));
        PTRY(regWriteString(uninst_key.get(), L"UninstallString", uninst_cmd));
        PTRY(regWriteString(uninst_key.get(), L"QuietUninstallString",
                            quiet_cmd));
        PTRY(regWriteString(uninst_key.get(), L"InstallLocation", norm_dir));
        PTRY(regWriteString(uninst_key.get(), L"InstallDate",
                            formatInstallDate()));
        PTRY(regWriteString(uninst_key.get(), L"Publisher",
                            InstallerConfig::k_publisher));
        PTRY(regWriteDword(uninst_key.get(), L"Version", version_dword));
        PTRY(regWriteString(uninst_key.get(), L"DisplayVersion",
                            InstallerConfig::k_version_name));
        PTRY(regWriteDword(uninst_key.get(), L"VersionMajor",
                           InstallerConfig::k_version_major));
        PTRY(regWriteDword(uninst_key.get(), L"VersionMinor",
                           InstallerConfig::k_version_minor));
        PTRY(regWriteDword(uninst_key.get(), L"EstimatedSize", est_size));
        PTRY(regWriteDword(uninst_key.get(), L"NoModify", 1));
        PTRY(regWriteDword(uninst_key.get(), L"NoRepair", 1));
        PTRY(regWriteString(uninst_key.get(), L"URLInfoAbout",
                            InstallerConfig::k_url_info_about));
        PTRY(regWriteString(uninst_key.get(), L"HelpLink",
                            InstallerConfig::k_url_help));
        PTRY(regWriteString(uninst_key.get(), L"URLUpdateInfo",
                            InstallerConfig::k_url_update));
    }
    else
    {
        // Upgrading with --no-uninstaller removes uninstall.exe, so clear any
        // matching ARP entry instead of leaving a broken UninstallString.
        const std::wstring uninst_sub = uninstallSubKey();
        const auto reg_loc = resolveUninstallEntryDir(root, uninst_sub, 0);
        if (reg_loc && equalsIgnoreCase(*reg_loc, norm_dir))
        {
            (void)regDeleteKeyView(root, uninst_sub, 0);
        }
    }

    // Best-effort cleanup of duplicate legacy 32-bit NSIS entries or
    // opposite-scope entries pointing to the exact same install directory.
    if (info.m_scope == InstallScope::Machine)
    {
        (void)unregisterInView(HKEY_LOCAL_MACHINE, norm_dir, KEY_WOW64_32KEY);
        (void)unregisterInView(HKEY_CURRENT_USER, norm_dir, 0);
    }
    else
    {
        (void)unregisterInView(HKEY_LOCAL_MACHINE, norm_dir, 0);
        (void)unregisterInView(HKEY_LOCAL_MACHINE, norm_dir, KEY_WOW64_32KEY);
    }
    return {};
}

Result<void> unregisterInstallation(InstallScope scope,
                                    std::wstring_view installdir)
{
    const HKEY root =
        scope == InstallScope::Machine ? HKEY_LOCAL_MACHINE : HKEY_CURRENT_USER;
    const std::wstring norm_dir = normalizePath(installdir);

    PTRY(unregisterInView(root, norm_dir, 0));
    if (scope == InstallScope::Machine)
    {
        PTRY(unregisterInView(root, norm_dir, KEY_WOW64_32KEY));
    }
    return {};
}

Result<void> createShortcut(std::wstring_view linkpath,
                            std::wstring_view targetexe,
                            std::wstring_view workdir, std::wstring_view desc)
{
    const std::wstring link_str = normalizePath(linkpath);
    const std::wstring target_str = normalizePath(targetexe);
    const std::wstring work_str = normalizePath(workdir);
    const std::wstring desc_str(desc);

    if (hasReparsePointInChain(link_str))
    {
        return Unexpected(
            L"Refusing to overwrite shortcut through reparse point: '" +
            link_str + L"'.");
    }

    const std::wstring parent = pmc::fs::parentDirectory(link_str);
    if (!parent.empty())
    {
        PTRY(ensureDirectoryRecursive(parent));
        if (hasReparsePointInChain(parent))
        {
            return Unexpected(
                L"Refusing to create shortcut in reparse point folder: '" +
                parent + L"'.");
        }
    }

    Microsoft::WRL::ComPtr<IShellLinkW> shell_link;
    HRESULT hr = CoCreateInstance(CLSID_ShellLink, nullptr, CLSCTX_INPROC_SERVER,
                                  IID_IShellLinkW, &shell_link);
    if (FAILED(hr) || !shell_link)
    {
        return Unexpected(L"Failed to create shell link COM object: " +
                          formatWin32Error(static_cast<DWORD>(hr)));
    }

    do
    {
        hr = shell_link->SetPath(target_str.c_str());
        if (FAILED(hr))
        {
            break;
        }
        if (!work_str.empty())
        {
            hr = shell_link->SetWorkingDirectory(work_str.c_str());
            if (FAILED(hr))
            {
                break;
            }
        }
        hr = shell_link->SetIconLocation(target_str.c_str(), 0);
        if (FAILED(hr))
        {
            break;
        }
        if (!desc_str.empty())
        {
            hr = shell_link->SetDescription(desc_str.c_str());
            if (FAILED(hr))
            {
                break;
            }
        }
        Microsoft::WRL::ComPtr<IPersistFile> persist_file;
        hr = shell_link.As(&persist_file);
        if (FAILED(hr) || !persist_file)
        {
            break;
        }
        hr = persist_file->Save(link_str.c_str(), TRUE);
    } while (false);

    if (FAILED(hr))
    {
        return Unexpected(L"Failed to save shortcut '" + link_str + L"': " +
                          formatWin32Error(static_cast<DWORD>(hr)));
    }
    if (!parent.empty())
    {
        SHChangeNotify(SHCNE_UPDATEDIR, SHCNF_PATHW, parent.c_str(), nullptr);
    }
    return {};
}

Result<std::wstring> readShortcutTarget(std::wstring_view linkpath)
{
    const std::wstring link_str = normalizePath(linkpath);
    Microsoft::WRL::ComPtr<IShellLinkW> shell_link;
    HRESULT hr = CoCreateInstance(CLSID_ShellLink, nullptr, CLSCTX_INPROC_SERVER,
                                  IID_IShellLinkW, &shell_link);
    if (FAILED(hr) || !shell_link)
    {
        return Unexpected(L"Failed to create shell link COM object: " +
                          formatWin32Error(static_cast<DWORD>(hr)));
    }

    Microsoft::WRL::ComPtr<IPersistFile> persist_file;
    hr = shell_link.As(&persist_file);
    if (FAILED(hr) || !persist_file)
    {
        return Unexpected(L"Failed to query IPersistFile: " +
                          formatWin32Error(static_cast<DWORD>(hr)));
    }
    hr = persist_file->Load(link_str.c_str(), STGM_READ);
    if (FAILED(hr))
    {
        return Unexpected(L"Failed to load shortcut '" + link_str + L"': " +
                          formatWin32Error(static_cast<DWORD>(hr)));
    }

    std::vector<wchar_t> target(32768, L'\0');
    hr = shell_link->GetPath(target.data(), static_cast<int>(target.size()),
                             nullptr, SLGP_RAWPATH);
    if (hr != S_OK)
    {
        return Unexpected(std::wstring(
            L"Shortcut does not point to a file system target."));
    }
    return normalizePath(target.data());
}

bool isManagedShortcutPath(std::wstring_view linkpath)
{
    const std::wstring norm = normalizePath(linkpath);
    if (!endsWithIgnoreCase(norm, L".lnk") || hasReparsePointInChain(norm))
    {
        return false;
    }

    const std::array<GUID, 4> allowed_roots = {
        FOLDERID_Programs,
        FOLDERID_CommonPrograms,
        FOLDERID_Desktop,
        FOLDERID_PublicDesktop,
    };
    for (const GUID& folder : allowed_roots)
    {
        auto root = getKnownFolderPath(folder, false);
        if (root && isPathInside(norm, root.value()))
        {
            return true;
        }
    }

    if (isProcessElevated())
    {
        auto shell_token = openDesktopShellToken(
            TOKEN_QUERY | TOKEN_IMPERSONATE | TOKEN_DUPLICATE);
        if (shell_token)
        {
            const std::array<GUID, 2> shell_roots = {
                FOLDERID_Programs,
                FOLDERID_Desktop,
            };
            for (const GUID& folder : shell_roots)
            {
                auto root = getKnownFolderPath(folder, false,
                                               shell_token.value().get());
                if (root && isPathInside(norm, root.value()))
                {
                    return true;
                }
            }
        }
    }
    return false;
}

}  // namespace Installer
