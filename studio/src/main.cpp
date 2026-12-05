/*
 * main.cpp — Studio UI 主視窗、深色面板佈局、加速鍵與 WorkflowEngine 執行整合
 *
 * 規範依據：docs/ARCHITECTURE.md (v1.1) 第 5、7、10、11、12 節
 *           docs/UI_UX_REFACTOR_PLAN.md (v1.0)
 */

#include "studio_canvas.h"
#include "studio_exporter.h"
#include "studio_undo.h"
#include "ui/command_bar.h"
#include "ui/dark_menu.h"
#include "ui/module_browser.h"
#include "ui/output_panel.h"
#include "ui/property_inspector.h"
#include "ui/status_bar.h"

#include "rpa_dpi_utils.h"
#include "rpa_engine_api.h"
#include "rpa_json.h"
#include "rpa_os_utils.h"
#include "rpa_theme_tokens.h"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <commdlg.h>

#include <algorithm>
#include <chrono>
#include <memory>
#include <mutex>
#include <queue>
#include <string>
#include <unordered_map>

namespace {

enum {
    IDM_FILE_NEW           = 3001,
    IDM_FILE_OPEN          = 3002,
    IDM_FILE_SAVE          = 3003,
    IDM_FILE_SAVEAS        = 3004,
    IDM_FILE_EXPORT_DIR    = 3006,
    IDM_FILE_EXPORT_SINGLE = 3007,
    IDM_FILE_EXIT          = 3005,

    IDM_EDIT_UNDO          = 3051,
    IDM_EDIT_REDO          = 3052,
    IDM_EDIT_COPY          = 3053,
    IDM_EDIT_PASTE         = 3054,
    IDM_EDIT_DUPLICATE     = 3055,
    IDM_EDIT_SELECT_ALL    = 3056,
    IDM_EDIT_DELETE        = 3057,
    IDM_EDIT_ADD_NOTE      = 3058,

    IDM_RUN_START          = 3101,
    IDM_RUN_CANCEL         = 3102,

    IDM_VIEW_RESET         = 3201,
    IDM_VIEW_FIT           = 3202,
    IDM_VIEW_FOCUS_SEL     = 3203,
    IDM_VIEW_TOGGLE_LEFT   = 3204,
    IDM_VIEW_TOGGLE_RIGHT  = 3205,
    IDM_VIEW_TOGGLE_BOTTOM = 3206,

    IDM_ZOOM_25            = 3251,
    IDM_ZOOM_50            = 3252,
    IDM_ZOOM_100           = 3253,
    IDM_ZOOM_150           = 3254,
    IDM_ZOOM_200           = 3255,

    WM_APP_ENGINE_EVT      = WM_APP + 1,
    IDT_RUN_CLOCK          = 901,
    HOTKEY_STOP_GLOBAL     = 1
};

struct QueuedEngineEvent {
    int32_t     event_type = 0;
    int32_t     state      = 0;
    RpaStatus   status     = RPA_OK;
    std::string node_id;
    std::string message;
};

struct StudioApp {
    HINSTANCE                    hInst = nullptr;
    HWND                         hwnd  = nullptr;
    UINT                         dpi   = 96;

    rpa::studio::NodeCatalog     catalog;
    rpa::studio::StudioDocument  doc;
    rpa::studio::UndoStack       undo;

    std::unique_ptr<rpa::studio::CommandBar>        cmd_bar;
    std::unique_ptr<rpa::studio::ModuleBrowser>     browser;
    std::unique_ptr<rpa::studio::StudioCanvas>      canvas;
    std::unique_ptr<rpa::studio::PropertyInspector> inspector;
    std::unique_ptr<rpa::studio::OutputPanel>       output;
    std::unique_ptr<rpa::studio::StatusBar>         status_bar;

    /* 面板 DIP 尺寸與收合狀態 */
    int   left_w_dip      = 240;
    int   right_w_dip     = 290;
    int   bottom_h_dip    = 160;
    bool  show_left_      = true;
    bool  show_right_     = true;
    bool  show_bottom_    = true;

    /* 分隔條拖曳狀態：0=無, 1=左, 2=右, 3=下 */
    int   split_drag_     = 0;
    RECT  split_left_rc_  {};
    RECT  split_right_rc_ {};
    RECT  split_bot_rc_   {};

    std::string current_file_path;
    std::string modules_dir;
    std::string modules_ui_dir;
    std::string settings_path;

    RpaEngineHandle   engine     = nullptr;
    RpaWorkflowHandle running_wf = nullptr;
    RpaSessionHandle  session    = nullptr;
    bool              is_running = false;
    bool              cancel_requested   = false;
    bool              global_stop_hotkey = false;
    bool              last_error = false;
    std::string       status_text = "就緒";
    int64_t           last_elapsed_ms = -1;
    float             cursor_wx = 0.0f;
    float             cursor_wy = 0.0f;

    std::chrono::steady_clock::time_point run_start_tp{};
    std::unordered_map<std::string, std::chrono::steady_clock::time_point> node_start_tp_;

