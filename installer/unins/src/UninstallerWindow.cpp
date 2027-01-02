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

#include "UninstallerWindow.h"

#include <commctrl.h>
#include <objbase.h>

#include <array>
#include <atomic>
#include <memory>
#include <string>

#include <pmc/BitCast.h>
#include <pmc/WinDarkmode.h>

#include "Config.h"
#include "ProcessUtil.h"
#include "ResourceIds.h"
#include "UICommon.h"
#include "UninstallEngine.h"
#include "WinUtil.h"

namespace Installer
{

namespace
{

constexpr int k_client_width = 516;
constexpr int k_client_height = 342;
constexpr int k_header_height = 72;
constexpr int k_footer_top = 286;

constexpr UINT k_wm_progress = WM_APP + 1;
constexpr UINT k_wm_done = WM_APP + 2;

constexpr int k_id_chk_data = 2001;
constexpr int k_id_chk_data_lbl = 2002;
constexpr int k_id_btn_primary = IDOK;
constexpr int k_id_btn_secondary = IDCANCEL;

enum class UninstPage
{
    Confirm,
    Progress,
    Finish,
};

struct UninstDonePayload
{
    bool m_success = false;
    UninstallReport m_report;
    std::wstring m_error;
};

struct UninstallerApp
{
    WizardChrome m_chrome;
    UninstallerSession* m_session = nullptr;

    UninstPage m_page = UninstPage::Confirm;
    bool m_finished_ok = false;
    bool m_handed_off = false;
    int m_elevated_exit_code = 0;
    HWND m_saved_focus = nullptr;
    std::atomic<bool> m_cancel_requested{false};
    UniqueHandle m_worker_thread;
    UninstallPlan m_active_plan;

    // Header
    HWND m_lbl_title = nullptr;
    HWND m_lbl_subtitle = nullptr;

    // Confirm
    HWND m_lbl_path_hdr = nullptr;
    HWND m_lbl_path_val = nullptr;
    HWND m_lbl_summary = nullptr;
    HWND m_chk_data = nullptr;
    HWND m_chk_data_lbl = nullptr;
    HWND m_lbl_data_path = nullptr;

    // Progress
    HWND m_lbl_prog_status = nullptr;
    HWND m_progress_bar = nullptr;

    // Finish
    HWND m_lbl_fin_title = nullptr;
    HWND m_lbl_fin_detail = nullptr;

    // Footer
    HWND m_btn_primary = nullptr;
    HWND m_btn_secondary = nullptr;

    ~UninstallerApp() noexcept
    {
        if (m_worker_thread)
        {
            m_cancel_requested.store(true, std::memory_order_relaxed);
            WaitForSingleObject(m_worker_thread.get(), INFINITE);
            m_worker_thread.reset();
        }
    }
};

void applyLayout(UninstallerApp& app) noexcept
{
    const UINT dpi = app.m_chrome.m_dpi;
    constexpr int k_w = k_client_width - 40;

    moveControl(app.m_lbl_title, 74, 15, k_w - 54, 24, dpi);
    moveControl(app.m_lbl_subtitle, 74, 41, k_w - 54, 20, dpi);

    moveControl(app.m_lbl_path_hdr, 20, 84, k_w, 18, dpi);
    moveControl(app.m_lbl_path_val, 20, 104, k_w, 20, dpi);
    moveControl(app.m_lbl_summary, 20, 130, k_w, 56, dpi);
    moveControl(app.m_chk_data, 20, 194, 18, 18, dpi);
    moveControl(app.m_chk_data_lbl, 44, 194, k_w - 24, 32, dpi);
    moveControl(app.m_lbl_data_path, 44, 230, k_w - 24, 18, dpi);

    moveControl(app.m_lbl_prog_status, 20, 120, k_w, 22, dpi);
    moveControl(app.m_progress_bar, 20, 148, k_w, 22, dpi);

    moveControl(app.m_lbl_fin_title, 20, 96, k_w, 24, dpi);
    moveControl(app.m_lbl_fin_detail, 20, 128, k_w, 126, dpi);

    if (app.m_page == UninstPage::Confirm)
    {
        moveControl(app.m_btn_primary, 20 + k_w - 230, k_footer_top + 14, 122,
                    28, dpi);
        moveControl(app.m_btn_secondary, 20 + k_w - 100, k_footer_top + 14, 100,
                    28, dpi);
    }
    else
    {
        moveControl(app.m_btn_primary, 20 + k_w - 122, k_footer_top + 14, 122,
                    28, dpi);
    }
}

void applyFontsAndTheme(UninstallerApp& app) noexcept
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
    const std::array<HWND, 9> body_ctrls = {
        app.m_lbl_subtitle,   app.m_lbl_path_val, app.m_lbl_summary,
        app.m_chk_data,       app.m_chk_data_lbl, app.m_lbl_prog_status,
        app.m_lbl_fin_detail, app.m_btn_primary,  app.m_btn_secondary,
    };
    const std::array<HWND, 3> themed_ctrls = {
        app.m_chk_data,
        app.m_btn_primary,
        app.m_btn_secondary,
    };

