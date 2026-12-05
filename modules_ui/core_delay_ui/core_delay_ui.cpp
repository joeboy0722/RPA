/*
 * core_delay_ui.cpp — core.delay 功能模塊專屬 UI DLL (core.delay.ui.dll)
 *
 * 規範依據：docs/ARCHITECTURE.md (v1.1) 第 7 節
 * 1. 純 Win32 原生獨立模態視窗，可由 Studio 或任意外部宿主程式呼叫。
 * 2. 嚴禁依賴 Studio UI 或 WorkflowEngine.dll。
 * 3. 單節點測試時透過 test_ctx->module_dll_path 按需載入 core.delay.dll 執行。
 */

#include "rpa_module_ui_api.h"
#include "rpa_module_api.h"
#include "rpa_json.h"
#include "rpa_os_utils.h"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>

namespace {

HINSTANCE g_hInst = nullptr;

enum {
    IDC_EDIT_DURATION = 1001,
    IDC_BTN_TEST      = 1002,
    IDC_STATIC_RESULT = 1003,
    IDC_BTN_100MS     = 1004,
    IDC_BTN_500MS     = 1005,
    IDC_BTN_1000MS    = 1006,
    IDC_BTN_3000MS    = 1007
};

struct DelayDialogState {
    int64_t                 duration_ms = 1000;
    const RpaUiTestContext* test_ctx    = nullptr;
    RpaUiResultCallback     on_result   = nullptr;
    void*                   user_data   = nullptr;