    std::mutex                    evt_mutex;
    std::queue<QueuedEngineEvent> evt_queue;
};

std::string GetExeDirUtf8() {
    wchar_t buf[MAX_PATH]{};
    DWORD n = ::GetModuleFileNameW(nullptr, buf, MAX_PATH);
    std::string full = rpa::WideToUtf8(std::wstring_view(buf, n));
    size_t pos = full.find_last_of("\\/");
    return (pos == std::string::npos) ? "." : full.substr(0, pos);
}

void LoadStudioSettings(StudioApp* app) {
    std::string content;
    if (!rpa::ReadFileUtf8(app->settings_path, content)) return;
    rpa::JsonValue root;
    rpa::JsonError jerr;
    if (!rpa::ParseJson(content, root, jerr) || !root.IsObject()) return;
    if (const auto* v = root.Find("left_w");   v && v->IsInt64()) app->left_w_dip   = std::clamp(static_cast<int>(v->AsInt64()), 180, 420);
    if (const auto* v = root.Find("right_w");  v && v->IsInt64()) app->right_w_dip  = std::clamp(static_cast<int>(v->AsInt64()), 220, 460);
    if (const auto* v = root.Find("bottom_h"); v && v->IsInt64()) app->bottom_h_dip = std::clamp(static_cast<int>(v->AsInt64()), 90, 360);
    if (const auto* v = root.Find("show_left");   v && v->IsBool()) app->show_left_   = v->AsBool();
    if (const auto* v = root.Find("show_right");  v && v->IsBool()) app->show_right_  = v->AsBool();
    if (const auto* v = root.Find("show_bottom"); v && v->IsBool()) app->show_bottom_ = v->AsBool();
}

void SaveStudioSettings(const StudioApp* app) {
    rpa::JsonValue root = rpa::JsonValue::MakeObject();
    root.Set("left_w", static_cast<int64_t>(app->left_w_dip));
    root.Set("right_w", static_cast<int64_t>(app->right_w_dip));
    root.Set("bottom_h", static_cast<int64_t>(app->bottom_h_dip));
    root.Set("show_left", app->show_left_);
    root.Set("show_right", app->show_right_);
    root.Set("show_bottom", app->show_bottom_);
    rpa::WriteFileUtf8(app->settings_path, rpa::SerializeJson(root, true, 2));
}

void UpdateTitle(StudioApp* app) {
    if (!app || !app->hwnd) return;
    std::string title = "RPA Studio — ";
    if (app->current_file_path.empty()) {
        title += app->doc.workflow_name;
    } else {
        title += rpa::GetFileNameUtf8(app->current_file_path);
    }
    ::SetWindowTextW(app->hwnd, rpa::Utf8ToWide(title).c_str());
}

void SyncStatusAndCommandBar(StudioApp* app) {
    if (!app) return;
    if (app->cmd_bar) {
        app->cmd_bar->SetState(
            app->is_running,
            app->undo.CanUndo(),
            app->undo.CanRedo(),
            app->doc.zoom,
            app->status_text
        );
    }
    if (app->status_bar) {
        rpa::studio::StatusBarMetrics m;
        m.status_text    = app->status_text;
        m.is_running     = app->is_running;
        m.is_error       = app->last_error;
        m.node_count     = app->doc.nodes.size();
        m.edge_count     = app->doc.flow_edges.size() + app->doc.data_edges.size();
        m.selected_count = app->canvas ? app->canvas->SelectedCount() : 0;
        m.cursor_x       = app->cursor_wx;
        m.cursor_y       = app->cursor_wy;
        m.zoom           = app->doc.zoom;
        m.elapsed_ms     = app->last_elapsed_ms;
        app->status_bar->UpdateMetrics(m);
    }
}

void SetStatusText(StudioApp* app, const std::string& msg, bool is_err = false) {
    if (!app) return;
    app->status_text = msg;
    app->last_error  = is_err;
    SyncStatusAndCommandBar(app);
}

void LayoutChildren(StudioApp* app) {
    if (!app || !app->hwnd) return;
    RECT rc{};
    ::GetClientRect(app->hwnd, &rc);
    int w = static_cast<int>(rc.right - rc.left);
    int h = static_cast<int>(rc.bottom - rc.top);
    if (w <= 0 || h <= 0) return;

    UINT dpi = app->dpi;
    auto S = [&](int dip) { return rpa::theme::ScaleDip(dip, dpi); };

    int cmd_h    = S(rpa::theme::kCommandBarHeight);
    int status_h = S(rpa::theme::kStatusBarHeight);
    int split_t  = S(4);

    int left_w  = app->show_left_  ? std::min(S(app->left_w_dip),  w / 3) : 0;
    int right_w = app->show_right_ ? std::min(S(app->right_w_dip), w / 3) : 0;

    int bot_h = 0;
    if (app->show_bottom_) {
        bool collapsed = app->output && app->output->IsCollapsed();
        bot_h = collapsed ? S(28) : std::min(S(app->bottom_h_dip), std::max(S(60), (h - cmd_h - status_h) / 2));
    }

    int body_top = cmd_h;
    int body_h   = std::max(1, h - cmd_h - status_h);
    int mid_h    = std::max(1, body_h - bot_h - (app->show_bottom_ && !(app->output && app->output->IsCollapsed()) ? split_t : 0));

    if (app->cmd_bar)    app->cmd_bar->Resize(0, 0, w, cmd_h);
    if (app->status_bar) app->status_bar->Resize(0, h - status_h, w, status_h);

    if (app->browser) {
        ::ShowWindow(app->browser->Handle(), app->show_left_ ? SW_SHOW : SW_HIDE);
        if (app->show_left_) app->browser->Resize(0, body_top, left_w, mid_h);
    }

    if (app->inspector) {
        ::ShowWindow(app->inspector->Handle(), app->show_right_ ? SW_SHOW : SW_HIDE);
        if (app->show_right_) app->inspector->Resize(w - right_w, body_top, right_w, mid_h);
    }

    int cx = left_w + (app->show_left_ ? split_t : 0);
    int cw = std::max(1, w - cx - right_w - (app->show_right_ ? split_t : 0));
    if (app->canvas) app->canvas->Resize(cx, body_top, cw, mid_h);

    if (app->output) {
        ::ShowWindow(app->output->Handle(), app->show_bottom_ ? SW_SHOW : SW_HIDE);
        if (app->show_bottom_) {
            app->output->Resize(0, body_top + body_h - bot_h, w, bot_h);
        }
    }

    app->split_left_rc_  = app->show_left_  ? RECT{ left_w, body_top, left_w + split_t, body_top + mid_h } : RECT{};
    app->split_right_rc_ = app->show_right_ ? RECT{ w - right_w - split_t, body_top, w - right_w, body_top + mid_h } : RECT{};
    app->split_bot_rc_   = (app->show_bottom_ && !(app->output && app->output->IsCollapsed()))
        ? RECT{ 0, body_top + mid_h, w, body_top + mid_h + split_t }
        : RECT{};
}

void RPA_CALL EngineEventBridge(void* user_data, const RpaEngineEvent* ev) {
    auto* app = static_cast<StudioApp*>(user_data);
    if (!app || !ev) return;
    QueuedEngineEvent q;
    q.event_type = ev->event_type;
    q.state      = ev->state;
    q.status     = ev->status;
    if (ev->node_id) q.node_id = ev->node_id;
    if (ev->message) q.message = ev->message;
    {
        std::lock_guard<std::mutex> lock(app->evt_mutex);
        app->evt_queue.push(std::move(q));
    }
    ::PostMessageW(app->hwnd, WM_APP_ENGINE_EVT, 0, 0);
}

void CleanupEngineSession(StudioApp* app) {
    if (app->session) {
        RpaEngine_Cancel(app->session);
        RpaEngine_Wait(app->session, 5000);
        RpaEngine_DestroySession(app->session);
        app->session = nullptr;
    }
    if (app->running_wf) {
        RpaEngine_UnloadWorkflow(app->running_wf);
        app->running_wf = nullptr;
    }
    app->is_running = false;
    app->cancel_requested = false;
    if (app->global_stop_hotkey && app->hwnd) {
        ::UnregisterHotKey(app->hwnd, HOTKEY_STOP_GLOBAL);
        app->global_stop_hotkey = false;
    }
    ::KillTimer(app->hwnd, IDT_RUN_CLOCK);
    if (app->canvas)    app->canvas->SetReadOnly(false);
    if (app->inspector) app->inspector->SetReadOnly(false);
}

/* 協作式請求中止工作流（支援 UI 按鈕、焦點快捷鍵與全域熱鍵冪等呼叫） */
void RequestWorkflowCancel(StudioApp* app) {
    if (!app || !app->is_running || !app->session) return;
    RpaEngine_Cancel(app->session);
    if (!app->cancel_requested) {
        app->cancel_requested = true;
        if (app->output) {
            app->output->AppendLog(rpa::studio::OutputSeverity::Warning, "", "已請求中止工作流執行");
        }
    }
    SetStatusText(app, "中止請求中…");
}

void StartWorkflowExecution(StudioApp* app) {
    if (app->is_running) {
        SetStatusText(app, "工作流正在執行中");
        return;
    }
    CleanupEngineSession(app);
    app->canvas->ClearAllNodeExecStates();
    app->inspector->ClearAllTelemetry();
    app->output->ClearProblems();
    app->node_start_tp_.clear();
    app->last_elapsed_ms = -1;

    std::string wf_json = app->doc.SerializeToJson(false);
    RpaErrorInfo err{};
    err.struct_size = sizeof(RpaErrorInfo);

    RpaStatus st = RpaEngine_LoadWorkflowJson(
        app->engine, wf_json.data(), wf_json.size(), &app->running_wf, &err
    );
    if (st != RPA_OK || !app->running_wf) {
        std::string src = err.source;
        std::string msg = std::string("工作流驗證失敗: ") + err.message;
        SetStatusText(app, msg, true);
        app->output->AppendLog(rpa::studio::OutputSeverity::Error, src, msg);
        std::vector<rpa::studio::OutputEntry> probs;
        probs.push_back({ "", rpa::studio::OutputSeverity::Error, src, err.message });
        app->output->SetProblems(std::move(probs));
        app->output->SwitchToProblemsTab();
        if (!src.empty()) {
            app->canvas->SetNodeExecState(src, rpa::studio::NodeExecVisualState::Failed);
            app->canvas->SetNodeErrorText(src, err.message);
            app->canvas->FocusNode(src);
        }
        return;
    }

    RpaRunOptions opts{};
    opts.struct_size     = sizeof(RpaRunOptions);
    opts.run_async       = 1;
    opts.event_cb        = &EngineEventBridge;
    opts.event_user_data = app;

    st = RpaEngine_Start(app->engine, app->running_wf, &opts, &app->session, &err);
    if (st != RPA_OK) {
        std::string msg = std::string("啟動工作流失敗: ") + err.message;
        SetStatusText(app, msg, true);
        app->output->AppendLog(rpa::studio::OutputSeverity::Error, err.source, msg);
        CleanupEngineSession(app);
        return;
    }

    app->is_running = true;
    app->cancel_requested = false;
    app->run_start_tp = std::chrono::steady_clock::now();
    app->canvas->SetReadOnly(true);
    app->inspector->SetReadOnly(true);
    /* 僅於工作流執行期間註冊全域 Shift+F5 中止熱鍵，避免平常佔用其他程式快捷鍵 */
    app->global_stop_hotkey = (::RegisterHotKey(
        app->hwnd, HOTKEY_STOP_GLOBAL, MOD_SHIFT | MOD_NOREPEAT, VK_F5) != FALSE);
    ::SetTimer(app->hwnd, IDT_RUN_CLOCK, 120, nullptr);
    app->output->AppendLog(rpa::studio::OutputSeverity::Info, "", "工作流開始執行（全域按 Shift+F5 可隨時中止）");
    SetStatusText(app, "工作流執行中…（全域按 Shift+F5 可中止）");
}

bool OpenFileDialog(HWND owner, bool save_mode, std::string& out_path) {
    wchar_t file_buf[MAX_PATH]{};
    OPENFILENAMEW ofn{};
    ofn.lStructSize = sizeof(OPENFILENAMEW);
    ofn.hwndOwner   = owner;
    ofn.lpstrFilter = L"RPA Workflow (*.json)\0*.json\0All Files\0*.*\0";
    ofn.lpstrFile   = file_buf;
    ofn.nMaxFile    = MAX_PATH;
    ofn.lpstrDefExt = L"json";
    ofn.Flags       = save_mode ? (OFN_OVERWRITEPROMPT | OFN_PATHMUSTEXIST) : (OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST);

    BOOL ok = save_mode ? ::GetSaveFileNameW(&ofn) : ::GetOpenFileNameW(&ofn);
    if (!ok) return false;
    out_path = rpa::WideToUtf8(file_buf);
    return true;
}

void ShowCommandDropdown(StudioApp* app, rpa::studio::CommandAction act, RECT sr) {
    rpa::studio::DarkPopupMenu menu;
    menu.Reset(app->dpi);
    switch (act) {
        case rpa::studio::CommandAction::MenuFile:
            menu.AddItem(IDM_FILE_NEW,  L"新增工作流", L"Ctrl+N");
            menu.AddItem(IDM_FILE_OPEN, L"開啟…", L"Ctrl+O");
            menu.AddItem(IDM_FILE_SAVE, L"儲存", L"Ctrl+S");
            menu.AddItem(IDM_FILE_SAVEAS, L"另存新檔…", L"Ctrl+Shift+S");
            menu.AddSeparator();
            menu.AddItem(IDM_FILE_EXPORT_DIR,    L"匯出最小化執行目錄…");
            menu.AddItem(IDM_FILE_EXPORT_SINGLE, L"匯出單一獨立執行檔 (.exe)…");
            menu.AddSeparator();
            menu.AddItem(IDM_FILE_EXIT, L"結束");
            break;
        case rpa::studio::CommandAction::MenuEdit:
            menu.AddItem(IDM_EDIT_UNDO, L"復原", L"Ctrl+Z", false, !app->undo.CanUndo() || app->is_running);
            menu.AddItem(IDM_EDIT_REDO, L"重做", L"Ctrl+Y", false, !app->undo.CanRedo() || app->is_running);
            menu.AddSeparator();
            menu.AddItem(IDM_EDIT_COPY,       L"複製",     L"Ctrl+C", false, app->canvas->SelectedCount() == 0);
            menu.AddItem(IDM_EDIT_PASTE,      L"貼上",     L"Ctrl+V", false, app->is_running);
            menu.AddItem(IDM_EDIT_DUPLICATE,  L"複製一份", L"Ctrl+D", false, app->canvas->SelectedCount() == 0 || app->is_running);
            menu.AddItem(IDM_EDIT_SELECT_ALL, L"全選",     L"Ctrl+A");
            menu.AddItem(IDM_EDIT_DELETE,     L"刪除選取", L"Del",    false, app->canvas->SelectedCount() == 0 || app->is_running);
            menu.AddSeparator();
            menu.AddItem(IDM_EDIT_ADD_NOTE,   L"新增畫布備註框", L"", false, app->is_running);
            break;
        case rpa::studio::CommandAction::MenuView:
            menu.AddItem(IDM_VIEW_FIT,           L"全部顯示",       L"Home");
            menu.AddItem(IDM_VIEW_FOCUS_SEL,     L"聚焦選取節點",   L"F");
            menu.AddItem(IDM_VIEW_RESET,         L"重設視口 (100%)");
            menu.AddSeparator();
            menu.AddItem(IDM_VIEW_TOGGLE_LEFT,   L"顯示模塊瀏覽器", L"", app->show_left_);
            menu.AddItem(IDM_VIEW_TOGGLE_RIGHT,  L"顯示屬性檢視器", L"", app->show_right_);
            menu.AddItem(IDM_VIEW_TOGGLE_BOTTOM, L"顯示輸出面板",   L"", app->show_bottom_);
            break;
        case rpa::studio::CommandAction::MenuRun:
            menu.AddItem(IDM_RUN_START,  L"執行工作流", L"F5",       false, app->is_running);
            menu.AddItem(IDM_RUN_CANCEL, L"中止執行",   L"Shift+F5", false, !app->is_running);
            break;
        case rpa::studio::CommandAction::ZoomPreset:
            menu.AddItem(IDM_ZOOM_25,  L"25%");
            menu.AddItem(IDM_ZOOM_50,  L"50%");
            menu.AddItem(IDM_ZOOM_100, L"100%");
            menu.AddItem(IDM_ZOOM_150, L"150%");
            menu.AddItem(IDM_ZOOM_200, L"200%");
            break;
        default:
            return;
    }
    UINT cmd = menu.Track(app->hwnd, sr.left, sr.bottom);
    if (cmd != 0) {
        ::SendMessageW(app->hwnd, WM_COMMAND, MAKEWPARAM(cmd, 0), 0);
    }
}

HACCEL CreateStudioAccelerators() {
    ACCEL acc[] = {
        { FVIRTKEY | FCONTROL,           'N',       IDM_FILE_NEW },
        { FVIRTKEY | FCONTROL,           'O',       IDM_FILE_OPEN },
        { FVIRTKEY | FCONTROL,           'S',       IDM_FILE_SAVE },
        { FVIRTKEY | FCONTROL | FSHIFT,  'S',       IDM_FILE_SAVEAS },
        { FVIRTKEY | FCONTROL,           'Z',       IDM_EDIT_UNDO },
        { FVIRTKEY | FCONTROL,           'Y',       IDM_EDIT_REDO },
        { FVIRTKEY | FCONTROL,           'C',       IDM_EDIT_COPY },
        { FVIRTKEY | FCONTROL,           'V',       IDM_EDIT_PASTE },
        { FVIRTKEY | FCONTROL,           'D',       IDM_EDIT_DUPLICATE },
        { FVIRTKEY | FCONTROL,           'A',       IDM_EDIT_SELECT_ALL },
        { FVIRTKEY,                      VK_F5,     IDM_RUN_START },
        { FVIRTKEY | FSHIFT,             VK_F5,     IDM_RUN_CANCEL },
        { FVIRTKEY,                      VK_HOME,   IDM_VIEW_FIT },
        { FVIRTKEY,                      'F',       IDM_VIEW_FOCUS_SEL }
    };
    return ::CreateAcceleratorTableW(acc, static_cast<int>(sizeof(acc) / sizeof(acc[0])));
}

LRESULT CALLBACK MainWndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    auto* app = reinterpret_cast<StudioApp*>(::GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    switch (msg) {
        case WM_CREATE: {
            auto* cs = reinterpret_cast<CREATESTRUCTW*>(lParam);
            app = static_cast<StudioApp*>(cs->lpCreateParams);
            ::SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(app));
            app->hwnd = hwnd;
            app->dpi  = rpa::theme::GetWindowDpi(hwnd);
            rpa::theme::ApplyImmersiveDarkTitleBar(hwnd);

            app->cmd_bar    = std::make_unique<rpa::studio::CommandBar>();
            app->browser    = std::make_unique<rpa::studio::ModuleBrowser>(&app->catalog);
            app->canvas     = std::make_unique<rpa::studio::StudioCanvas>(&app->doc, &app->catalog);
            app->inspector  = std::make_unique<rpa::studio::PropertyInspector>(&app->doc, &app->catalog);
            app->output     = std::make_unique<rpa::studio::OutputPanel>();
            app->status_bar = std::make_unique<rpa::studio::StatusBar>();

            app->cmd_bar->Create(hwnd, app->hInst, 0, 0, 800, 38);
            app->browser->Create(hwnd, app->hInst, 0, 38, 240, 500);
            app->canvas->Create(hwnd, app->hInst, 244, 38, 600, 500);
            app->inspector->Create(hwnd, app->hInst, 848, 38, 290, 500);
            app->output->Create(hwnd, app->hInst, 0, 540, 1138, 160);
            app->status_bar->Create(hwnd, app->hInst, 0, 700, 1138, 24);

            app->canvas->SetUndoStack(&app->undo);
            app->canvas->SetStatusCallback([app](const std::string& m) { SetStatusText(app, m); });
            app->canvas->SetSelectionCallback([app](const std::string& nid, const std::string& note_id, size_t /*cnt*/) {
                if (!note_id.empty()) app->inspector->SetSelectedNote(note_id);
                else app->inspector->SetSelectedNode(nid);
                SyncStatusAndCommandBar(app);
            });
            app->canvas->SetCursorCallback([app](float wx, float wy) {
                int nx = static_cast<int>(wx);
                int ny = static_cast<int>(wy);
                if (nx == static_cast<int>(app->cursor_wx) && ny == static_cast<int>(app->cursor_wy)) return;
                app->cursor_wx = wx;
                app->cursor_wy = wy;
                static ULONGLONG last_tick = 0;
                ULONGLONG now = ::GetTickCount64();
                if (now - last_tick < 60) return;
                last_tick = now;
                if (app->status_bar) {
                    rpa::studio::StatusBarMetrics m;
                    m.status_text    = app->status_text;
                    m.is_running     = app->is_running;
                    m.is_error       = app->last_error;
                    m.node_count     = app->doc.nodes.size();
                    m.edge_count     = app->doc.flow_edges.size() + app->doc.data_edges.size();
                    m.selected_count = app->canvas ? app->canvas->SelectedCount() : 0;
                    m.cursor_x       = app->cursor_wx;
                    m.cursor_y       = app->cursor_wy;
                    m.zoom           = app->doc.zoom;
                    m.elapsed_ms     = app->last_elapsed_ms;
                    app->status_bar->UpdateMetrics(m);
                }
            });
            app->canvas->SetDocumentChangedCallback([app]() {
                app->inspector->Refresh();
                SyncStatusAndCommandBar(app);
            });

            app->browser->SetAddNodeCallback([app](const rpa::studio::NodeSpec& sp) {
                app->canvas->AddNodeAtViewportCenter(sp);
                SetStatusText(app, "已新增節點: " + sp.display_name);
            });
            app->browser->SetDropNodeCallback([app](const rpa::studio::NodeSpec& sp, POINT spt) {
                app->canvas->AddNodeAtScreenPos(sp, spt);
                SetStatusText(app, "已拖放新增節點: " + sp.display_name);
            });

            app->inspector->SetBeforeMutateCallback([app]() {
                app->undo.PushSnapshot(app->doc);
            });
            app->inspector->SetChangedCallback([app]() {
                app->canvas->Invalidate();
                SyncStatusAndCommandBar(app);
            });
            app->inspector->SetOpenModuleUiCallback([app](const std::string& nid) {
                app->canvas->OpenSelectedOrNodeConfig(nid);
                app->inspector->Refresh();
                SyncStatusAndCommandBar(app);
            });

            app->output->SetFocusNodeCallback([app](const std::string& nid) {
                app->canvas->FocusNode(nid);
            });
            app->output->SetCollapseCallback([app](bool) {
                LayoutChildren(app);
            });

            app->cmd_bar->SetActionCallback([app](rpa::studio::CommandAction act, RECT sr) {
                switch (act) {
                    case rpa::studio::CommandAction::Undo: ::SendMessageW(app->hwnd, WM_COMMAND, IDM_EDIT_UNDO, 0); break;
                    case rpa::studio::CommandAction::Redo: ::SendMessageW(app->hwnd, WM_COMMAND, IDM_EDIT_REDO, 0); break;
                    case rpa::studio::CommandAction::Run:  ::SendMessageW(app->hwnd, WM_COMMAND, IDM_RUN_START, 0); break;
                    case rpa::studio::CommandAction::Cancel: ::SendMessageW(app->hwnd, WM_COMMAND, IDM_RUN_CANCEL, 0); break;
                    case rpa::studio::CommandAction::FitView: ::SendMessageW(app->hwnd, WM_COMMAND, IDM_VIEW_FIT, 0); break;
                    case rpa::studio::CommandAction::AddNote: ::SendMessageW(app->hwnd, WM_COMMAND, IDM_EDIT_ADD_NOTE, 0); break;
                    case rpa::studio::CommandAction::ToggleVariables:
                        if (!app->show_right_) { app->show_right_ = true; LayoutChildren(app); }
                        app->inspector->SwitchTab(!app->inspector->IsShowingVariables());
                        break;
                    default:
                        ShowCommandDropdown(app, act, sr);
                        break;
                }
            });

            UpdateTitle(app);
            LayoutChildren(app);
            SyncStatusAndCommandBar(app);
            return 0;
        }
        case WM_SIZE:
            if (app) LayoutChildren(app);
            return 0;
        case WM_DPICHANGED: {
            if (!app) break;
            app->dpi = HIWORD(wParam);
            const RECT* suggested = reinterpret_cast<const RECT*>(lParam);
            if (suggested) {
                ::SetWindowPos(hwnd, nullptr, suggested->left, suggested->top,
                    suggested->right - suggested->left, suggested->bottom - suggested->top,
                    SWP_NOZORDER | SWP_NOACTIVATE);
            }
            LayoutChildren(app);
            return 0;
        }
        case WM_MEASUREITEM:
            if (app && rpa::studio::DarkPopupMenu::HandleMeasureItem(hwnd, reinterpret_cast<MEASUREITEMSTRUCT*>(lParam), app->dpi)) {
                return TRUE;
            }
            break;
        case WM_DRAWITEM:
            if (app && rpa::studio::DarkPopupMenu::HandleDrawItem(hwnd, reinterpret_cast<const DRAWITEMSTRUCT*>(lParam), app->dpi)) {
                return TRUE;
            }
            break;
        case WM_SETCURSOR: {
            if (app && LOWORD(lParam) == HTCLIENT) {
                POINT pt{};
                ::GetCursorPos(&pt);
                ::ScreenToClient(hwnd, &pt);
                if (::PtInRect(&app->split_left_rc_, pt) || ::PtInRect(&app->split_right_rc_, pt)) {
                    ::SetCursor(::LoadCursorW(nullptr, IDC_SIZEWE));
                    return TRUE;
                }
                if (::PtInRect(&app->split_bot_rc_, pt)) {
                    ::SetCursor(::LoadCursorW(nullptr, IDC_SIZENS));
                    return TRUE;
                }
            }
            break;
        }
        case WM_LBUTTONDOWN: {
            if (!app) break;
            POINT pt{ static_cast<short>(LOWORD(lParam)), static_cast<short>(HIWORD(lParam)) };
            if (::PtInRect(&app->split_left_rc_, pt))       app->split_drag_ = 1;
            else if (::PtInRect(&app->split_right_rc_, pt)) app->split_drag_ = 2;
            else if (::PtInRect(&app->split_bot_rc_, pt))   app->split_drag_ = 3;
            if (app->split_drag_ != 0) {
                ::SetCapture(hwnd);
                return 0;
            }
            break;
        }
        case WM_MOUSEMOVE: {
            if (!app || app->split_drag_ == 0) break;
            RECT rc{};
            ::GetClientRect(hwnd, &rc);
            int w = static_cast<int>(rc.right - rc.left);
            int h = static_cast<int>(rc.bottom - rc.top);
            int sx = static_cast<short>(LOWORD(lParam));
            int sy = static_cast<short>(HIWORD(lParam));
            if (app->split_drag_ == 1) {
                app->left_w_dip = std::clamp(rpa::theme::UnscaleDip(sx, app->dpi), 180, 420);
            } else if (app->split_drag_ == 2) {
                app->right_w_dip = std::clamp(rpa::theme::UnscaleDip(w - sx, app->dpi), 220, 460);
            } else if (app->split_drag_ == 3) {
                int sh = rpa::theme::ScaleDip(rpa::theme::kStatusBarHeight, app->dpi);
                app->bottom_h_dip = std::clamp(rpa::theme::UnscaleDip(h - sh - sy, app->dpi), 90, 360);
            }
            LayoutChildren(app);
            return 0;
        }
        case WM_LBUTTONUP:
            if (app && app->split_drag_ != 0) {
                app->split_drag_ = 0;
                ::ReleaseCapture();
                return 0;
            }
            break;
        case WM_PAINT: {
            PAINTSTRUCT ps{};
            HDC hdc = ::BeginPaint(hwnd, &ps);
            HBRUSH br = ::CreateSolidBrush(rpa::theme::kBgApp.ToColorRef());
            ::FillRect(hdc, &ps.rcPaint, br);
            ::DeleteObject(br);
            ::EndPaint(hwnd, &ps);
            return 0;
        }
        case WM_HOTKEY:
            if (app && wParam == HOTKEY_STOP_GLOBAL) {
                RequestWorkflowCancel(app);
                return 0;
            }
            break;
        case WM_TIMER:
            if (app && wParam == IDT_RUN_CLOCK && app->is_running) {
                /* 備援偵測：即使 RegisterHotKey 被其他程式佔用，仍可透過非同步按鍵狀態觸發中止 */
                if ((::GetAsyncKeyState(VK_SHIFT) & 0x8000) && (::GetAsyncKeyState(VK_F5) & 0x8000)) {
                    RequestWorkflowCancel(app);
                }
                auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(
                    std::chrono::steady_clock::now() - app->run_start_tp).count();
                app->last_elapsed_ms = ms;
                if (!app->cancel_requested) {
                    char buf[96];
                    std::snprintf(buf, sizeof(buf), "執行中 (%lld.%01lld s) · 全域 Shift+F5 中止",
                        static_cast<long long>(ms / 1000), static_cast<long long>((ms % 1000) / 100));
                    SetStatusText(app, buf);
                }
                return 0;
            }
            break;
        case WM_COMMAND: {
            if (!app) break;
            WORD id = LOWORD(wParam);
            switch (id) {
                case IDM_FILE_NEW:
                    if (app->is_running) return 0;
                    app->undo.Clear();
                    app->doc.Clear();
                    if (const auto* sp = app->catalog.Find("core.flow.start")) {
                        app->doc.AddNode(*sp, 80.0f, 160.0f);
                    }
                    app->current_file_path.clear();
                    app->canvas->ClearAllNodeExecStates();
                    app->inspector->ClearAllTelemetry();
                    app->inspector->SetSelectedNode("");
                    app->output->ClearProblems();
                    UpdateTitle(app);
                    SetStatusText(app, "已建立新工作流");
                    app->canvas->Invalidate();
                    return 0;
                case IDM_FILE_OPEN: {
                    if (app->is_running) return 0;
                    std::string path;
                    if (OpenFileDialog(hwnd, false, path)) {
                        std::string content, err;
                        if (rpa::ReadFileUtf8(path, content, &err) &&
                            app->doc.LoadFromJson(content, app->catalog, &err)) {
                            app->undo.Clear();
                            app->current_file_path = path;
                            app->canvas->ClearAllNodeExecStates();
                            app->inspector->ClearAllTelemetry();
                            app->inspector->SetSelectedNode("");
                            UpdateTitle(app);
                            SetStatusText(app, "已載入: " + path);
                            app->canvas->Invalidate();
                        } else {
                            SetStatusText(app, "載入失敗: " + err, true);
                        }
                    }
                    return 0;
                }
                case IDM_FILE_SAVE:
                case IDM_FILE_SAVEAS: {
                    std::string path = app->current_file_path;
                    if (id == IDM_FILE_SAVEAS || path.empty()) {
                        if (!OpenFileDialog(hwnd, true, path)) return 0;
                    }
                    std::string err;
                    if (rpa::WriteFileUtf8(path, app->doc.SerializeToJson(true), &err)) {
                        app->current_file_path = path;
                        UpdateTitle(app);
                        SetStatusText(app, "已儲存: " + path);
                    } else {
                        SetStatusText(app, "儲存失敗: " + err, true);
                    }
                    return 0;
                }
                case IDM_FILE_EXPORT_DIR: {
                    std::string exe_dir = GetExeDirUtf8();
                    std::string out_dir = exe_dir + "\\exported_bot";
                    rpa::studio::ExportRuntimeConfig cfg;
                    cfg.engine_dll_path = exe_dir + "\\WorkflowEngine.dll";
                    cfg.runner_exe_path = exe_dir + "\\rpa_runner.exe";
                    cfg.include_runner  = true;
                    std::string err;
                    if (rpa::studio::ExportToDirectory(app->doc, app->catalog, cfg, out_dir, &err)) {
                        SetStatusText(app, "已匯出目錄: " + out_dir);
                        app->output->AppendLog(rpa::studio::OutputSeverity::Success, "", "匯出目錄成功: " + out_dir);
                    } else {
                        SetStatusText(app, "匯出失敗: " + err, true);
                    }
                    return 0;
                }
                case IDM_FILE_EXPORT_SINGLE: {
                    wchar_t file_buf[MAX_PATH] = L"exported_bot.exe";
                    OPENFILENAMEW ofn{};
                    ofn.lStructSize = sizeof(OPENFILENAMEW);
                    ofn.hwndOwner   = hwnd;
                    ofn.lpstrFilter = L"Standalone Executable (*.exe)\0*.exe\0";
                    ofn.lpstrFile   = file_buf;
                    ofn.nMaxFile    = MAX_PATH;
                    ofn.lpstrDefExt = L"exe";
                    ofn.Flags       = OFN_OVERWRITEPROMPT | OFN_PATHMUSTEXIST;
                    if (::GetSaveFileNameW(&ofn)) {
                        std::string exe_dir = GetExeDirUtf8();
                        rpa::studio::ExportRuntimeConfig cfg;
                        cfg.engine_dll_path      = exe_dir + "\\WorkflowEngine.dll";
                        cfg.runner_exe_path      = exe_dir + "\\rpa_runner.exe";
                        cfg.bundle_stub_exe_path = exe_dir + "\\rpa_bundle_stub.exe";
                        cfg.include_runner       = true;
                        std::string out_exe = rpa::WideToUtf8(file_buf);
                        std::string err;
                        if (rpa::studio::ExportToSingleFile(app->doc, app->catalog, cfg, out_exe, &err)) {
                            SetStatusText(app, "已匯出執行檔: " + out_exe);
                            app->output->AppendLog(rpa::studio::OutputSeverity::Success, "", "單檔匯出成功: " + out_exe);
                        } else {
                            SetStatusText(app, "單檔匯出失敗: " + err, true);
                        }
                    }
                    return 0;
                }
                case IDM_FILE_EXIT:
                    ::PostMessageW(hwnd, WM_CLOSE, 0, 0);
                    return 0;

                case IDM_EDIT_UNDO:
                    if (!app->is_running && app->undo.Undo(app->doc, app->catalog)) {
                        app->inspector->SetSelectedNode("");
                        app->canvas->Invalidate();
                        SetStatusText(app, "已復原");
                    }
                    return 0;
                case IDM_EDIT_REDO:
                    if (!app->is_running && app->undo.Redo(app->doc, app->catalog)) {
                        app->inspector->SetSelectedNode("");
                        app->canvas->Invalidate();
                        SetStatusText(app, "已重做");
                    }
                    return 0;
                case IDM_EDIT_COPY:      app->canvas->CopySelection(); return 0;
                case IDM_EDIT_PASTE:     app->canvas->PasteClipboard(); return 0;
                case IDM_EDIT_DUPLICATE: app->canvas->DuplicateSelection(); return 0;
                case IDM_EDIT_SELECT_ALL:app->canvas->SelectAll(); return 0;
                case IDM_EDIT_DELETE:    app->canvas->DeleteSelection(); return 0;
                case IDM_EDIT_ADD_NOTE:  app->canvas->AddNoteAtViewportCenter(); return 0;

                case IDM_RUN_START:  StartWorkflowExecution(app); return 0;
                case IDM_RUN_CANCEL: RequestWorkflowCancel(app); return 0;

                case IDM_VIEW_RESET:     app->canvas->ResetViewport(); return 0;
                case IDM_VIEW_FIT:       app->canvas->FitView(); return 0;
                case IDM_VIEW_FOCUS_SEL: app->canvas->FocusSelected(); return 0;
                case IDM_VIEW_TOGGLE_LEFT:   app->show_left_   = !app->show_left_;   LayoutChildren(app); return 0;
                case IDM_VIEW_TOGGLE_RIGHT:  app->show_right_  = !app->show_right_;  LayoutChildren(app); return 0;
                case IDM_VIEW_TOGGLE_BOTTOM: app->show_bottom_ = !app->show_bottom_; LayoutChildren(app); return 0;

                case IDM_ZOOM_25:  app->canvas->SetZoom(0.25f); return 0;
                case IDM_ZOOM_50:  app->canvas->SetZoom(0.50f); return 0;
                case IDM_ZOOM_100: app->canvas->SetZoom(1.00f); return 0;
                case IDM_ZOOM_150: app->canvas->SetZoom(1.50f); return 0;
                case IDM_ZOOM_200: app->canvas->SetZoom(2.00f); return 0;
            }
            break;
        }
        case WM_APP_ENGINE_EVT: {
            if (!app) break;
            std::queue<QueuedEngineEvent> local;
            {
                std::lock_guard<std::mutex> lock(app->evt_mutex);
                std::swap(local, app->evt_queue);
            }
            while (!local.empty()) {
                const auto& ev = local.front();
                if (ev.event_type == RPA_EVENT_NODE_STARTED) {
                    app->node_start_tp_[ev.node_id] = std::chrono::steady_clock::now();
                    app->canvas->SetNodeExecState(ev.node_id, rpa::studio::NodeExecVisualState::Running);
                    app->inspector->SetNodeTelemetry(ev.node_id, { 1, -1, "" });
                } else if (ev.event_type == RPA_EVENT_NODE_FINISHED) {
                    int64_t dur = -1;
                    if (auto it = app->node_start_tp_.find(ev.node_id); it != app->node_start_tp_.end()) {
                        dur = std::chrono::duration_cast<std::chrono::milliseconds>(
                            std::chrono::steady_clock::now() - it->second).count();
                    }
                    bool ok = (ev.status == RPA_OK);
                    app->canvas->SetNodeDurationMs(ev.node_id, dur);
                    app->canvas->SetNodeExecState(ev.node_id,
                        ok ? rpa::studio::NodeExecVisualState::Succeeded
                           : rpa::studio::NodeExecVisualState::Failed);
                    if (!ok && !ev.message.empty()) {
                        app->canvas->SetNodeErrorText(ev.node_id, ev.message);
                    }
                    app->inspector->SetNodeTelemetry(ev.node_id, { ok ? 2 : 3, dur, ev.message });
                    if (!ok) {
                        app->output->AppendLog(rpa::studio::OutputSeverity::Error, ev.node_id,
                            ev.message.empty() ? ("節點執行失敗 (code=" + std::to_string(ev.status) + ")") : ev.message);
                    }
                } else if (ev.event_type == RPA_EVENT_LOG) {
                    auto sev = (ev.state >= RPA_LOG_ERROR) ? rpa::studio::OutputSeverity::Error
                             : (ev.state == RPA_LOG_WARN)  ? rpa::studio::OutputSeverity::Warning
                                                           : rpa::studio::OutputSeverity::Info;
                    app->output->AppendLog(sev, ev.node_id, ev.message);
                } else if (ev.event_type == RPA_EVENT_SESSION_FINISHED) {
                    auto total_ms = std::chrono::duration_cast<std::chrono::milliseconds>(
                        std::chrono::steady_clock::now() - app->run_start_tp).count();
                    app->last_elapsed_ms = total_ms;
                    bool failed = (ev.state == RPA_SESSION_FAILED || ev.state == RPA_SESSION_TAINTED);

                    /* 取得詳細錯誤來源以標記失敗節點 */
                    if (failed && app->session) {
                        int32_t st_out = 0;
                        RpaErrorInfo serr{};
                        serr.struct_size = sizeof(RpaErrorInfo);
                        if (RpaEngine_GetSessionState(app->session, &st_out, &serr) == RPA_OK && serr.source[0] != '\0') {
                            app->canvas->SetNodeExecState(serr.source, rpa::studio::NodeExecVisualState::Failed);
                            app->canvas->SetNodeErrorText(serr.source, serr.message);
                            std::vector<rpa::studio::OutputEntry> probs;
                            probs.push_back({ "", rpa::studio::OutputSeverity::Error, serr.source, serr.message });
                            app->output->SetProblems(std::move(probs));
                            app->output->SwitchToProblemsTab();
                        }
                    }

                    CleanupEngineSession(app);
                    app->output->AppendLog(
                        failed ? rpa::studio::OutputSeverity::Error : rpa::studio::OutputSeverity::Success,
                        "", ev.message + " (" + std::to_string(total_ms) + " ms)"
                    );
                    SetStatusText(app, ev.message, failed);
                }
                local.pop();
            }
            return 0;
        }
        case WM_CLOSE:
            if (app) {
                SaveStudioSettings(app);
                CleanupEngineSession(app);
            }
            ::DestroyWindow(hwnd);
            return 0;
        case WM_DESTROY:
            ::PostQuitMessage(0);
            return 0;
    }
    return ::DefWindowProcW(hwnd, msg, wParam, lParam);
}