    setControlsFont(title_ctrls, app.m_chrome.m_fonts.m_title);
    setWindowFont(app.m_lbl_path_hdr, app.m_chrome.m_fonts.m_section);
    setWindowFont(app.m_lbl_data_path, app.m_chrome.m_fonts.m_small);
    setControlsFont(body_ctrls, app.m_chrome.m_fonts.m_body);
    applyControlsTheme(themed_ctrls, dark);
    (void)prev_fonts;
}

void onUninstallerDpiRefresh(void* ctx) noexcept
{
    auto* app = static_cast<UninstallerApp*>(ctx);
    if (app != nullptr)
    {
        applyFontsAndTheme(*app);
        applyLayout(*app);
    }
}

void updatePage(UninstallerApp& app)
{
    const UninstallerSession& sess = *app.m_session;
    const bool is_cfm = app.m_page == UninstPage::Confirm;
    const bool is_prog = app.m_page == UninstPage::Progress;
    const bool is_fin = app.m_page == UninstPage::Finish;

    const std::array<HWND, 3> cfm_ctrls = {
        app.m_lbl_path_hdr,
        app.m_lbl_path_val,
        app.m_lbl_summary,
    };
    const std::array<HWND, 3> data_ctrls = {
        app.m_chk_data,
        app.m_chk_data_lbl,
        app.m_lbl_data_path,
    };
    const std::array<HWND, 2> prog_ctrls = {
        app.m_lbl_prog_status,
        app.m_progress_bar,
    };
    const std::array<HWND, 2> fin_ctrls = {
        app.m_lbl_fin_title,
        app.m_lbl_fin_detail,
    };

    const bool show_data_opt = is_cfm && sess.m_user_data_exists &&
                               !sess.m_inspection.m_has_portable_marker;
    showControls(cfm_ctrls, is_cfm);
    showControls(data_ctrls, show_data_opt);
    showControls(prog_ctrls, is_prog);
    showControls(fin_ctrls, is_fin);

    if (is_cfm)
    {
        showControl(app.m_btn_primary, true);
        EnableWindow(app.m_btn_primary, TRUE);
        SetWindowTextW(app.m_btn_primary,
                       loadString(IDS_BTN_UNINSTALL).c_str());
        setButtonShield(app.m_btn_primary, sess.needsElevation());
        showControl(app.m_btn_secondary, true);
        EnableWindow(app.m_btn_secondary, TRUE);
        SetWindowTextW(app.m_btn_secondary, loadString(IDS_BTN_CANCEL).c_str());
    }
    else if (is_prog)
    {
        showControl(app.m_btn_primary, true);
        safeEnableControl(app.m_btn_primary, false);
        setButtonShield(app.m_btn_primary, false);
        SetWindowTextW(app.m_btn_primary, loadString(IDS_BTN_REMOVING).c_str());
        showControl(app.m_btn_secondary, false);
    }
    else if (is_fin)
    {
        setButtonShield(app.m_btn_primary, false);
        showControl(app.m_btn_primary, true);
        EnableWindow(app.m_btn_primary, TRUE);
        SetWindowTextW(app.m_btn_primary, loadString(IDS_BTN_CLOSE).c_str());
        showControl(app.m_btn_secondary, false);
        SetFocus(app.m_btn_primary);
    }

    const UINT dpi = app.m_chrome.m_dpi;
    constexpr int k_w = k_client_width - 40;
    if (is_cfm)
    {
        moveControl(app.m_btn_primary, 20 + k_w - 230, k_footer_top + 14, 122,
                    28, dpi);
        moveControl(app.m_btn_secondary, 20 + k_w - 100, k_footer_top + 14, 100,
                    28, dpi);
    }
    else
    {
        moveControl(app.m_btn_primary, 20 + k_w - 122, k_footer_top + 14, 122,
                    28, dpi);
    }

    InvalidateRect(app.m_chrome.m_hwnd, nullptr, TRUE);
}

bool onUninstWorkerProgress(void* ctx, const OperationProgress& prog)
{
    auto* app = static_cast<UninstallerApp*>(ctx);
    if (app == nullptr ||
        app->m_cancel_requested.load(std::memory_order_relaxed))
    {
        return false;
    }
    postProgressMessage(app->m_chrome.m_hwnd, k_wm_progress, prog.m_status,
                        prog.m_percent);
    return true;
}

DWORD WINAPI uninstallWorkerThread(LPVOID param)
{
    const HRESULT com_hr = CoInitializeEx(
        nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
    auto* app = static_cast<UninstallerApp*>(param);
    ProgressSink sink;
    sink.m_callback = onUninstWorkerProgress;
    sink.m_ctx = app;

    auto res = performUninstall(app->m_active_plan, sink);
    auto done = std::make_unique<UninstDonePayload>();
    if (res)
    {
        done->m_success = true;
        done->m_report = std::move(res).value();
        if (app->m_active_plan.m_defer_uninstaller_binary)
        {
            finalizeDeferredUninstallCleanup(
                app->m_session->m_install_dir, app->m_session->m_self_exe,
                app->m_session->m_cli.m_done_event,
                app->m_session->m_cli.m_parent_pid);
            if (directoryExists(app->m_session->m_install_dir))
            {
                done->m_report.m_remaining_user_entries =
                    countTopLevelEntries(app->m_session->m_install_dir);
            }
        }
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

void startUninstall(UninstallerApp& app)
{
    UninstallerSession& sess = *app.m_session;
    const bool remove_data = sess.m_user_data_exists &&
                             !sess.m_inspection.m_has_portable_marker &&
                             isChecked(app.m_chk_data);

    if (sess.needsElevation())
    {
        // Never elevate a binary staged in user-writable %TEMP%: relaunch the
        // original uninstaller inside the install directory so Stage 1 runs
        // elevated and stages into an admin-ACL'd temp directory.
        const std::wstring orig_exe =
            joinPath(sess.m_install_dir, InstallerConfig::k_uninstaller_name);
        if (!fileExists(orig_exe) || hasReparsePointInChain(orig_exe))
        {
            showErrorBox(
                app.m_chrome.m_hwnd,
                formatString(IDS_ERR_ELEVATE_MISSING_UNINST, {orig_exe}));
            return;
        }

        UninstallerCLIOptions opts;
        opts.m_scope = sess.m_scope;
        opts.m_remove_data = remove_data;
        if (remove_data)
        {
            opts.m_user_data_dir = sess.m_user_data_dir;
        }
        opts.m_parent_pid = GetCurrentProcessId();
        opts.m_elevated = true;

        const std::wstring args = buildUninstallerWorkerArgs(opts);
        auto elev =
            relaunchElevatedAndWait(orig_exe, args, app.m_chrome.m_hwnd);
        if (!elev)
        {
            showErrorBox(app.m_chrome.m_hwnd, elev.error());
            return;
        }
        if (elev.value().has_value())
        {
            app.m_handed_off = true;
            app.m_elevated_exit_code = *elev.value();
            DestroyWindow(app.m_chrome.m_hwnd);
        }
        return;
    }

    if (remove_data)
    {
        const std::wstring warn = formatString(
            IDS_UNINST_REMOVE_DATA_WARN,
            {InstallerConfig::k_app_name, sess.m_user_data_dir});
        if (MessageBoxW(app.m_chrome.m_hwnd, warn.c_str(),
                        InstallerConfig::k_app_name_z,
                        MB_YESNO | MB_ICONWARNING | MB_DEFBUTTON2) != IDYES)
        {
            return;
        }
    }

    bool force_close = false;
    const auto all_running =
        findProcessesInDirectory(sess.m_install_dir, sess.m_cli.m_parent_pid);
    bool has_app_running = false;
    for (const RunningProcess& proc : all_running)
    {
        if (!equalsIgnoreCase(fileNamePart(proc.m_image_path),
                              InstallerConfig::k_uninstaller_name))
        {
            has_app_running = true;
            break;
        }
    }
    if (has_app_running)
    {
        const std::wstring prompt = formatString(
            IDS_UNINST_CLOSE_RUNNING_PROMPT, {InstallerConfig::k_app_name});
        if (MessageBoxW(app.m_chrome.m_hwnd, prompt.c_str(),
                        InstallerConfig::k_app_name_z,
                        MB_YESNO | MB_ICONQUESTION) != IDYES)
        {
            return;
        }
        force_close = true;
    }

    app.m_active_plan = UninstallPlan{};
    app.m_active_plan.m_install_dir = sess.m_install_dir;
    app.m_active_plan.m_user_data_dir = sess.m_user_data_dir;
    app.m_active_plan.m_scope = sess.m_scope;
    app.m_active_plan.m_remove_user_data = remove_data;
    app.m_active_plan.m_defer_uninstaller_binary =
        !sess.m_cli.m_done_event.empty();
    app.m_active_plan.m_force_close_running = force_close;
    app.m_active_plan.m_exclude_pid = sess.m_cli.m_parent_pid;
    app.m_cancel_requested.store(false, std::memory_order_relaxed);

    app.m_page = UninstPage::Progress;
    SetWindowTextW(app.m_lbl_prog_status,
                   loadString(IDS_UNINST_REMOVING_FILES).c_str());
    SendMessageW(app.m_progress_bar, PBM_SETRANGE, 0, MAKELPARAM(0, 100));
    SendMessageW(app.m_progress_bar, PBM_SETPOS, 0, 0);
    updatePage(app);

    app.m_worker_thread.reset(
        CreateThread(nullptr, 0, uninstallWorkerThread, &app, 0, nullptr));
    if (!app.m_worker_thread)
    {
        app.m_finished_ok = false;
        app.m_page = UninstPage::Finish;
        SetWindowTextW(app.m_lbl_fin_title,
                       loadString(IDS_UNINST_FAILED_TITLE).c_str());
        SetWindowTextW(app.m_lbl_fin_detail,
                       loadString(IDS_UNINST_WORKER_FAILED).c_str());
        updatePage(app);
    }
}

void initControls(UninstallerApp& app)
{
    HWND h = app.m_chrome.m_hwnd;
    HINSTANCE inst = app.m_chrome.m_instance;
    const UninstallerSession& sess = *app.m_session;

    const std::wstring title =
        formatString(IDS_UNINST_WINDOW_TITLE, {InstallerConfig::k_app_name});
    std::wstring subtitle =
        loadString(sess.m_scope == InstallScope::Machine
                       ? IDS_UNINST_SUBTITLE_MACHINE
                       : IDS_UNINST_SUBTITLE_USER);
    if (sess.m_inspection.m_has_manifest &&
        !sess.m_inspection.m_manifest->m_version.empty())
    {
        subtitle = formatString(
            IDS_UNINST_SUBTITLE_WITH_VER,
            {sess.m_inspection.m_manifest->m_version, subtitle});
    }

    app.m_lbl_title = createChildControl(
        h, inst, L"STATIC", title.c_str(), WS_VISIBLE | SS_LEFT | SS_NOPREFIX);
    app.m_lbl_subtitle = createChildControl(
        h, inst, L"STATIC", subtitle.c_str(),
        WS_VISIBLE | SS_LEFT | SS_NOPREFIX);

    app.m_lbl_path_hdr = createChildControl(
        h, inst, L"STATIC", loadString(IDS_UNINST_PATH_HEADER).c_str(),
        SS_LEFT | SS_NOPREFIX);
    app.m_lbl_path_val = createChildControl(
        h, inst, L"STATIC", sess.m_install_dir.c_str(),
        SS_LEFT | SS_PATHELLIPSIS | SS_NOPREFIX);

    std::wstring summary;
    if (sess.m_inspection.m_has_manifest)
    {
        const std::wstring tracked_cnt =
            std::to_wstring(sess.m_inspection.m_tracked_file_count);
        summary = formatString(IDS_UNINST_SUMMARY_MANIFEST, {tracked_cnt});
        if (sess.m_inspection.m_has_portable_marker)
        {
            summary += loadString(IDS_UNINST_SUMMARY_PORTABLE);
        }
        else if (sess.m_inspection.m_untracked_count > 0)
        {
            const std::wstring extra_cnt =
                std::to_wstring(sess.m_inspection.m_untracked_count);
            summary += formatString(IDS_UNINST_SUMMARY_EXTRA, {extra_cnt});
        }
    }
    else
    {
        summary = formatString(IDS_UNINST_SUMMARY_LEGACY,
                               {InstallerConfig::k_app_name});
    }
    app.m_lbl_summary = createChildControl(
        h, inst, L"STATIC", summary.c_str(), SS_LEFT | SS_NOPREFIX);

    const std::wstring remove_data_str = loadString(IDS_UNINST_REMOVE_DATA);
    app.m_chk_data = createChildControl(
        h, inst, L"BUTTON", remove_data_str.c_str(),
        WS_TABSTOP | BS_AUTOCHECKBOX, k_id_chk_data);
    app.m_chk_data_lbl = createChildControl(
        h, inst, L"STATIC", remove_data_str.c_str(), SS_LEFT | SS_NOTIFY,
        k_id_chk_data_lbl);
    app.m_lbl_data_path = createChildControl(
        h, inst, L"STATIC", sess.m_user_data_dir.c_str(),
        SS_LEFT | SS_PATHELLIPSIS | SS_NOPREFIX);

    app.m_lbl_prog_status = createChildControl(
        h, inst, L"STATIC", L"", SS_LEFT | SS_ENDELLIPSIS | SS_NOPREFIX);
    app.m_progress_bar =
        createChildControl(h, inst, PROGRESS_CLASSW, L"", PBS_SMOOTH);

    app.m_lbl_fin_title =
        createChildControl(h, inst, L"STATIC", L"", SS_LEFT | SS_NOPREFIX);
    app.m_lbl_fin_detail =
        createChildControl(h, inst, L"STATIC", L"", SS_LEFT | SS_NOPREFIX);

    app.m_btn_primary = createChildControl(
        h, inst, L"BUTTON", loadString(IDS_BTN_UNINSTALL).c_str(),
        WS_VISIBLE | WS_TABSTOP | BS_DEFPUSHBUTTON, k_id_btn_primary);
    app.m_btn_secondary = createChildControl(
        h, inst, L"BUTTON", loadString(IDS_BTN_CANCEL).c_str(),
        WS_VISIBLE | WS_TABSTOP | BS_PUSHBUTTON, k_id_btn_secondary);

    // Explicitly unchecked by default unless requested via CLI / elevated rerun.
    setChecked(app.m_chk_data,
               sess.m_cli.m_remove_data &&
                   !sess.m_inspection.m_has_portable_marker);
    bindFocusLabel(app.m_chk_data, app.m_chk_data_lbl);

    applyFontsAndTheme(app);
    applyLayout(app);
    updatePage(app);
    SetFocus(app.m_btn_primary);
}

LRESULT handleUninstCtlColorStatic(const UninstallerApp& app, WPARAM wparam,
                                   LPARAM lparam) noexcept
{
    HDC dc = pmc::bitCast<HDC>(wparam);
    HWND ctrl = pmc::bitCast<HWND>(lparam);
    const UITheme& theme = app.m_chrome.m_theme;
    const bool in_header =
        ctrl == app.m_lbl_title || ctrl == app.m_lbl_subtitle;
    SetBkColor(dc, in_header ? theme.m_header_bg : theme.m_window_bg);

    COLORREF fg = theme.m_text;
    if (ctrl == app.m_lbl_subtitle || ctrl == app.m_lbl_path_val ||
        ctrl == app.m_lbl_data_path)
    {
        fg = theme.m_muted_text;
    }
    else if (ctrl == app.m_lbl_fin_title)
    {
        fg = app.m_finished_ok ? theme.m_success_text : theme.m_error_text;
    }
    SetTextColor(dc, fg);
    return pmc::bitCast<LRESULT>(in_header ? theme.m_header_brush
                                           : theme.m_window_brush);
}

bool handleUninstCommand(UninstallerApp& app, HWND hwnd, int id, int code)
{
    if (id == k_id_chk_data_lbl && (code == STN_CLICKED || code == STN_DBLCLK))
    {
        SetFocus(app.m_chk_data);
        setChecked(app.m_chk_data, !isChecked(app.m_chk_data));
        return true;
    }
    if (id == k_id_btn_primary && code == BN_CLICKED)
    {
        if (app.m_page == UninstPage::Confirm)
        {
            startUninstall(app);
        }
        else if (app.m_page == UninstPage::Finish)
        {
            DestroyWindow(hwnd);
        }
        return true;
    }
    if (id == k_id_btn_secondary && code == BN_CLICKED)
    {
        if (app.m_page != UninstPage::Progress)
        {
            DestroyWindow(hwnd);
        }
        return true;
    }
    return false;
}

void handleUninstWorkerDone(UninstallerApp& app,
                            std::unique_ptr<UninstDonePayload> done)
{
    if (app.m_worker_thread)
    {
        WaitForSingleObject(app.m_worker_thread.get(), INFINITE);
        app.m_worker_thread.reset();
    }
    app.m_page = UninstPage::Finish;
    app.m_finished_ok = done != nullptr && done->m_success;
    if (app.m_finished_ok)
    {
        const std::wstring title = formatString(
            IDS_UNINST_DONE_TITLE, {InstallerConfig::k_app_name});
        const std::wstring files_cnt =
            std::to_wstring(done->m_report.m_files_removed);
        std::wstring detail;
        if (done->m_report.m_shortcuts_removed > 0)
        {
            const std::wstring links_cnt =
                std::to_wstring(done->m_report.m_shortcuts_removed);
            detail = formatString(IDS_UNINST_DONE_FILES_SHORTCUTS,
                                  {files_cnt, links_cnt});
        }
        else
        {
            detail = formatString(IDS_UNINST_DONE_FILES, {files_cnt});
        }

        if (done->m_report.m_remaining_user_entries > 0)
        {
            const std::wstring kept_cnt =
                std::to_wstring(done->m_report.m_remaining_user_entries);
            detail += formatString(IDS_UNINST_DONE_KEPT_FILES,
                                   {kept_cnt, done->m_report.m_install_dir});
        }
        if (done->m_report.m_user_data_removed)
        {
            detail += formatString(IDS_UNINST_DONE_DATA_DELETED,
                                   {app.m_session->m_user_data_dir});
        }
        SetWindowTextW(app.m_lbl_fin_title, title.c_str());
        SetWindowTextW(app.m_lbl_fin_detail, detail.c_str());
    }
    else
    {
        SetWindowTextW(app.m_lbl_fin_title,
                       loadString(IDS_UNINST_FAILED_TITLE).c_str());
        const std::wstring err =
            done != nullptr ? done->m_error : loadString(IDS_ERR_UNKNOWN);
        SetWindowTextW(app.m_lbl_fin_detail, err.c_str());
    }
    updatePage(app);
}

LRESULT CALLBACK uninstallerWndProc(HWND hwnd, UINT msg, WPARAM wparam,
                                    LPARAM lparam)
{
    auto* app =
        pmc::bitCast<UninstallerApp*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));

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
                initControls(*app);
                const UninstallerSession& sess = *app->m_session;
                if (sess.m_cli.m_elevated && sess.m_is_elevated &&
                    !sess.needsElevation())
                {
                    PostMessageW(hwnd, WM_COMMAND,
                                 MAKEWPARAM(k_id_btn_primary, BN_CLICKED), 0);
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
                                      k_footer_top);
            }
            return 0;
        }