    HWND                    hwnd        = nullptr;
    HWND                    edit_dur    = nullptr;
    HWND                    lbl_result  = nullptr;
    HFONT                   font        = nullptr;
    bool                    closed      = false;
    bool                    confirmed   = false;
};

std::string GetControlTextUtf8(HWND ctrl) {
    int len = ::GetWindowTextLengthW(ctrl);
    if (len <= 0) return {};
    std::wstring wbuf(static_cast<size_t>(len + 1), L'\0');
    int copied = ::GetWindowTextW(ctrl, wbuf.data(), len + 1);
    wbuf.resize(static_cast<size_t>(copied));
    return rpa::WideToUtf8(wbuf);
}

void SetControlTextUtf8(HWND ctrl, const std::string& utf8) {
    std::wstring w = rpa::Utf8ToWide(utf8);
    ::SetWindowTextW(ctrl, w.c_str());
}

void RunSingleNodeTest(DelayDialogState* st) {
    if (!st->test_ctx || !st->test_ctx->module_dll_path || st->test_ctx->module_dll_path[0] == '\0') {
        SetControlTextUtf8(st->lbl_result, "未提供功能模塊 DLL 路徑，無法執行測試");
        return;
    }

    std::string dur_str = GetControlTextUtf8(st->edit_dur);
    char* endp = nullptr;
    int64_t dur_val = std::strtoll(dur_str.c_str(), &endp, 10);
    if (dur_str.empty() || endp == dur_str.c_str() || *endp != '\0') {
        SetControlTextUtf8(st->lbl_result, "請輸入有效的整數毫秒數");
        return;
    }

    rpa::SafeLibrary lib;
    std::string err;
    if (!lib.Load(st->test_ctx->module_dll_path, &err)) {
        SetControlTextUtf8(st->lbl_result, "載入模塊失敗: " + err);
        return;
    }

    auto query_fn = lib.GetSymbol<PFN_RpaModule_QueryInterface>(RPA_MODULE_QUERY_INTERFACE_SYMBOL);
    if (!query_fn) {
        SetControlTextUtf8(st->lbl_result, "模塊未匯出 RpaModule_QueryInterface");
        return;
    }

    RpaModuleVTable vt{};
    vt.struct_size = sizeof(RpaModuleVTable);
    if (query_fn(RPA_ABI_VERSION_CURRENT, &vt) != RPA_OK || !vt.module_init || !vt.instance_create || !vt.instance_execute) {
        SetControlTextUtf8(st->lbl_result, "模塊 ABI 介面不相容");
        return;
    }

    RpaHostContext host{};
    host.struct_size = sizeof(RpaHostContext);
    host.host_abi_version = RPA_ABI_VERSION_CURRENT;

    RpaModuleHandle mod = nullptr;
    if (vt.module_init(&host, &mod) != RPA_OK || !mod) {
        SetControlTextUtf8(st->lbl_result, "module_init 失敗");
        return;
    }

    RpaInstanceHandle inst = nullptr;
    if (vt.instance_create(mod, &inst) != RPA_OK || !inst) {
        vt.module_shutdown(mod);
        SetControlTextUtf8(st->lbl_result, "instance_create 失敗");
        return;
    }

    rpa::JsonValue cfg = rpa::JsonValue::MakeObject();
    cfg.Set("default_duration_ms", dur_val);
    std::string cfg_str = rpa::SerializeJson(cfg, false);

    RpaStatus cst = vt.instance_configure(inst, cfg_str.data(), cfg_str.size());
    RpaErrorInfo val_err{};
    val_err.struct_size = sizeof(RpaErrorInfo);
    RpaStatus vst = (cst == RPA_OK) ? vt.instance_validate(inst, &val_err) : cst;
    if (vst != RPA_OK) {
        SetControlTextUtf8(st->lbl_result, std::string("參數驗證失敗: ") + (val_err.message[0] ? val_err.message : "無效參數"));
        vt.instance_destroy(inst);
        vt.module_shutdown(mod);
        return;
    }

    RpaPortValueList outputs{};
    outputs.struct_size = sizeof(RpaPortValueList);
    RpaExecResult exec_res{};
    exec_res.struct_size = sizeof(RpaExecResult);
    exec_res.error_info.struct_size = sizeof(RpaErrorInfo);

    RpaStatus est = vt.instance_execute(inst, nullptr, st->test_ctx->mock_inputs, &outputs, &exec_res);
    if (est == RPA_OK) {
        int64_t elapsed = (outputs.count > 0 && outputs.items) ? outputs.items[0].value.data.as_int : 0;
        char msg[128];
        std::snprintf(msg, sizeof(msg), "測試成功，實際耗時: %lld ms", static_cast<long long>(elapsed));
        SetControlTextUtf8(st->lbl_result, msg);
    } else {
        SetControlTextUtf8(st->lbl_result, std::string("執行失敗: ") + (exec_res.error_info.message[0] ? exec_res.error_info.message : "錯誤"));
    }

    if (vt.release_outputs && (outputs.items || outputs.internal_ctx)) {
        vt.release_outputs(inst, &outputs);
    }
    vt.instance_destroy(inst);
    vt.module_shutdown(mod);
}

LRESULT CALLBACK DelayDlgProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    auto* st = reinterpret_cast<DelayDialogState*>(::GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    switch (msg) {
        case WM_CREATE: {
            auto* cs = reinterpret_cast<CREATESTRUCTW*>(lParam);
            st = static_cast<DelayDialogState*>(cs->lpCreateParams);
            ::SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(st));
            st->hwnd = hwnd;
            st->font = static_cast<HFONT>(::GetStockObject(DEFAULT_GUI_FONT));

            HWND lbl1 = ::CreateWindowExW(0, L"STATIC", L"預設延遲時間 (ms):",
                WS_CHILD | WS_VISIBLE, 16, 18, 150, 20, hwnd, nullptr, g_hInst, nullptr);
            st->edit_dur = ::CreateWindowExW(WS_EX_CLIENTEDGE, L"EDIT", L"",
                WS_CHILD | WS_VISIBLE | WS_TABSTOP | ES_AUTOHSCROLL, 170, 15, 170, 24,
                hwnd, reinterpret_cast<HMENU>(static_cast<UINT_PTR>(IDC_EDIT_DURATION)), g_hInst, nullptr);

            HWND btn_100 = ::CreateWindowExW(0, L"BUTTON", L"100ms", WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_PUSHBUTTON,
                16, 46, 72, 24, hwnd, reinterpret_cast<HMENU>(static_cast<UINT_PTR>(IDC_BTN_100MS)), g_hInst, nullptr);
            HWND btn_500 = ::CreateWindowExW(0, L"BUTTON", L"500ms", WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_PUSHBUTTON,
                96, 46, 72, 24, hwnd, reinterpret_cast<HMENU>(static_cast<UINT_PTR>(IDC_BTN_500MS)), g_hInst, nullptr);
            HWND btn_1000 = ::CreateWindowExW(0, L"BUTTON", L"1000ms", WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_PUSHBUTTON,
                176, 46, 76, 24, hwnd, reinterpret_cast<HMENU>(static_cast<UINT_PTR>(IDC_BTN_1000MS)), g_hInst, nullptr);
            HWND btn_3000 = ::CreateWindowExW(0, L"BUTTON", L"3000ms", WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_PUSHBUTTON,
                260, 46, 76, 24, hwnd, reinterpret_cast<HMENU>(static_cast<UINT_PTR>(IDC_BTN_3000MS)), g_hInst, nullptr);

            HWND btn_test = ::CreateWindowExW(0, L"BUTTON", L"測試執行",
                WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_PUSHBUTTON, 16, 80, 95, 28,
                hwnd, reinterpret_cast<HMENU>(static_cast<UINT_PTR>(IDC_BTN_TEST)), g_hInst, nullptr);
            st->lbl_result = ::CreateWindowExW(0, L"STATIC", L"就緒",
                WS_CHILD | WS_VISIBLE, 120, 84, 225, 36,
                hwnd, reinterpret_cast<HMENU>(static_cast<UINT_PTR>(IDC_STATIC_RESULT)), g_hInst, nullptr);

            HWND btn_ok = ::CreateWindowExW(0, L"BUTTON", L"確定",
                WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_DEFPUSHBUTTON, 166, 128, 82, 28,
                hwnd, reinterpret_cast<HMENU>(static_cast<UINT_PTR>(IDOK)), g_hInst, nullptr);
            HWND btn_cancel = ::CreateWindowExW(0, L"BUTTON", L"取消",
                WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_PUSHBUTTON, 258, 128, 82, 28,
                hwnd, reinterpret_cast<HMENU>(static_cast<UINT_PTR>(IDCANCEL)), g_hInst, nullptr);

            HWND ctrls[] = { lbl1, st->edit_dur, btn_100, btn_500, btn_1000, btn_3000, btn_test, st->lbl_result, btn_ok, btn_cancel };
            for (HWND c : ctrls) {
                if (c) ::SendMessageW(c, WM_SETFONT, reinterpret_cast<WPARAM>(st->font), TRUE);
            }

            SetControlTextUtf8(st->edit_dur, std::to_string(st->duration_ms));
            return 0;
        }
        case WM_COMMAND: {
            if (!st) break;
            WORD id = LOWORD(wParam);
            if (id == IDC_BTN_100MS)  { SetControlTextUtf8(st->edit_dur, "100");  return 0; }
            if (id == IDC_BTN_500MS)  { SetControlTextUtf8(st->edit_dur, "500");  return 0; }
            if (id == IDC_BTN_1000MS) { SetControlTextUtf8(st->edit_dur, "1000"); return 0; }
            if (id == IDC_BTN_3000MS) { SetControlTextUtf8(st->edit_dur, "3000"); return 0; }
            if (id == IDC_BTN_TEST) {
                RunSingleNodeTest(st);
                return 0;
            }
            if (id == IDOK) {
                std::string dur_str = GetControlTextUtf8(st->edit_dur);
                char* endp = nullptr;
                int64_t val = std::strtoll(dur_str.c_str(), &endp, 10);
                if (dur_str.empty() || endp == dur_str.c_str() || *endp != '\0' || val < 0) {
                    SetControlTextUtf8(st->lbl_result, "請輸入 >= 0 的整數毫秒數");
                    return 0;
                }
                st->duration_ms = val;
                st->confirmed   = true;
                st->closed      = true;
                ::DestroyWindow(hwnd);
                return 0;
            }
            if (id == IDCANCEL) {
                st->confirmed = false;
                st->closed    = true;
                ::DestroyWindow(hwnd);
                return 0;
            }
            break;
        }
        case WM_CLOSE:
            if (st) {
                st->confirmed = false;
                st->closed    = true;
            }
            ::DestroyWindow(hwnd);
            return 0;
        case WM_DESTROY:
            if (st) st->closed = true;
            ::PostMessageW(nullptr, WM_NULL, 0, 0);
            return 0;
    }
    return ::DefWindowProcW(hwnd, msg, wParam, lParam);
}

