/*
 * main.cpp — Studio UI 主視窗與 WorkflowEngine 背景執行整合
 *
 * 規範依據：docs/ARCHITECTURE.md (v1.1) 第 5、7、10、11、12 節
 */

#include "studio_canvas.h"
#include "studio_exporter.h"
#include "rpa_engine_api.h"
#include "rpa_os_utils.h"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <commdlg.h>

#include <memory>
#include <mutex>
#include <queue>
#include <string>

namespace {

enum {
    IDM_FILE_NEW      = 3001,
    IDM_FILE_OPEN     = 3002,
    IDM_FILE_SAVE     = 3003,
    IDM_FILE_SAVEAS   = 3004,
    IDM_FILE_EXPORT_DIR    = 3006,
    IDM_FILE_EXPORT_SINGLE = 3007,
    IDM_FILE_EXIT     = 3005,
    IDM_RUN_START     = 3101,
    IDM_RUN_CANCEL    = 3102,
    IDM_VIEW_RESET    = 3201,
    IDC_NODE_LISTBOX  = 3301,
    IDC_STATUS_LABEL  = 3302,
    WM_APP_ENGINE_EVT = WM_APP + 1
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
    HWND                         list_nodes = nullptr;
    HWND                         lbl_status = nullptr;
    rpa::studio::NodeCatalog     catalog;
    rpa::studio::StudioDocument  doc;
    std::unique_ptr<rpa::studio::StudioCanvas> canvas;

    std::string                  current_file_path;
    std::string                  modules_dir;
    std::string                  modules_ui_dir;

    RpaEngineHandle              engine  = nullptr;
    RpaWorkflowHandle            running_wf = nullptr;
    RpaSessionHandle             session = nullptr;
    bool                         is_running = false;

