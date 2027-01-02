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

#include "InstallerWindow.h"

#include <commctrl.h>
#include <objbase.h>

#include <array>
#include <atomic>
#include <memory>
#include <string>
#include <string_view>

#include <pmc/BitCast.h>
#include <pmc/WinDarkmode.h>

#include "Config.h"
#include "DirectoryInspect.h"
#include "InstallEngine.h"
#include "ProcessUtil.h"
#include "Registry.h"
#include "ResourceIds.h"
#include "UICommon.h"
#include "WinUtil.h"

namespace Installer
{

namespace
{

constexpr int k_sidebar_width = 210;
constexpr int k_client_width = 736;
constexpr int k_client_height = 428;
constexpr int k_header_height = 72;
constexpr int k_footer_top = 372;

constexpr UINT k_wm_progress = WM_APP + 1;
constexpr UINT k_wm_done = WM_APP + 2;
constexpr UINT k_wm_inspect_done = WM_APP + 3;

constexpr int k_id_radio_user = 1001;
constexpr int k_id_radio_user_lbl = 1002;
constexpr int k_id_radio_machine = 1003;
constexpr int k_id_radio_machine_lbl = 1004;
constexpr int k_id_edit_dir = 1005;
constexpr int k_id_btn_browse = 1006;
constexpr int k_id_chk_start_menu = 1007;
constexpr int k_id_chk_start_menu_lbl = 1008;
constexpr int k_id_chk_desktop = 1009;
constexpr int k_id_chk_desktop_lbl = 1010;
constexpr int k_id_chk_launch = 1011;
constexpr int k_id_chk_launch_lbl = 1012;
constexpr int k_id_btn_primary = IDOK;
constexpr int k_id_btn_secondary = IDCANCEL;

enum class ViewPage
{
    Config,
    Progress,
    Finish,
};

enum class StatusSeverity
{
    Normal,
    Accent,
    Warning,
    Error,
};

struct DonePayload
{
    bool m_success = false;
    InstallReport m_report;
    std::wstring m_error;
};

struct AsyncInspectResult
{
    uint64_t m_seq = 0;
    DirectoryInspection m_inspection;
};

struct CheckboxLabelBinding
{
    int m_label_id = 0;
    HWND m_checkbox = nullptr;
};

struct InstallerApp
{
    WizardChrome m_chrome;
    InstallerSession* m_session = nullptr;
    bool m_updating_edit = false;
    bool m_relaunched_elevated = false;
    int m_elevated_exit_code = 0;
    bool m_start_after_inspect = false;
    bool m_cancel_locked = false;
    HWND m_saved_focus = nullptr;

    CRITICAL_SECTION m_inspect_lock{};
    CONDITION_VARIABLE m_inspect_cv{};
    bool m_inspect_sync_init = false;
    bool m_inspect_stop = false;
    bool m_inspect_pending = false;
    std::wstring m_inspect_pending_dir;
    uint64_t m_inspect_required_bytes = 0;
    uint64_t m_inspect_seq = 0;
    uint64_t m_applied_inspect_seq = 0;
    UniqueHandle m_inspect_thread;

    DirectoryInspection m_inspection;
    StatusSeverity m_status_severity = StatusSeverity::Normal;
    ViewPage m_page = ViewPage::Config;
    bool m_finished_ok = false;

    std::atomic<bool> m_cancel_requested{false};
    UniqueHandle m_worker_thread;
    InstallPlan m_active_plan;

    // Header controls
    HWND m_lbl_title = nullptr;
    HWND m_lbl_subtitle = nullptr;

    // Config controls
    HWND m_lbl_scope_hdr = nullptr;
    HWND m_rad_user = nullptr;
    HWND m_rad_user_lbl = nullptr;
    HWND m_rad_machine = nullptr;
    HWND m_rad_machine_lbl = nullptr;
    HWND m_lbl_other_scope = nullptr;
    HWND m_lbl_dir_hdr = nullptr;
    HWND m_edit_dir = nullptr;
    HWND m_btn_browse = nullptr;
    HWND m_lbl_dir_status = nullptr;
    HWND m_lbl_shortcuts_hdr = nullptr;
    HWND m_chk_start_menu = nullptr;
    HWND m_chk_start_menu_lbl = nullptr;
    HWND m_chk_desktop = nullptr;
    HWND m_chk_desktop_lbl = nullptr;

    // Progress controls
    HWND m_lbl_prog_status = nullptr;
    HWND m_progress_bar = nullptr;
    HWND m_lbl_prog_detail = nullptr;

    // Finish controls
    HWND m_lbl_fin_title = nullptr;
    HWND m_lbl_fin_detail = nullptr;
    HWND m_chk_launch = nullptr;
    HWND m_chk_launch_lbl = nullptr;

    // Footer controls
    HWND m_lbl_size = nullptr;
    HWND m_btn_primary = nullptr;
    HWND m_btn_secondary = nullptr;

    InstallerApp() noexcept
    {
        InitializeCriticalSection(&m_inspect_lock);
        InitializeConditionVariable(&m_inspect_cv);
        m_inspect_sync_init = true;
    }

    InstallerApp(const InstallerApp&) = delete;
    InstallerApp& operator=(const InstallerApp&) = delete;

    void stopInspectWorker(DWORD wait_ms = INFINITE) noexcept
    {
        if (m_inspect_thread)
        {
            EnterCriticalSection(&m_inspect_lock);
            m_inspect_stop = true;
            LeaveCriticalSection(&m_inspect_lock);
            WakeConditionVariable(&m_inspect_cv);
            if (WaitForSingleObject(m_inspect_thread.get(), wait_ms) ==
                WAIT_OBJECT_0)
            {
                m_inspect_thread.reset();
            }
        }
    }