const char* RPA_CALL DelayUi_GetTargetModuleId(void) {
    return "core.delay";
}

RpaStatus RPA_CALL DelayUi_OpenConfigDialog(
    void*                   parent_hwnd,
    const char*             current_config_utf8,
    size_t                  current_config_len,
    const RpaUiTestContext* test_ctx,
    RpaUiResultCallback     on_result,
    void*                   user_data
) {
    try {
        DelayDialogState state{};
        state.test_ctx  = test_ctx;
        state.on_result = on_result;
        state.user_data = user_data;

        if (current_config_utf8 && current_config_len > 0) {
            rpa::JsonValue cfg;
            rpa::JsonError jerr;
            if (rpa::ParseJson(std::string_view(current_config_utf8, current_config_len), cfg, jerr) && cfg.IsObject()) {
                if (const auto* dv = cfg.Find("default_duration_ms"); dv && dv->IsInt64()) {
                    state.duration_ms = dv->AsInt64();
                }
            }
        }

        const wchar_t* cls_name = L"RpaCoreDelayUiDialog";
        WNDCLASSEXW wc{};
        if (!::GetClassInfoExW(g_hInst, cls_name, &wc)) {
            wc.cbSize        = sizeof(WNDCLASSEXW);
            wc.lpfnWndProc   = &DelayDlgProc;
            wc.hInstance     = g_hInst;
            wc.hCursor       = ::LoadCursorW(nullptr, IDC_ARROW);
            wc.hbrBackground = reinterpret_cast<HBRUSH>(COLOR_BTNFACE + 1);
            wc.lpszClassName = cls_name;
            if (!::RegisterClassExW(&wc)) {
                return RPA_ERR_INTERNAL;
            }
        }

        HWND parent = static_cast<HWND>(parent_hwnd);
        if (parent && !::IsWindow(parent)) parent = nullptr;

        HWND hwnd = ::CreateWindowExW(
            WS_EX_DLGMODALFRAME,
            cls_name,
            L"設定 - 延遲等待 (core.delay)",
            WS_POPUP | WS_CAPTION | WS_SYSMENU | WS_VISIBLE,
            CW_USEDEFAULT, CW_USEDEFAULT, 370, 208,
            parent,
            nullptr,
            g_hInst,
            &state
        );
        if (!hwnd) {
            return RPA_ERR_INTERNAL;
        }

        BOOL prev_enabled = FALSE;
        if (parent) {
            prev_enabled = ::IsWindowEnabled(parent);
            ::EnableWindow(parent, FALSE);
        }

        MSG msg{};
        while (!state.closed && ::GetMessageW(&msg, nullptr, 0, 0) > 0) {
            if (!::IsDialogMessageW(hwnd, &msg)) {
                ::TranslateMessage(&msg);
                ::DispatchMessageW(&msg);
            }
        }

        if (parent) {
            ::EnableWindow(parent, prev_enabled ? TRUE : TRUE);
            ::SetForegroundWindow(parent);
        }

        if (on_result) {
            if (state.confirmed) {
                rpa::JsonValue out_cfg = rpa::JsonValue::MakeObject();
                out_cfg.Set("default_duration_ms", state.duration_ms);
                std::string json_out = rpa::SerializeJson(out_cfg, false);
                on_result(user_data, RPA_UI_CONFIRMED, json_out.data(), json_out.size());
            } else {
                on_result(user_data, RPA_UI_CANCELLED, nullptr, 0);
            }
        }
        return RPA_OK;
    } catch (...) {
        return RPA_ERR_INTERNAL;
    }
}

} /* namespace */