    std::mutex                   evt_mutex;
    std::queue<QueuedEngineEvent> evt_queue;
};

std::string GetExeDirUtf8() {
    wchar_t buf[MAX_PATH]{};
    DWORD n = ::GetModuleFileNameW(nullptr, buf, MAX_PATH);
    std::string full = rpa::WideToUtf8(std::wstring_view(buf, n));
    size_t pos = full.find_last_of("\\/");
    return (pos == std::string::npos) ? "." : full.substr(0, pos);
}

void SetStatusText(StudioApp* app, const std::string& msg) {
    if (app && app->lbl_status) {
        std::wstring w = rpa::Utf8ToWide("  " + msg);
        ::SetWindowTextW(app->lbl_status, w.c_str());
    }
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
}

void StartWorkflowExecution(StudioApp* app) {
    if (app->is_running) {
        SetStatusText(app, "工作流正在執行中");
        return;
    }
    CleanupEngineSession(app);
    app->canvas->ClearAllNodeExecStates();

    std::string wf_json = app->doc.SerializeToJson(false);
    RpaErrorInfo err{};
    err.struct_size = sizeof(RpaErrorInfo);

    RpaStatus st = RpaEngine_LoadWorkflowJson(
        app->engine, wf_json.data(), wf_json.size(), &app->running_wf, &err
    );
    if (st != RPA_OK || !app->running_wf) {
        SetStatusText(app, std::string("工作流驗證失敗: ") + err.message);
        return;
    }

    RpaRunOptions opts{};
    opts.struct_size     = sizeof(RpaRunOptions);
    opts.run_async       = 1;
    opts.event_cb        = &EngineEventBridge;
    opts.event_user_data = app;

    st = RpaEngine_Start(app->engine, app->running_wf, &opts, &app->session, &err);
    if (st != RPA_OK) {
        SetStatusText(app, std::string("啟動工作流失敗: ") + err.message);
        CleanupEngineSession(app);
        return;
    }
    app->is_running = true;
    SetStatusText(app, "工作流執行中...");
}

void PopulateNodeListBox(StudioApp* app) {
    ::SendMessageW(app->list_nodes, LB_RESETCONTENT, 0, 0);
    for (const auto& sp : app->catalog.Specs()) {
        std::wstring label = rpa::Utf8ToWide("[" + sp.category + "] " + sp.display_name);
        ::SendMessageW(app->list_nodes, LB_ADDSTRING, 0, reinterpret_cast<LPARAM>(label.c_str()));
    }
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

LRESULT CALLBACK MainWndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    auto* app = reinterpret_cast<StudioApp*>(::GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    switch (msg) {
        case WM_CREATE: {
            auto* cs = reinterpret_cast<CREATESTRUCTW*>(lParam);
            app = static_cast<StudioApp*>(cs->lpCreateParams);
            ::SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(app));
            app->hwnd = hwnd;

            HMENU menubar = ::CreateMenu();
            HMENU m_file  = ::CreatePopupMenu();
            ::AppendMenuW(m_file, MF_STRING, IDM_FILE_NEW,    L"新增工作流");
            ::AppendMenuW(m_file, MF_STRING, IDM_FILE_OPEN,   L"開啟...");
            ::AppendMenuW(m_file, MF_STRING, IDM_FILE_SAVE,   L"儲存");
            ::AppendMenuW(m_file, MF_STRING, IDM_FILE_SAVEAS, L"另存新檔...");
            ::AppendMenuW(m_file, MF_SEPARATOR, 0, nullptr);
            ::AppendMenuW(m_file, MF_STRING, IDM_FILE_EXPORT_DIR,    L"匯出最小化執行目錄...");
            ::AppendMenuW(m_file, MF_STRING, IDM_FILE_EXPORT_SINGLE, L"匯出單一獨立執行檔 (.exe)...");
            ::AppendMenuW(m_file, MF_SEPARATOR, 0, nullptr);
            ::AppendMenuW(m_file, MF_STRING, IDM_FILE_EXIT,   L"結束");

            HMENU m_run = ::CreatePopupMenu();
            ::AppendMenuW(m_run, MF_STRING, IDM_RUN_START,  L"執行工作流 (F5)");
            ::AppendMenuW(m_run, MF_STRING, IDM_RUN_CANCEL, L"中止執行");

            HMENU m_view = ::CreatePopupMenu();
            ::AppendMenuW(m_view, MF_STRING, IDM_VIEW_RESET, L"重設畫布視口");

            ::AppendMenuW(menubar, MF_POPUP, reinterpret_cast<UINT_PTR>(m_file), L"檔案");
            ::AppendMenuW(menubar, MF_POPUP, reinterpret_cast<UINT_PTR>(m_run),  L"執行");
            ::AppendMenuW(menubar, MF_POPUP, reinterpret_cast<UINT_PTR>(m_view), L"檢視");
            ::SetMenu(hwnd, menubar);

            HFONT font = static_cast<HFONT>(::GetStockObject(DEFAULT_GUI_FONT));
            app->list_nodes = ::CreateWindowExW(
                WS_EX_CLIENTEDGE, L"LISTBOX", L"",
                WS_CHILD | WS_VISIBLE | WS_VSCROLL | LBS_NOTIFY | LBS_NOINTEGRALHEIGHT,
                0, 0, 230, 500, hwnd, reinterpret_cast<HMENU>(static_cast<UINT_PTR>(IDC_NODE_LISTBOX)), app->hInst, nullptr
            );
            app->lbl_status = ::CreateWindowExW(
                0, L"STATIC", L"  就緒（右鍵空白處新增節點、雙擊節點設定參數）",
                WS_CHILD | WS_VISIBLE | SS_LEFT | SS_CENTERIMAGE,
                0, 0, 800, 24, hwnd, reinterpret_cast<HMENU>(static_cast<UINT_PTR>(IDC_STATUS_LABEL)), app->hInst, nullptr
            );
            ::SendMessageW(app->list_nodes, WM_SETFONT, reinterpret_cast<WPARAM>(font), TRUE);
            ::SendMessageW(app->lbl_status, WM_SETFONT, reinterpret_cast<WPARAM>(font), TRUE);

            app->canvas = std::make_unique<rpa::studio::StudioCanvas>(&app->doc, &app->catalog);
            app->canvas->Create(hwnd, app->hInst, 230, 0, 800, 550);
            app->canvas->SetStatusCallback([app](const std::string& m) { SetStatusText(app, m); });

            PopulateNodeListBox(app);
            return 0;
        }
        case WM_SIZE: {
            if (!app) break;
            int w = LOWORD(lParam);
            int h = HIWORD(lParam);
            const int side_w = 230;
            const int status_h = 24;
            int canvas_h = (h > status_h) ? (h - status_h) : 1;
            int canvas_w = (w > side_w)   ? (w - side_w)   : 1;
            if (app->list_nodes) ::MoveWindow(app->list_nodes, 0, 0, side_w, canvas_h, TRUE);
            if (app->canvas)     app->canvas->Resize(side_w, 0, canvas_w, canvas_h);
            if (app->lbl_status) ::MoveWindow(app->lbl_status, 0, canvas_h, w, status_h, TRUE);
            return 0;
        }
        case WM_COMMAND: {
            if (!app) break;
            WORD id   = LOWORD(wParam);
            WORD code = HIWORD(wParam);
            if (id == IDC_NODE_LISTBOX && code == LBN_DBLCLK) {
                LRESULT sel = ::SendMessageW(app->list_nodes, LB_GETCURSEL, 0, 0);
                const auto& specs = app->catalog.Specs();
                if (sel >= 0 && static_cast<size_t>(sel) < specs.size()) {
                    const auto& sp = specs[static_cast<size_t>(sel)];
                    std::string nid = app->doc.AddNode(sp, 120.0f - app->doc.pan_x, 120.0f - app->doc.pan_y);
                    SetStatusText(app, "已加入節點: " + sp.display_name + " (" + nid + ")");
                    app->canvas->Invalidate();
                }
                return 0;
            }
            switch (id) {
                case IDM_FILE_NEW:
                    app->doc.Clear();
                    app->current_file_path.clear();
                    app->canvas->ClearAllNodeExecStates();
                    SetStatusText(app, "已建立新工作流");
                    return 0;
                case IDM_FILE_OPEN: {
                    std::string path;
                    if (OpenFileDialog(hwnd, false, path)) {
                        std::string content, err;
                        if (rpa::ReadFileUtf8(path, content, &err) &&
                            app->doc.LoadFromJson(content, app->catalog, &err)) {
                            app->current_file_path = path;
                            app->canvas->ClearAllNodeExecStates();
                            SetStatusText(app, "已載入工作流: " + path);
                        } else {
                            SetStatusText(app, "載入失敗: " + err);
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
                        SetStatusText(app, "已儲存工作流: " + path);
                    } else {
                        SetStatusText(app, "儲存失敗: " + err);
                    }
                    return 0;
                }
                case IDM_FILE_EXIT:
                    ::PostMessageW(hwnd, WM_CLOSE, 0, 0);
                    return 0;
                case IDM_FILE_EXPORT_DIR: {
                    std::string exe_dir = GetExeDirUtf8();
                    std::string out_dir = exe_dir + "\\exported_bot";
                    rpa::studio::ExportRuntimeConfig cfg;
                    cfg.engine_dll_path = exe_dir + "\\WorkflowEngine.dll";
                    cfg.runner_exe_path = exe_dir + "\\rpa_runner.exe";
                    cfg.include_runner  = true;
                    std::string err;
                    if (rpa::studio::ExportToDirectory(app->doc, app->catalog, cfg, out_dir, &err)) {
                        SetStatusText(app, "已匯出最小化執行目錄至: " + out_dir);
                    } else {
                        SetStatusText(app, "匯出失敗: " + err);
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
                            SetStatusText(app, "已匯出單一獨立執行檔: " + out_exe);
                        } else {
                            SetStatusText(app, "單檔匯出失敗: " + err);
                        }
                    }
                    return 0;
                }
                case IDM_RUN_START:
                    StartWorkflowExecution(app);
                    return 0;
                case IDM_RUN_CANCEL:
                    if (app->session) {
                        RpaEngine_Cancel(app->session);
                        SetStatusText(app, "已發送中止請求...");
                    }
                    return 0;
                case IDM_VIEW_RESET:
                    app->canvas->ResetViewport();
                    return 0;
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
                    app->canvas->SetNodeExecState(ev.node_id, rpa::studio::NodeExecVisualState::Running);
                } else if (ev.event_type == RPA_EVENT_NODE_FINISHED) {
                    app->canvas->SetNodeExecState(ev.node_id,
                        (ev.status == RPA_OK) ? rpa::studio::NodeExecVisualState::Succeeded
                                              : rpa::studio::NodeExecVisualState::Failed);
                } else if (ev.event_type == RPA_EVENT_SESSION_FINISHED) {
                    app->is_running = false;
                    SetStatusText(app, "執行結束: " + ev.message);
                }
                local.pop();
            }
            return 0;
        }
        case WM_CLOSE:
            if (app) CleanupEngineSession(app);
            ::DestroyWindow(hwnd);
            return 0;
        case WM_DESTROY:
            ::PostQuitMessage(0);
            return 0;
    }
    return ::DefWindowProcW(hwnd, msg, wParam, lParam);
}