    ~InstallerApp() noexcept
    {
        stopInspectWorker(INFINITE);
        if (m_inspect_sync_init)
        {
            DeleteCriticalSection(&m_inspect_lock);
            m_inspect_sync_init = false;
        }
        if (m_worker_thread)
        {
            m_cancel_requested.store(true, std::memory_order_relaxed);
            WaitForSingleObject(m_worker_thread.get(), INFINITE);
            m_worker_thread.reset();
        }
    }
};

[[nodiscard]] bool needsElevationForCurrent(const InstallerApp& app) noexcept
{
    if (app.m_session->m_is_elevated)
    {
        return false;
    }
    if (app.m_session->m_scope == InstallScope::Machine)
    {
        return true;
    }
    return app.m_inspection.m_valid && !app.m_inspection.m_writable;
}

void updateHeaderText(InstallerApp& app)
{
    std::wstring title;
    std::wstring subtitle;
    if (app.m_inspection.m_has_manifest)
    {
        title = formatString(
            IDS_INST_TITLE_UPDATE,
            {InstallerConfig::k_app_name, InstallerConfig::k_version_name});
        const std::wstring& old_ver = app.m_inspection.m_manifest->m_version;
        if (!old_ver.empty())
        {
            subtitle = formatString(IDS_INST_SUBTITLE_UPDATE_VER,
                                    {InstallerConfig::k_app_name, old_ver});
        }
        else
        {
            subtitle = formatString(IDS_INST_SUBTITLE_UPDATE,
                                    {InstallerConfig::k_app_name});
        }
    }
    else if (app.m_inspection.m_is_legacy_install)
    {
        title = formatString(
            IDS_INST_TITLE_UPDATE,
            {InstallerConfig::k_app_name, InstallerConfig::k_version_name});
        subtitle = formatString(IDS_INST_SUBTITLE_LEGACY,
                                {InstallerConfig::k_app_name});
    }
    else
    {
        title = formatString(
            IDS_INST_TITLE_INSTALL,
            {InstallerConfig::k_app_name, InstallerConfig::k_version_name});
        subtitle = loadString(IDS_INST_SUBTITLE_FRESH);
    }

    SetWindowTextW(app.m_lbl_title, title.c_str());
    SetWindowTextW(app.m_lbl_subtitle, subtitle.c_str());
}

void syncRadioTabStop(InstallerApp& app) noexcept
{
    const bool is_user = app.m_session->m_scope == InstallScope::User;
    if (app.m_rad_user != nullptr)
    {
        LONG_PTR style = GetWindowLongPtrW(app.m_rad_user, GWL_STYLE);
        style = is_user ? (style | WS_TABSTOP) : (style & ~WS_TABSTOP);
        SetWindowLongPtrW(app.m_rad_user, GWL_STYLE, style);
    }
    if (app.m_rad_machine != nullptr)
    {
        LONG_PTR style = GetWindowLongPtrW(app.m_rad_machine, GWL_STYLE);
        style = !is_user ? (style | WS_TABSTOP) : (style & ~WS_TABSTOP);
        SetWindowLongPtrW(app.m_rad_machine, GWL_STYLE, style);
    }
}

DWORD WINAPI inspectWorkerThread(LPVOID param)
{
    auto* app = static_cast<InstallerApp*>(param);
    if (app == nullptr)
    {
        return 0;
    }

    const HRESULT com_hr = CoInitializeEx(
        nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);

    for (;;)
    {
        std::wstring dir;
        uint64_t required_bytes = 0;
        uint64_t seq = 0;
        HWND hwnd = nullptr;

        EnterCriticalSection(&app->m_inspect_lock);
        while (!app->m_inspect_pending && !app->m_inspect_stop)
        {
            SleepConditionVariableCS(&app->m_inspect_cv, &app->m_inspect_lock,
                                     INFINITE);
        }
        if (app->m_inspect_stop)
        {
            LeaveCriticalSection(&app->m_inspect_lock);
            break;
        }
        dir = app->m_inspect_pending_dir;
        required_bytes = app->m_inspect_required_bytes;
        seq = app->m_inspect_seq;
        hwnd = app->m_chrome.m_hwnd;
        app->m_inspect_pending = false;
        LeaveCriticalSection(&app->m_inspect_lock);

        DirectoryInspection inspected =
            inspectInstallDirectory(dir, required_bytes);

        EnterCriticalSection(&app->m_inspect_lock);
        const bool stale = app->m_inspect_stop || app->m_inspect_seq != seq;
        LeaveCriticalSection(&app->m_inspect_lock);
        if (stale || hwnd == nullptr)
        {
            continue;
        }

        auto res = std::make_unique<AsyncInspectResult>();
        res->m_seq = seq;
        res->m_inspection = std::move(inspected);
        if (PostMessageW(hwnd, k_wm_inspect_done, 0,
                         pmc::bitCast<LPARAM>(res.get())))
        {
            (void)res.release();
        }
    }

    if (SUCCEEDED(com_hr))
    {
        CoUninitialize();
    }
    return 0;
}

[[nodiscard]] std::wstring formatInspectionStatus(
    const DirectoryInspection& info, StatusSeverity& severity)
{
    std::wstring msg;
    severity = StatusSeverity::Normal;

    if (!info.m_valid)
    {
        severity = StatusSeverity::Error;
        return info.m_error_message;
    }

    if (info.m_has_manifest)
    {
        severity = StatusSeverity::Accent;
        const std::wstring tracked_str =
            std::to_wstring(info.m_tracked_file_count);
        msg = formatString(IDS_DIR_EXISTING_MANIFEST,
                           {InstallerConfig::k_app_name, tracked_str});
        if (info.m_has_portable_marker)
        {
            msg += loadString(IDS_DIR_PORTABLE_PRESERVED);
        }
        else if (info.m_untracked_count > 0)
        {
            const std::wstring extra_str =
                std::to_wstring(info.m_untracked_count);
            msg += formatString(IDS_DIR_USER_FILES_PRESERVED, {extra_str});
        }
    }
    else if (info.m_is_legacy_install)
    {
        severity = StatusSeverity::Accent;
        msg = formatString(IDS_DIR_LEGACY_DETECTED,
                           {InstallerConfig::k_app_name});
        if (info.m_has_portable_marker)
        {
            msg += loadString(IDS_DIR_PORTABLE_PRESERVED);
        }
    }
    else if (info.m_exists && info.m_untracked_count > 0)
    {
        severity = StatusSeverity::Warning;
        std::wstring count_str = std::to_wstring(info.m_untracked_count);
        if (info.m_untracked_truncated)
        {
            count_str += L"+";
        }
        msg = formatString(IDS_DIR_UNTRACKED_WARN, {count_str});
        if (!info.m_untracked_samples.empty())
        {
            std::wstring joined;
            const size_t show = info.m_untracked_samples.size() > 3
                                    ? 3
                                    : info.m_untracked_samples.size();
            for (size_t i = 0; i < show; ++i)
            {
                if (i > 0)
                {
                    joined += L", ";
                }
                joined += info.m_untracked_samples[i];
            }
            msg += formatString(IDS_DIR_UNTRACKED_SAMPLES, {joined});
        }
        msg += loadString(IDS_DIR_UNTRACKED_TAIL);
    }
    else
    {
        msg = loadString(info.m_exists ? IDS_DIR_EMPTY_READY
                                       : IDS_DIR_NEW_FOLDER);
        if (info.m_has_free_space)
        {
            const std::wstring free_str = formatByteSize(info.m_free_bytes);
            msg += formatString(IDS_DIR_FREE_SPACE, {free_str});
        }
    }

    if (!info.m_running_processes.empty())
    {
        msg += loadString(IDS_DIR_RUNNING_NOTICE);
        if (severity == StatusSeverity::Normal)
        {
            severity = StatusSeverity::Warning;
        }
    }
    return msg;
}

void applyDirectoryInspection(InstallerApp& app, DirectoryInspection inspected,
                              uint64_t seq)
{
    InstallerSession& sess = *app.m_session;
    app.m_applied_inspect_seq = seq;
    app.m_inspection = std::move(inspected);

    const std::wstring msg =
        formatInspectionStatus(app.m_inspection, app.m_status_severity);
    SetWindowTextW(app.m_lbl_dir_status, msg.c_str());

    // Show note if the other scope already has a registered install.
    std::wstring other_hint;
    if (sess.m_scope == InstallScope::User &&
        sess.m_existing_machine.has_value())
    {
        other_hint = formatString(IDS_INST_OTHER_MACHINE_NOTE,
                                  {*sess.m_existing_machine});
    }
    else if (sess.m_scope == InstallScope::Machine &&
             sess.m_existing_user.has_value())
    {
        other_hint = formatString(IDS_INST_OTHER_USER_NOTE,
                                  {*sess.m_existing_user});
    }
    SetWindowTextW(app.m_lbl_other_scope, other_hint.c_str());

    updateHeaderText(app);

    if (app.m_page == ViewPage::Config)
    {
        safeEnableControl(app.m_btn_primary, app.m_inspection.m_valid,
                          app.m_btn_secondary);
        const bool is_update = app.m_inspection.m_has_manifest ||
                               app.m_inspection.m_is_legacy_install;
        const std::wstring btn_text =
            loadString(is_update ? IDS_BTN_UPDATE : IDS_BTN_INSTALL);
        SetWindowTextW(app.m_btn_primary, btn_text.c_str());
        setButtonShield(app.m_btn_primary, needsElevationForCurrent(app));
    }

    InvalidateRect(app.m_lbl_dir_status, nullptr, TRUE);
    InvalidateRect(app.m_lbl_other_scope, nullptr, TRUE);
}

void enqueueDirectoryInspection(InstallerApp& app)
{
    const InstallerSession& sess = *app.m_session;
    if (!app.m_inspect_thread)
    {
        app.m_inspect_thread.reset(
            CreateThread(nullptr, 0, inspectWorkerThread, &app, 0, nullptr));
    }

    EnterCriticalSection(&app.m_inspect_lock);
    const uint64_t next_seq = ++app.m_inspect_seq;
    if (app.m_inspect_thread)
    {
        app.m_inspect_pending_dir = sess.m_install_dir;
        app.m_inspect_required_bytes = sess.m_archive.m_total_uncompressed;
        app.m_inspect_pending = true;
        LeaveCriticalSection(&app.m_inspect_lock);
        WakeConditionVariable(&app.m_inspect_cv);
        if (app.m_applied_inspect_seq == 0 && app.m_page == ViewPage::Config)
        {
            safeEnableControl(app.m_btn_primary, false, app.m_btn_secondary);
        }
        return;
    }
    LeaveCriticalSection(&app.m_inspect_lock);

    applyDirectoryInspection(
        app,
        inspectInstallDirectory(sess.m_install_dir,
                                sess.m_archive.m_total_uncompressed),
        next_seq);
}

void updatePageVisibility(InstallerApp& app)
{
    const bool is_cfg = app.m_page == ViewPage::Config;
    const bool is_prog = app.m_page == ViewPage::Progress;
    const bool is_fin = app.m_page == ViewPage::Finish;

    const std::array<HWND, 15> cfg_ctrls = {
        app.m_lbl_scope_hdr,     app.m_rad_user,
        app.m_rad_user_lbl,      app.m_rad_machine,
        app.m_rad_machine_lbl,   app.m_lbl_other_scope,
        app.m_lbl_dir_hdr,       app.m_edit_dir,
        app.m_btn_browse,        app.m_lbl_dir_status,
        app.m_lbl_shortcuts_hdr, app.m_chk_start_menu,
        app.m_chk_start_menu_lbl, app.m_chk_desktop,
        app.m_chk_desktop_lbl,
    };
    const std::array<HWND, 3> prog_ctrls = {
        app.m_lbl_prog_status,
        app.m_progress_bar,
        app.m_lbl_prog_detail,
    };
    const std::array<HWND, 2> fin_ctrls = {
        app.m_lbl_fin_title,
        app.m_lbl_fin_detail,
    };
    const std::array<HWND, 2> launch_ctrls = {
        app.m_chk_launch,
        app.m_chk_launch_lbl,
    };

    showControls(cfg_ctrls, is_cfg);
    showControl(app.m_lbl_size, is_cfg);
    showControls(prog_ctrls, is_prog);
    showControls(fin_ctrls, is_fin);
    showControls(launch_ctrls, is_fin && app.m_finished_ok);

    if (is_cfg)
    {
        showControl(app.m_btn_primary, true);
        showControl(app.m_btn_secondary, true);
        EnableWindow(app.m_btn_secondary, TRUE);
        SetWindowTextW(app.m_btn_secondary, loadString(IDS_BTN_CANCEL).c_str());
        safeEnableControl(app.m_btn_primary, false, app.m_btn_secondary);
        setButtonShield(app.m_btn_primary, false);
        SetWindowTextW(app.m_btn_primary, loadString(IDS_BTN_INSTALL).c_str());
        enqueueDirectoryInspection(app);
    }
    else if (is_prog)
    {
        showControl(app.m_btn_primary, true);
        showControl(app.m_btn_secondary, true);
        EnableWindow(app.m_btn_secondary, TRUE);
        SetWindowTextW(app.m_btn_secondary, loadString(IDS_BTN_CANCEL).c_str());
        safeEnableControl(app.m_btn_primary, false, app.m_btn_secondary);
        setButtonShield(app.m_btn_primary, false);
        SetWindowTextW(app.m_btn_primary,
                       loadString(IDS_BTN_INSTALLING).c_str());
        SetFocus(app.m_btn_secondary);
    }
    else if (is_fin)
    {
        setButtonShield(app.m_btn_primary, false);
        showControl(app.m_btn_primary, true);
        EnableWindow(app.m_btn_primary, TRUE);
        if (app.m_finished_ok)
        {
            SetWindowTextW(app.m_btn_primary,
                           loadString(IDS_BTN_FINISH).c_str());
            showControl(app.m_btn_secondary, false);
            SetFocus(app.m_btn_primary);
        }
        else
        {
            SetWindowTextW(app.m_btn_primary, loadString(IDS_BTN_BACK).c_str());
            showControl(app.m_btn_secondary, true);
            EnableWindow(app.m_btn_secondary, TRUE);
            SetWindowTextW(app.m_btn_secondary,
                           loadString(IDS_BTN_CLOSE).c_str());
            SetFocus(app.m_btn_primary);
        }
    }

    const UINT dpi = app.m_chrome.m_dpi;
    constexpr int k_x = k_sidebar_width + 20;
    constexpr int k_w = k_client_width - k_sidebar_width - 40;
    if (is_fin && app.m_finished_ok)
    {
        moveControl(app.m_btn_primary, k_x + k_w - 122, k_footer_top + 14, 122,
                    28, dpi);
    }
    else
    {
        moveControl(app.m_btn_primary, k_x + k_w - 230, k_footer_top + 14, 122,
                    28, dpi);
        moveControl(app.m_btn_secondary, k_x + k_w - 100, k_footer_top + 14,
                    100, 28, dpi);
    }

    InvalidateRect(app.m_chrome.m_hwnd, nullptr, TRUE);
}

void applyLayout(InstallerApp& app) noexcept
{
    const UINT dpi = app.m_chrome.m_dpi;
    constexpr int k_x = k_sidebar_width + 20;
    constexpr int k_w = k_client_width - k_sidebar_width - 40;

    RECT client{};
    GetClientRect(app.m_chrome.m_hwnd, &client);
    const int banner_h = client.bottom > 0
                             ? client.bottom
                             : scaleDpi(k_client_height, dpi);
    app.m_chrome.reloadBannerBitmap(scaleDpi(k_sidebar_width, dpi), banner_h);

    // Header
    moveControl(app.m_lbl_title, k_x + 54, 15, k_w - 54, 24, dpi);
    moveControl(app.m_lbl_subtitle, k_x + 54, 41, k_w - 54, 20, dpi);

    // Config
    moveControl(app.m_lbl_scope_hdr, k_x, 84, k_w, 18, dpi);
    moveControl(app.m_rad_user, k_x, 106, 18, 18, dpi);
    moveControl(app.m_rad_user_lbl, k_x + 24, 106, k_w - 24, 18, dpi);
    moveControl(app.m_rad_machine, k_x, 128, 18, 18, dpi);
    moveControl(app.m_rad_machine_lbl, k_x + 24, 128, k_w - 24, 28, dpi);
    moveControl(app.m_lbl_other_scope, k_x, 158, k_w, 18, dpi);

    moveControl(app.m_lbl_dir_hdr, k_x, 180, k_w, 18, dpi);
    moveControl(app.m_edit_dir, k_x, 201, k_w - 102, 24, dpi);
    moveControl(app.m_btn_browse, k_x + k_w - 94, 200, 94, 26, dpi);
    moveControl(app.m_lbl_dir_status, k_x, 230, k_w, 56, dpi);

    moveControl(app.m_lbl_shortcuts_hdr, k_x, 292, k_w, 18, dpi);
    moveControl(app.m_chk_start_menu, k_x, 314, 18, 18, dpi);
    moveControl(app.m_chk_start_menu_lbl, k_x + 24, 314, k_w - 24, 18, dpi);
    moveControl(app.m_chk_desktop, k_x, 336, 18, 18, dpi);
    moveControl(app.m_chk_desktop_lbl, k_x + 24, 336, k_w - 24, 18, dpi);

    // Progress
    moveControl(app.m_lbl_prog_status, k_x, 114, k_w, 22, dpi);
    moveControl(app.m_progress_bar, k_x, 142, k_w, 22, dpi);
    moveControl(app.m_lbl_prog_detail, k_x, 174, k_w, 40, dpi);

    // Finish
    moveControl(app.m_lbl_fin_title, k_x, 98, k_w, 24, dpi);
    moveControl(app.m_lbl_fin_detail, k_x, 128, k_w, 116, dpi);
    moveControl(app.m_chk_launch, k_x, 254, 18, 18, dpi);
    moveControl(app.m_chk_launch_lbl, k_x + 24, 254, k_w - 24, 18, dpi);

    // Footer
    moveControl(app.m_lbl_size, k_x, k_footer_top + 19, k_w - 238, 20, dpi);
    if (app.m_page == ViewPage::Finish && app.m_finished_ok)
    {
        moveControl(app.m_btn_primary, k_x + k_w - 122, k_footer_top + 14, 122,
                    28, dpi);
    }
    else
    {
        moveControl(app.m_btn_primary, k_x + k_w - 230, k_footer_top + 14, 122,
                    28, dpi);
        moveControl(app.m_btn_secondary, k_x + k_w - 100, k_footer_top + 14,
                    100, 28, dpi);
    }
}

void applyFontsAndTheme(InstallerApp& app) noexcept
{
    const UIFonts prev_fonts = app.m_chrome.m_fonts.recreate(app.m_chrome.m_dpi);
    const bool dark = pmc::isSystemDarkMode();
    app.m_chrome.m_theme.reset(dark);
    pmc::applyWindowDarkMode(app.m_chrome.m_hwnd, dark);
    app.m_chrome.reloadHeaderIcon();

    const std::array<HWND, 2> title_ctrls = {
        app.m_lbl_title,
        app.m_lbl_fin_title,
    };
    const std::array<HWND, 3> section_ctrls = {
        app.m_lbl_scope_hdr,
        app.m_lbl_dir_hdr,
        app.m_lbl_shortcuts_hdr,
    };
    const std::array<HWND, 4> small_ctrls = {
        app.m_lbl_other_scope,
        app.m_lbl_dir_status,
        app.m_lbl_prog_detail,
        app.m_lbl_size,
    };
    const std::array<HWND, 17> body_ctrls = {
        app.m_lbl_subtitle,     app.m_rad_user,
        app.m_rad_user_lbl,     app.m_rad_machine,
        app.m_rad_machine_lbl,  app.m_edit_dir,
        app.m_btn_browse,       app.m_chk_start_menu,
        app.m_chk_start_menu_lbl, app.m_chk_desktop,
        app.m_chk_desktop_lbl,  app.m_lbl_prog_status,
        app.m_lbl_fin_detail,   app.m_chk_launch,
        app.m_chk_launch_lbl,   app.m_btn_primary,
        app.m_btn_secondary,
    };
    const std::array<HWND, 9> themed_ctrls = {
        app.m_edit_dir,       app.m_btn_browse, app.m_btn_primary,
        app.m_btn_secondary,  app.m_rad_user,   app.m_rad_machine,
        app.m_chk_start_menu, app.m_chk_desktop, app.m_chk_launch,
    };

    setControlsFont(title_ctrls, app.m_chrome.m_fonts.m_title);
    setControlsFont(section_ctrls, app.m_chrome.m_fonts.m_section);
    setControlsFont(small_ctrls, app.m_chrome.m_fonts.m_small);
    setControlsFont(body_ctrls, app.m_chrome.m_fonts.m_body);
    applyControlsTheme(themed_ctrls, dark);
    (void)prev_fonts;
}

void onInstallerDpiRefresh(void* ctx) noexcept
{
    auto* app = static_cast<InstallerApp*>(ctx);
    if (app != nullptr)
    {
        applyFontsAndTheme(*app);
        applyLayout(*app);
    }
}

bool onWorkerProgress(void* ctx, const OperationProgress& prog)
{
    auto* app = static_cast<InstallerApp*>(ctx);
    if (app == nullptr ||
        app->m_cancel_requested.load(std::memory_order_relaxed))
    {
        return false;
    }
    postProgressMessage(app->m_chrome.m_hwnd, k_wm_progress, prog.m_status,
                        prog.m_percent);
    return true;
}

DWORD WINAPI installWorkerThread(LPVOID param)
{
    const HRESULT com_hr = CoInitializeEx(
        nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
    auto* app = static_cast<InstallerApp*>(param);
    ProgressSink sink;
    sink.m_callback = onWorkerProgress;
    sink.m_ctx = app;

    auto res = performInstall(app->m_active_plan, sink);
    auto done = std::make_unique<DonePayload>();
    if (res)
    {
        done->m_success = true;
        done->m_report = std::move(res).value();
    }
    else
    {
        done->m_success = false;
        done->m_error = res.error();
    }

    if (PostMessageW(app->m_chrome.m_hwnd, k_wm_done, 0,
                     pmc::bitCast<LPARAM>(done.get())))
    {
        (void)done.release();
    }
    if (SUCCEEDED(com_hr))
    {
        CoUninitialize();
    }
    return 0;
}

void startInstallation(InstallerApp& app)
{
    EnterCriticalSection(&app.m_inspect_lock);
    const bool inspect_in_flight =
        app.m_applied_inspect_seq != app.m_inspect_seq;
    LeaveCriticalSection(&app.m_inspect_lock);
    if (inspect_in_flight)
    {
        app.m_start_after_inspect = true;
        safeEnableControl(app.m_btn_primary, false, app.m_btn_secondary);
        return;
    }
    if (!app.m_inspection.m_valid)
    {
        return;
    }

    InstallerSession& sess = *app.m_session;
    sess.m_start_menu = isChecked(app.m_chk_start_menu);
    sess.m_desktop = isChecked(app.m_chk_desktop);

    if (needsElevationForCurrent(app))
    {
        InstallerCLIOptions opts;
        opts.m_scope = sess.m_scope;
        opts.m_install_dir = app.m_inspection.m_normalized_dir;
        opts.m_start_menu = sess.m_start_menu;
        opts.m_desktop = sess.m_desktop;
        opts.m_no_uninstaller = !sess.m_create_uninstaller;
        opts.m_launch_after = sess.m_launch_after;

        const std::wstring args = buildInstallerRelaunchArgs(opts);
        auto elev =
            relaunchElevatedAndWait(sess.m_self_exe, args, app.m_chrome.m_hwnd);
        if (!elev)
        {
            showErrorBox(app.m_chrome.m_hwnd, elev.error());
            return;
        }
        if (elev.value().has_value())
        {
            app.m_relaunched_elevated = true;
            app.m_elevated_exit_code = *elev.value();
            DestroyWindow(app.m_chrome.m_hwnd);
        }
        return;
    }

    bool force_close = false;
    const auto live_running =
        findProcessesInDirectory(app.m_inspection.m_normalized_dir);
    if (!live_running.empty())
    {
        const std::wstring prompt = formatString(
            IDS_INST_CLOSE_RUNNING_PROMPT, {InstallerConfig::k_app_name});
        const int choice = MessageBoxW(
            app.m_chrome.m_hwnd, prompt.c_str(), InstallerConfig::k_app_name_z,
            MB_YESNO | MB_ICONQUESTION);
        if (choice != IDYES)
        {
            return;
        }
        force_close = true;
    }

    app.m_active_plan = InstallPlan{};
    app.m_active_plan.m_archive_path = sess.m_self_exe;
    app.m_active_plan.m_install_dir = app.m_inspection.m_normalized_dir;
    app.m_active_plan.m_scope = sess.m_scope;
    app.m_active_plan.m_create_start_menu = sess.m_start_menu;
    app.m_active_plan.m_create_desktop = sess.m_desktop;
    app.m_active_plan.m_create_uninstaller = sess.m_create_uninstaller;
    app.m_active_plan.m_force_close_running = force_close;

    app.m_cancel_requested.store(false, std::memory_order_relaxed);
    app.m_cancel_locked = false;
    app.m_page = ViewPage::Progress;
    SetWindowTextW(app.m_lbl_prog_status,
                   loadString(IDS_INST_PREPARING).c_str());
    const std::wstring dest_text =
        formatString(IDS_INST_DESTINATION, {app.m_active_plan.m_install_dir});
    SetWindowTextW(app.m_lbl_prog_detail, dest_text.c_str());
    SendMessageW(app.m_progress_bar, PBM_SETRANGE, 0, MAKELPARAM(0, 100));
    SendMessageW(app.m_progress_bar, PBM_SETPOS, 0, 0);
    updatePageVisibility(app);

    app.m_worker_thread.reset(
        CreateThread(nullptr, 0, installWorkerThread, &app, 0, nullptr));
    if (!app.m_worker_thread)
    {
        app.m_finished_ok = false;
        app.m_page = ViewPage::Finish;
        SetWindowTextW(app.m_lbl_fin_title,
                       loadString(IDS_INST_FAILED_TITLE).c_str());
        SetWindowTextW(app.m_lbl_fin_detail,
                       loadString(IDS_INST_WORKER_FAILED).c_str());
        updatePageVisibility(app);
    }
}

void onScopeSelected(InstallerApp& app, InstallScope scope)
{
    InstallerSession& sess = *app.m_session;
    sess.m_scope = scope;
    setChecked(app.m_rad_user, scope == InstallScope::User);
    setChecked(app.m_rad_machine, scope == InstallScope::Machine);
    syncRadioTabStop(app);

    if (!sess.m_custom_dir_edited)
    {
        std::wstring next_dir;
        if (scope == InstallScope::Machine &&
            sess.m_existing_machine.has_value())
        {
            next_dir = *sess.m_existing_machine;
        }
        else if (scope == InstallScope::User &&
                 sess.m_existing_user.has_value())
        {
            next_dir = *sess.m_existing_user;
        }
        else
        {
            auto def = getDefaultInstallDir(scope);
            if (def)
            {
                next_dir = def.value();
            }
        }
        if (!next_dir.empty())
        {
            sess.m_install_dir = next_dir;
            app.m_updating_edit = true;
            SetWindowTextW(app.m_edit_dir, sess.m_install_dir.c_str());
            app.m_updating_edit = false;

            if (!sess.m_cli.m_start_menu.has_value())
            {
                const bool target_exists =
                    fileExists(joinPath(next_dir, InstallerConfig::k_binary_name)) ||
                    fileExists(
                        joinPath(next_dir, InstallerConfig::k_cli_binary_name)) ||
                    fileExists(
                        joinPath(next_dir, InstallerConfig::k_manifest_name));
                setChecked(app.m_chk_start_menu, !target_exists);
            }
        }
    }

    app.m_start_after_inspect = false;
    enqueueDirectoryInspection(app);
}

void initControls(InstallerApp& app)
{
    HWND h = app.m_chrome.m_hwnd;
    HINSTANCE inst = app.m_chrome.m_instance;
    const InstallerSession& sess = *app.m_session;

    app.m_lbl_title = createChildControl(
        h, inst, L"STATIC", L"", WS_VISIBLE | SS_LEFT | SS_NOPREFIX);
    app.m_lbl_subtitle = createChildControl(
        h, inst, L"STATIC", L"", WS_VISIBLE | SS_LEFT | SS_NOPREFIX);

    app.m_lbl_scope_hdr = createChildControl(
        h, inst, L"STATIC", loadString(IDS_INST_SCOPE_HEADER).c_str(),
        SS_LEFT | SS_NOPREFIX);
    app.m_rad_user = createChildControl(
        h, inst, L"BUTTON", loadString(IDS_INST_SCOPE_USER_ACCESS).c_str(),
        WS_TABSTOP | WS_GROUP | BS_AUTORADIOBUTTON, k_id_radio_user);
    app.m_rad_machine = createChildControl(
        h, inst, L"BUTTON", loadString(IDS_INST_SCOPE_MACHINE_ACCESS).c_str(),
        BS_AUTORADIOBUTTON, k_id_radio_machine);
    app.m_rad_user_lbl = createChildControl(
        h, inst, L"STATIC", loadString(IDS_INST_SCOPE_USER_LABEL).c_str(),
        WS_GROUP | SS_LEFT | SS_NOTIFY, k_id_radio_user_lbl);
    app.m_rad_machine_lbl = createChildControl(
        h, inst, L"STATIC", loadString(IDS_INST_SCOPE_MACHINE_LABEL).c_str(),
        SS_LEFT | SS_NOTIFY, k_id_radio_machine_lbl);
    app.m_lbl_other_scope = createChildControl(
        h, inst, L"STATIC", L"", SS_LEFT | SS_PATHELLIPSIS | SS_NOPREFIX);

    app.m_lbl_dir_hdr = createChildControl(
        h, inst, L"STATIC", loadString(IDS_INST_DIR_HEADER).c_str(),
        WS_GROUP | SS_LEFT | SS_NOPREFIX);
    app.m_updating_edit = true;
    app.m_edit_dir = createChildControl(
        h, inst, L"EDIT", sess.m_install_dir.c_str(),
        WS_TABSTOP | WS_GROUP | ES_LEFT | ES_AUTOHSCROLL, k_id_edit_dir,
        WS_EX_CLIENTEDGE);
    app.m_updating_edit = false;
    app.m_btn_browse = createChildControl(
        h, inst, L"BUTTON", loadString(IDS_BTN_BROWSE).c_str(),
        WS_TABSTOP | BS_PUSHBUTTON, k_id_btn_browse);
    app.m_lbl_dir_status =
        createChildControl(h, inst, L"STATIC", L"", SS_LEFT | SS_NOPREFIX);

    app.m_lbl_shortcuts_hdr = createChildControl(
        h, inst, L"STATIC", loadString(IDS_INST_SHORTCUTS_HEADER).c_str(),
        SS_LEFT | SS_NOPREFIX);
    const std::wstring sm_str = loadString(IDS_INST_SHORTCUT_STARTMENU);
    app.m_chk_start_menu = createChildControl(
        h, inst, L"BUTTON", sm_str.c_str(), WS_TABSTOP | BS_AUTOCHECKBOX,
        k_id_chk_start_menu);
    app.m_chk_start_menu_lbl = createChildControl(
        h, inst, L"STATIC", sm_str.c_str(), SS_LEFT | SS_NOTIFY,
        k_id_chk_start_menu_lbl);
    const std::wstring desk_str = loadString(IDS_INST_SHORTCUT_DESKTOP);
    app.m_chk_desktop = createChildControl(
        h, inst, L"BUTTON", desk_str.c_str(), WS_TABSTOP | BS_AUTOCHECKBOX,
        k_id_chk_desktop);
    app.m_chk_desktop_lbl = createChildControl(
        h, inst, L"STATIC", desk_str.c_str(), SS_LEFT | SS_NOTIFY,
        k_id_chk_desktop_lbl);

    app.m_lbl_prog_status = createChildControl(
        h, inst, L"STATIC", L"", SS_LEFT | SS_ENDELLIPSIS | SS_NOPREFIX);
    app.m_progress_bar =
        createChildControl(h, inst, PROGRESS_CLASSW, L"", PBS_SMOOTH);
    app.m_lbl_prog_detail = createChildControl(
        h, inst, L"STATIC", L"", SS_LEFT | SS_PATHELLIPSIS | SS_NOPREFIX);

    app.m_lbl_fin_title =
        createChildControl(h, inst, L"STATIC", L"", SS_LEFT | SS_NOPREFIX);
    app.m_lbl_fin_detail =
        createChildControl(h, inst, L"STATIC", L"", SS_LEFT | SS_NOPREFIX);
    const std::wstring launch_text =
        formatString(IDS_INST_LAUNCH_APP, {InstallerConfig::k_app_name});
    app.m_chk_launch = createChildControl(
        h, inst, L"BUTTON", launch_text.c_str(), WS_TABSTOP | BS_AUTOCHECKBOX,
        k_id_chk_launch);
    app.m_chk_launch_lbl = createChildControl(
        h, inst, L"STATIC", launch_text.c_str(), SS_LEFT | SS_NOTIFY,
        k_id_chk_launch_lbl);

    const std::wstring req_size =
        formatByteSize(sess.m_archive.m_total_uncompressed);
    const std::wstring size_text =
        formatString(IDS_INST_REQUIRED_SPACE, {req_size});
    app.m_lbl_size = createChildControl(
        h, inst, L"STATIC", size_text.c_str(),
        WS_VISIBLE | SS_LEFT | SS_NOPREFIX);
    app.m_btn_primary = createChildControl(
        h, inst, L"BUTTON", loadString(IDS_BTN_INSTALL).c_str(),
        WS_VISIBLE | WS_TABSTOP | BS_DEFPUSHBUTTON, k_id_btn_primary);
    app.m_btn_secondary = createChildControl(
        h, inst, L"BUTTON", loadString(IDS_BTN_CANCEL).c_str(),
        WS_VISIBLE | WS_TABSTOP | BS_PUSHBUTTON, k_id_btn_secondary);

    setChecked(app.m_rad_user, sess.m_scope == InstallScope::User);
    setChecked(app.m_rad_machine, sess.m_scope == InstallScope::Machine);
    syncRadioTabStop(app);
    setChecked(app.m_chk_start_menu, sess.m_start_menu);
    setChecked(app.m_chk_desktop, sess.m_desktop);
    setChecked(app.m_chk_launch, sess.m_launch_after);

    bindFocusLabel(app.m_rad_user, app.m_rad_user_lbl);
    bindFocusLabel(app.m_rad_machine, app.m_rad_machine_lbl);
    bindFocusLabel(app.m_chk_start_menu, app.m_chk_start_menu_lbl);
    bindFocusLabel(app.m_chk_desktop, app.m_chk_desktop_lbl);
    bindFocusLabel(app.m_chk_launch, app.m_chk_launch_lbl);

    applyFontsAndTheme(app);
    applyLayout(app);
    updatePageVisibility(app);
    SetFocus(sess.m_scope == InstallScope::Machine ? app.m_rad_machine
                                                   : app.m_rad_user);
}

void handleBrowseFolder(InstallerApp& app)
{
    InstallerSession& sess = *app.m_session;
    auto picked = pickFolderDialog(app.m_chrome.m_hwnd, sess.m_install_dir);
    if (!picked)
    {
        showErrorBox(app.m_chrome.m_hwnd, picked.error());
        return;
    }
    if (!picked.value().has_value())
    {
        return;
    }

    std::wstring chosen = *picked.value();
    const std::wstring app_suffix =
        L"\\" + std::wstring(InstallerConfig::k_app_name);
    const bool has_existing =
        fileExists(joinPath(chosen, InstallerConfig::k_manifest_name)) ||
        fileExists(joinPath(chosen, InstallerConfig::k_binary_name)) ||
        fileExists(joinPath(chosen, InstallerConfig::k_cli_binary_name));
    if (!endsWithIgnoreCase(chosen, app_suffix) &&
        (isForbiddenInstallDir(chosen) ||
         (!has_existing && countTopLevelEntries(chosen) > 0)))
    {
        chosen = joinPath(chosen, InstallerConfig::k_app_name);
    }

    sess.m_install_dir = chosen;
    sess.m_custom_dir_edited = true;
    app.m_updating_edit = true;
    SetWindowTextW(app.m_edit_dir, sess.m_install_dir.c_str());
    app.m_updating_edit = false;
    app.m_start_after_inspect = false;
    enqueueDirectoryInspection(app);
}

LRESULT handleCtlColorStatic(const InstallerApp& app, WPARAM wparam,
                             LPARAM lparam) noexcept
{
    HDC dc = pmc::bitCast<HDC>(wparam);
    HWND ctrl = pmc::bitCast<HWND>(lparam);
    const UITheme& theme = app.m_chrome.m_theme;
    const bool in_header =
        ctrl == app.m_lbl_title || ctrl == app.m_lbl_subtitle;
    SetBkColor(dc, in_header ? theme.m_header_bg : theme.m_window_bg);

    COLORREF fg = theme.m_text;
    if (ctrl == app.m_lbl_subtitle || ctrl == app.m_lbl_other_scope ||
        ctrl == app.m_lbl_prog_detail || ctrl == app.m_lbl_size)
    {
        fg = theme.m_muted_text;
    }
    else if (ctrl == app.m_lbl_dir_status)
    {
        switch (app.m_status_severity)
        {
            case StatusSeverity::Normal:
                fg = theme.m_muted_text;
                break;
            case StatusSeverity::Accent:
                fg = theme.m_accent_text;
                break;
            case StatusSeverity::Warning:
                fg = theme.m_warning_text;
                break;
            case StatusSeverity::Error:
                fg = theme.m_error_text;
                break;
        }
    }
    else if (ctrl == app.m_lbl_fin_title)
    {
        fg = app.m_finished_ok ? theme.m_success_text : theme.m_error_text;
    }
    SetTextColor(dc, fg);
    return pmc::bitCast<LRESULT>(in_header ? theme.m_header_brush
                                           : theme.m_window_brush);
}

bool handleCommand(InstallerApp& app, HWND hwnd, int id, int code)
{
    InstallerSession& sess = *app.m_session;
    const bool label_click = (code == STN_CLICKED || code == STN_DBLCLK);

    if ((id == k_id_radio_user && code == BN_CLICKED) ||
        (id == k_id_radio_user_lbl && label_click))
    {
        SetFocus(app.m_rad_user);
        onScopeSelected(app, InstallScope::User);
        return true;
    }
    if ((id == k_id_radio_machine && code == BN_CLICKED) ||
        (id == k_id_radio_machine_lbl && label_click))
    {
        SetFocus(app.m_rad_machine);
        onScopeSelected(app, InstallScope::Machine);
        return true;
    }

    if (label_click)
    {
        const std::array<CheckboxLabelBinding, 3> bindings = {{
            {k_id_chk_start_menu_lbl, app.m_chk_start_menu},
            {k_id_chk_desktop_lbl, app.m_chk_desktop},
            {k_id_chk_launch_lbl, app.m_chk_launch},
        }};
        for (const CheckboxLabelBinding& binding : bindings)
        {
            if (id == binding.m_label_id)
            {
                SetFocus(binding.m_checkbox);
                setChecked(binding.m_checkbox, !isChecked(binding.m_checkbox));
                return true;
            }
        }
    }

    if (id == k_id_edit_dir && code == EN_CHANGE && !app.m_updating_edit &&
        app.m_edit_dir != nullptr)
    {
        std::wstring edited = getWindowTextString(app.m_edit_dir);
        if (edited != sess.m_install_dir)
        {
            sess.m_install_dir = std::move(edited);
            sess.m_custom_dir_edited = true;
            app.m_start_after_inspect = false;
            enqueueDirectoryInspection(app);
        }
        return true;
    }
    if (id == k_id_btn_browse && code == BN_CLICKED)
    {
        handleBrowseFolder(app);
        return true;
    }
    if (id == k_id_btn_primary && code == BN_CLICKED)
    {
        if (app.m_page == ViewPage::Config)
        {
            startInstallation(app);
        }
        else if (app.m_page == ViewPage::Finish)
        {
            if (app.m_finished_ok)
            {
                if (isChecked(app.m_chk_launch))
                {
                    const std::wstring exe = joinPath(
                        app.m_active_plan.m_install_dir,
                        InstallerConfig::k_binary_name);
                    if (auto launch_res = launchApplicationDeElevated(
                            exe, app.m_active_plan.m_install_dir);
                        !launch_res)
                    {
                        showErrorBox(hwnd, launch_res.error());
                    }
                }
                DestroyWindow(hwnd);
            }
            else
            {
                app.m_page = ViewPage::Config;
                updatePageVisibility(app);
            }
        }
        return true;
    }
    if (id == k_id_btn_secondary && code == BN_CLICKED)
    {
        if (app.m_page == ViewPage::Progress)
        {
            if (!app.m_cancel_locked)
            {
                app.m_cancel_requested.store(true, std::memory_order_relaxed);
                safeEnableControl(app.m_btn_secondary, false);
                SetWindowTextW(app.m_lbl_prog_status,
                               loadString(IDS_BTN_CANCELLING).c_str());
            }
        }
        else
        {
            DestroyWindow(hwnd);
        }
        return true;
    }
    return false;
}

void handleWorkerDone(InstallerApp& app, std::unique_ptr<DonePayload> done)
{
    if (app.m_worker_thread)
    {
        WaitForSingleObject(app.m_worker_thread.get(), INFINITE);
        app.m_worker_thread.reset();
    }
    app.m_page = ViewPage::Finish;
    app.m_finished_ok = done != nullptr && done->m_success;
    if (app.m_finished_ok)
    {
        const std::wstring title = formatString(
            done->m_report.m_was_upgrade ? IDS_INST_DONE_UPDATED
                                         : IDS_INST_DONE_INSTALLED,
            {InstallerConfig::k_app_name, InstallerConfig::k_version_name});
        const std::wstring file_cnt =
            std::to_wstring(done->m_report.m_files_installed);
        const std::wstring byte_str =
            formatByteSize(done->m_report.m_bytes_installed);
        std::wstring detail = formatString(
            IDS_INST_DONE_DETAIL,
            {done->m_report.m_install_dir, file_cnt, byte_str});
        if (done->m_report.m_stale_files_removed > 0)
        {
            const std::wstring stale_cnt =
                std::to_wstring(done->m_report.m_stale_files_removed);
            detail += formatString(IDS_INST_DONE_STALE, {stale_cnt});
        }
        SetWindowTextW(app.m_lbl_fin_title, title.c_str());
        SetWindowTextW(app.m_lbl_fin_detail, detail.c_str());
    }
    else
    {
        SetWindowTextW(app.m_lbl_fin_title,
                       loadString(IDS_INST_FAILED_TITLE).c_str());
        const std::wstring err =
            done != nullptr ? done->m_error : loadString(IDS_ERR_UNKNOWN);
        SetWindowTextW(app.m_lbl_fin_detail, err.c_str());
    }
    updatePageVisibility(app);
}

LRESULT CALLBACK installerWndProc(HWND hwnd, UINT msg, WPARAM wparam,
                                  LPARAM lparam)
{
    auto* app =
        pmc::bitCast<InstallerApp*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));