        case WM_CTLCOLORSTATIC:
            if (app != nullptr)
            {
                return handleUninstCtlColorStatic(*app, wparam, lparam);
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
                handleUninstCommand(*app, hwnd, LOWORD(wparam), HIWORD(wparam)))
            {
                return 0;
            }
            break;

        case k_wm_progress:
        {
            std::unique_ptr<ProgressMessage> payload(
                pmc::bitCast<ProgressMessage*>(lparam));
            if (app != nullptr && payload != nullptr &&
                app->m_page == UninstPage::Progress)
            {
                SetWindowTextW(app->m_lbl_prog_status,
                               payload->m_status.c_str());
                SendMessageW(app->m_progress_bar, PBM_SETPOS,
                             static_cast<WPARAM>(payload->m_percent), 0);
            }
            return 0;
        }

        case k_wm_done:
        {
            std::unique_ptr<UninstDonePayload> done(
                pmc::bitCast<UninstDonePayload*>(lparam));
            if (app != nullptr)
            {
                handleUninstWorkerDone(*app, std::move(done));
            }
            return 0;
        }

        case WM_CLOSE:
        {
            if (app != nullptr && app->m_page == UninstPage::Progress &&
                app->m_worker_thread)
            {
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
                if (app->m_worker_thread)
                {
                    app->m_cancel_requested.store(true,
                                                  std::memory_order_relaxed);
                    WaitForSingleObject(app->m_worker_thread.get(), INFINITE);
                    app->m_worker_thread.reset();
                }
                MSG queued{};
                while (PeekMessageW(&queued, hwnd, k_wm_progress, k_wm_progress,
                                    PM_REMOVE))
                {
                    std::unique_ptr<ProgressMessage> drop(
                        pmc::bitCast<ProgressMessage*>(queued.lParam));
                }
                while (PeekMessageW(&queued, hwnd, k_wm_done, k_wm_done,
                                    PM_REMOVE))
                {
                    std::unique_ptr<UninstDonePayload> drop(
                        pmc::bitCast<UninstDonePayload*>(queued.lParam));
                }
            }
            int exit_code = 1;
            if (app != nullptr)
            {
                if (app->m_handed_off)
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

int runUninstallerWindow(HINSTANCE instance, int showcmd,
                         UninstallerSession& session)
{
    UninstallerApp app;
    app.m_session = &session;

    WizardWindowSpec spec;
    spec.m_instance = instance;
    spec.m_show_cmd = showcmd;
    spec.m_class_name =
        std::wstring(InstallerConfig::k_app_name) + L"UninstallerWindow";
    spec.m_title =
        formatString(IDS_UNINST_WINDOW_TITLE, {InstallerConfig::k_app_name});
    spec.m_wnd_proc = uninstallerWndProc;
    spec.m_chrome = &app.m_chrome;
    spec.m_create_param = &app;
    spec.m_on_dpi_changed = onUninstallerDpiRefresh;
    spec.m_client_width = k_client_width;
    spec.m_client_height = k_client_height;
    return runWizardWindow(spec);
}

}  // namespace Installer