BOOL APIENTRY DllMain(HMODULE hModule, DWORD reason, LPVOID /*reserved*/) {
    if (reason == DLL_PROCESS_ATTACH) {
        g_hInst = hModule;
        ::DisableThreadLibraryCalls(hModule);
    }
    return TRUE;
}

extern "C" RPA_EXPORT RpaStatus RPA_CALL RpaModuleUi_QueryInterface(
    uint32_t           requested_abi_version,
    RpaModuleUiVTable* out_vtable
) {
    try {
        if (!out_vtable) return RPA_ERR_INVALID_ARG;
        if (RPA_VERSION_MAJOR(requested_abi_version) != RPA_ABI_VERSION_MAJOR) {
            return RPA_ERR_ABI_MISMATCH;
        }

        const uint32_t caller_size = out_vtable->struct_size;
        if (!RPA_STRUCT_CAN_WRITE(caller_size, RpaModuleUiVTable, get_target_module_id)) {
            return RPA_ERR_BUFFER_TOO_SMALL;
        }

        if (RPA_STRUCT_CAN_WRITE(caller_size, RpaModuleUiVTable, abi_version))          out_vtable->abi_version          = RPA_ABI_VERSION_CURRENT;
        if (RPA_STRUCT_CAN_WRITE(caller_size, RpaModuleUiVTable, get_target_module_id)) out_vtable->get_target_module_id = &DelayUi_GetTargetModuleId;
        if (RPA_STRUCT_CAN_WRITE(caller_size, RpaModuleUiVTable, open_config_dialog))   out_vtable->open_config_dialog   = &DelayUi_OpenConfigDialog;
        return RPA_OK;
    } catch (...) {
        return RPA_ERR_INTERNAL;
    }
}