    switch (msg)
    {
        case WM_NCCREATE:
        {
            const auto* cs = pmc::bitCast<const CREATESTRUCTW*>(lparam);
            SetWindowLongPtrW(hwnd, GWLP_USERDATA,
                              pmc::bitCast<LONG_PTR>(cs->lpCreateParams));
            return TRUE;
        }

        case WM_CREATE:
        {
            if (app != nullptr)
            {
                app->m_chrome.m_hwnd = hwnd;
                app->m_chrome.m_dpi = getWindowDpi(hwnd);
                if (app->m_session->m_cli.m_elevated &&
                    app->m_session->m_is_elevated)
                {
                    app->m_start_after_inspect = true;
                }
                initControls(*app);
                EnterCriticalSection(&app->m_inspect_lock);
                const bool already_done =
                    app->m_applied_inspect_seq == app->m_inspect_seq;
                LeaveCriticalSection(&app->m_inspect_lock);
                if (already_done && app->m_start_after_inspect)
                {
                    app->m_start_after_inspect = false;
                    if (app->m_inspection.m_valid &&
                        !needsElevationForCurrent(*app))
                    {
                        PostMessageW(hwnd, WM_COMMAND,
                                     MAKEWPARAM(k_id_btn_primary, BN_CLICKED),
                                     0);
                    }
                }
            }
            return 0;
        }

        case DM_GETDEFID:
        {
            if (app != nullptr && app->m_btn_primary != nullptr &&
                IsWindowVisible(app->m_btn_primary) &&
                IsWindowEnabled(app->m_btn_primary))
            {
                return MAKELRESULT(k_id_btn_primary, DC_HASDEFID);
            }
            return 0;
        }

        case WM_ACTIVATE:
        {
            if (app != nullptr)
            {
                if (LOWORD(wparam) == WA_INACTIVE)
                {
                    HWND focused = GetFocus();
                    if (focused != nullptr && IsChild(hwnd, focused))
                    {
                        app->m_saved_focus = focused;
                    }
                }
                else if (app->m_saved_focus != nullptr &&
                         IsWindow(app->m_saved_focus) &&
                         IsWindowVisible(app->m_saved_focus) &&
                         IsWindowEnabled(app->m_saved_focus))
                {
                    SetFocus(app->m_saved_focus);
                }
            }
            return 0;
        }

        case WM_ERASEBKGND:
            return 1;

        case WM_DPICHANGED:
        {
            if (app != nullptr)
            {
                app->m_chrome.m_dpi = HIWORD(wparam);
                const auto* suggested = pmc::bitCast<const RECT*>(lparam);
                RECT adj = {0, 0, scaleDpi(k_client_width, app->m_chrome.m_dpi),
                            scaleDpi(k_client_height, app->m_chrome.m_dpi)};
                const DWORD style =
                    static_cast<DWORD>(GetWindowLongPtrW(hwnd, GWL_STYLE));
                const DWORD exstyle =
                    static_cast<DWORD>(GetWindowLongPtrW(hwnd, GWL_EXSTYLE));
                adjustWindowRectForDpi(adj, style, exstyle,
                                       app->m_chrome.m_dpi);
                SetWindowPos(hwnd, nullptr, suggested->left, suggested->top,
                             adj.right - adj.left, adj.bottom - adj.top,
                             SWP_NOZORDER | SWP_NOACTIVATE);
                applyFontsAndTheme(*app);
                applyLayout(*app);
                InvalidateRect(hwnd, nullptr, TRUE);
            }
            return 0;
        }

        case WM_SYSCOLORCHANGE:
        case WM_THEMECHANGED:
        {
            if (app != nullptr)
            {
                applyFontsAndTheme(*app);
                RedrawWindow(hwnd, nullptr, nullptr,
                             RDW_INVALIDATE | RDW_ERASE | RDW_FRAME |
                                 RDW_ALLCHILDREN);
            }
            return 0;
        }

        case WM_SETTINGCHANGE:
        {
            if (app != nullptr && isThemeSettingChange(lparam))
            {
                applyFontsAndTheme(*app);
                RedrawWindow(hwnd, nullptr, nullptr,
                             RDW_INVALIDATE | RDW_ERASE | RDW_FRAME |
                                 RDW_ALLCHILDREN);
            }
            return 0;
        }

        case WM_PAINT:
        {
            if (app != nullptr)
            {
                paintWizardBackground(hwnd, app->m_chrome, k_header_height,
                                      k_footer_top, k_sidebar_width);
            }
            return 0;
        }

        case WM_CTLCOLORSTATIC:
            if (app != nullptr)
            {
                return handleCtlColorStatic(*app, wparam, lparam);
            }
            break;

        case WM_CTLCOLOREDIT:
            if (app != nullptr)
            {
                HDC dc = pmc::bitCast<HDC>(wparam);
                SetBkColor(dc, app->m_chrome.m_theme.m_input_bg);
                SetTextColor(dc, app->m_chrome.m_theme.m_text);
                return pmc::bitCast<LRESULT>(
                    app->m_chrome.m_theme.m_input_brush);
            }
            break;

        case WM_CTLCOLORBTN:
            if (app != nullptr)
            {
                HDC dc = pmc::bitCast<HDC>(wparam);
                SetBkColor(dc, app->m_chrome.m_theme.m_window_bg);
                SetTextColor(dc, app->m_chrome.m_theme.m_text);
                return pmc::bitCast<LRESULT>(
                    app->m_chrome.m_theme.m_window_brush);
            }
            break;

        case WM_COMMAND:
            if (app != nullptr &&
                handleCommand(*app, hwnd, LOWORD(wparam), HIWORD(wparam)))
            {
                return 0;
            }
            break;

        case k_wm_inspect_done:
        {
            std::unique_ptr<AsyncInspectResult> res(
                pmc::bitCast<AsyncInspectResult*>(lparam));
            if (app != nullptr && res != nullptr &&
                app->m_page == ViewPage::Config)
            {
                EnterCriticalSection(&app->m_inspect_lock);
                const bool is_latest = res->m_seq == app->m_inspect_seq;
                LeaveCriticalSection(&app->m_inspect_lock);
                if (is_latest)
                {
                    applyDirectoryInspection(*app, std::move(res->m_inspection),
                                             res->m_seq);
                    if (app->m_start_after_inspect)
                    {
                        app->m_start_after_inspect = false;
                        if (app->m_inspection.m_valid &&
                            (!app->m_session->m_cli.m_elevated ||
                             !needsElevationForCurrent(*app)))
                        {
                            startInstallation(*app);
                        }
                    }
                }
            }
            return 0;
        }

        case k_wm_progress:
        {
            std::unique_ptr<ProgressMessage> payload(
                pmc::bitCast<ProgressMessage*>(lparam));
            if (app != nullptr && payload != nullptr &&
                app->m_page == ViewPage::Progress)
            {
                if (!app->m_cancel_requested.load(std::memory_order_relaxed))
                {
                    SetWindowTextW(app->m_lbl_prog_status,
                                   payload->m_status.c_str());
                }
                SendMessageW(app->m_progress_bar, PBM_SETPOS,
                             static_cast<WPARAM>(payload->m_percent), 0);
                if (payload->m_percent >= 85)
                {
                    app->m_cancel_locked = true;
                    safeEnableControl(app->m_btn_secondary, false);
                }
            }
            return 0;
        }

        case k_wm_done:
        {
            std::unique_ptr<DonePayload> done(
                pmc::bitCast<DonePayload*>(lparam));
            if (app != nullptr)
            {
                handleWorkerDone(*app, std::move(done));
            }
            return 0;
        }

        case WM_CLOSE:
        {
            if (app != nullptr && app->m_page == ViewPage::Progress &&
                app->m_worker_thread)
            {
                if (!app->m_cancel_locked)
                {
                    app->m_cancel_requested.store(true,
                                                  std::memory_order_relaxed);
                    safeEnableControl(app->m_btn_secondary, false);
                    SetWindowTextW(app->m_lbl_prog_status,
                                   loadString(IDS_BTN_CANCELLING).c_str());
                }
                return 0;
            }
            DestroyWindow(hwnd);
            return 0;
        }

        case WM_ENDSESSION:
        {
            if (wparam != 0 && app != nullptr)
            {
                app->m_cancel_requested.store(true, std::memory_order_relaxed);
            }
            return 0;
        }

        case WM_DESTROY:
        {
            if (app != nullptr)
            {
                app->stopInspectWorker(1500);
                if (app->m_worker_thread)
                {
                    app->m_cancel_requested.store(true,
                                                  std::memory_order_relaxed);
                    WaitForSingleObject(app->m_worker_thread.get(), INFINITE);
                    app->m_worker_thread.reset();
                }
                MSG queued{};
                while (PeekMessageW(&queued, hwnd, k_wm_inspect_done,
                                    k_wm_inspect_done, PM_REMOVE))
                {
                    std::unique_ptr<AsyncInspectResult> drop(
                        pmc::bitCast<AsyncInspectResult*>(queued.lParam));
                }
                while (PeekMessageW(&queued, hwnd, k_wm_progress, k_wm_progress,
                                    PM_REMOVE))
                {
                    std::unique_ptr<ProgressMessage> drop(
                        pmc::bitCast<ProgressMessage*>(queued.lParam));
                }
                while (PeekMessageW(&queued, hwnd, k_wm_done, k_wm_done,
                                    PM_REMOVE))
                {
                    std::unique_ptr<DonePayload> drop(
                        pmc::bitCast<DonePayload*>(queued.lParam));
                }
            }
            int exit_code = 1;
            if (app != nullptr)
            {
                if (app->m_relaunched_elevated)
                {
                    exit_code = app->m_elevated_exit_code;
                }
                else if (app->m_finished_ok)
                {
                    exit_code = 0;
                }
            }
            PostQuitMessage(exit_code);
            return 0;
        }

        default:
            break;
    }

    return DefWindowProcW(hwnd, msg, wparam, lparam);
}

}  // namespace

int runInstallerWindow(HINSTANCE instance, int showcmd,
                       InstallerSession& session)
{
    InstallerApp app;
    app.m_session = &session;
    app.m_chrome.m_banner_res_id = IDB_INSTALLER_BANNER;

    WizardWindowSpec spec;
    spec.m_instance = instance;
    spec.m_show_cmd = showcmd;
    spec.m_class_name =
        std::wstring(InstallerConfig::k_app_name) + L"InstallerWindow";
    spec.m_title =
        formatString(IDS_INST_WINDOW_TITLE, {InstallerConfig::k_app_name});
    spec.m_wnd_proc = installerWndProc;
    spec.m_chrome = &app.m_chrome;
    spec.m_create_param = &app;
    spec.m_on_dpi_changed = onInstallerDpiRefresh;
    spec.m_client_width = k_client_width;
    spec.m_client_height = k_client_height;
    return runWizardWindow(spec);
}

}  // namespace Installer