void EnablePerMonitorDpi() {
    using PFN_SetProcessDpiAwarenessContext = BOOL(WINAPI*)(HANDLE);
    HMODULE user32 = ::GetModuleHandleW(L"user32.dll");
    if (user32) {
        auto fn = reinterpret_cast<PFN_SetProcessDpiAwarenessContext>(
            ::GetProcAddress(user32, "SetProcessDpiAwarenessContext"));
        if (fn && fn(reinterpret_cast<HANDLE>(-4))) return;
    }
    ::SetProcessDPIAware();
}

} /* namespace */

int WINAPI wWinMain(HINSTANCE hInstance, HINSTANCE, PWSTR, int nCmdShow) {
    EnablePerMonitorDpi();
    StudioApp app;
    app.hInst = hInstance;

    std::string exe_dir = GetExeDirUtf8();
    app.modules_dir    = exe_dir + "\\modules";
    app.modules_ui_dir = exe_dir + "\\modules_ui";
    app.settings_path  = exe_dir + "\\Studio.settings.json";
    LoadStudioSettings(&app);

    RpaEngineConfig cfg{};
    cfg.struct_size      = sizeof(RpaEngineConfig);
    cfg.modules_dir_utf8 = app.modules_dir.c_str();
    if (RpaEngine_Create(&cfg, &app.engine) != RPA_OK) {
        ::MessageBoxW(nullptr, L"無法初始化 WorkflowEngine.dll", L"錯誤", MB_ICONERROR);
        return 1;
    }

    app.catalog.Load(app.modules_dir, app.modules_ui_dir);

    if (const auto* start_spec = app.catalog.Find("core.flow.start")) {
        app.doc.AddNode(*start_spec, 80.0f, 160.0f);
    }

    const wchar_t* cls_name = L"RpaStudioMainWindow";
    WNDCLASSEXW wc{};
    wc.cbSize        = sizeof(WNDCLASSEXW);
    wc.lpfnWndProc   = &MainWndProc;
    wc.hInstance     = hInstance;
    wc.hCursor       = ::LoadCursorW(nullptr, IDC_ARROW);
    wc.hbrBackground = nullptr;
    wc.lpszClassName = cls_name;
    ::RegisterClassExW(&wc);

    HWND hwnd = ::CreateWindowExW(
        0, cls_name, L"RPA Studio",
        WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN,
        CW_USEDEFAULT, CW_USEDEFAULT, 1340, 820,
        nullptr, nullptr, hInstance, &app
    );
    if (!hwnd) {
        RpaEngine_Destroy(app.engine);
        return 1;
    }

    HACCEL haccel = CreateStudioAccelerators();
    ::ShowWindow(hwnd, nCmdShow);
    ::UpdateWindow(hwnd);

    MSG msg{};
    while (::GetMessageW(&msg, nullptr, 0, 0) > 0) {
        /* 當焦點位於 EDIT 控制項時，讓標準編輯快捷鍵（如 Ctrl+C/V/Z/A/Del）先由控制項本身處理 */
        HWND focus = ::GetFocus();
        bool in_edit = false;
        if (focus) {
            wchar_t fcls[32]{};
            ::GetClassNameW(focus, fcls, 32);
            in_edit = (::lstrcmpiW(fcls, L"Edit") == 0);
        }
        if (!in_edit && haccel && ::TranslateAcceleratorW(hwnd, haccel, &msg)) {
            continue;
        }
        ::TranslateMessage(&msg);
        ::DispatchMessageW(&msg);
    }

    if (haccel) ::DestroyAcceleratorTable(haccel);
    CleanupEngineSession(&app);
    RpaEngine_Destroy(app.engine);
    return 0;
}