// 啟用 Per-Monitor V2 DPI 感知，確保多螢幕不同縮放率下座標與截圖解析度精準
void EnablePerMonitorDpi() {
    using PFN_SetProcessDpiAwarenessContext = BOOL(WINAPI*)(HANDLE);
    HMODULE user32 = ::GetModuleHandleW(L"user32.dll");
    if (user32) {
        auto fn = reinterpret_cast<PFN_SetProcessDpiAwarenessContext>(
            ::GetProcAddress(user32, "SetProcessDpiAwarenessContext"));
        if (fn && fn(reinterpret_cast<HANDLE>(-4))) { // DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2
            return;
        }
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

    RpaEngineConfig cfg{};
    cfg.struct_size      = sizeof(RpaEngineConfig);
    cfg.modules_dir_utf8 = app.modules_dir.c_str();
    if (RpaEngine_Create(&cfg, &app.engine) != RPA_OK) {
        ::MessageBoxW(nullptr, L"無法初始化 WorkflowEngine.dll", L"錯誤", MB_ICONERROR);
        return 1;
    }

    app.catalog.Load(app.modules_dir, app.modules_ui_dir);

    /* 預先放入 Start 節點方便快速開始 */
    if (const auto* start_spec = app.catalog.Find("core.flow.start")) {
        app.doc.AddNode(*start_spec, 80.0f, 160.0f);
    }

    const wchar_t* cls_name = L"RpaStudioMainWindow";
    WNDCLASSEXW wc{};
    wc.cbSize        = sizeof(WNDCLASSEXW);
    wc.lpfnWndProc   = &MainWndProc;
    wc.hInstance     = hInstance;
    wc.hCursor       = ::LoadCursorW(nullptr, IDC_ARROW);
    wc.hbrBackground = reinterpret_cast<HBRUSH>(COLOR_WINDOW + 1);
    wc.lpszClassName = cls_name;
    ::RegisterClassExW(&wc);

    HWND hwnd = ::CreateWindowExW(
        0, cls_name, L"RPA Studio — 輕量化節點式自動化設計介面",
        WS_OVERLAPPEDWINDOW, CW_USEDEFAULT, CW_USEDEFAULT, 1180, 740,
        nullptr, nullptr, hInstance, &app
    );
    if (!hwnd) {
        RpaEngine_Destroy(app.engine);
        return 1;
    }

    ::ShowWindow(hwnd, nCmdShow);
    ::UpdateWindow(hwnd);

    MSG msg{};
    while (::GetMessageW(&msg, nullptr, 0, 0) > 0) {
        ::TranslateMessage(&msg);
        ::DispatchMessageW(&msg);
    }

    CleanupEngineSession(&app);
    RpaEngine_Destroy(app.engine);
    return 0;
}
