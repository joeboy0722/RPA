/*
 * core_mouse_ui.cpp — core.mouse.action 功能模塊專屬 UI DLL (core.mouse.ui.dll)
 *
 * 規範依據：docs/ARCHITECTURE.md (v1.1) 第 7 節
 * 1. 純 Win32 原生獨立模態視窗，支援任意宿主程式呼叫。
 * 2. 提供動作類型、按鍵、X/Y 座標設定，以及呼叫 core.mouse.dll 讀取游標座標與單點測試。
 */

#include "rpa_module_ui_api.h"
#include "rpa_module_api.h"
#include "rpa_ui_pickers.h"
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
    IDC_COMBO_ACTION = 2001,
    IDC_COMBO_BUTTON = 2002,
    IDC_EDIT_X       = 2003,
    IDC_EDIT_Y       = 2004,
    IDC_BTN_PICK_POS = 2005,
    IDC_BTN_TEST     = 2006,
    IDC_STATIC_RESULT = 2007,
    IDC_BTN_SCREEN_PICK = 2008
};

const char* kActions[] = { "click", "double_click", "move", "down", "up", "get_pos" };
const char* kButtons[] = { "left", "right", "middle" };

struct MouseDialogState {
    std::string             action      = "click";
    std::string             button      = "left";
    int64_t                 x           = 0;
    int64_t                 y           = 0;
    const RpaUiTestContext* test_ctx    = nullptr;
    RpaUiResultCallback     on_result   = nullptr;
    void*                   user_data   = nullptr;

    HWND                    hwnd        = nullptr;
    HWND                    cmb_action  = nullptr;
    HWND                    cmb_button  = nullptr;
    HWND                    edit_x      = nullptr;
    HWND                    edit_y      = nullptr;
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

std::string GetComboSelectedText(HWND cmb, const char* const* list, int count, const std::string& fallback) {
    LRESULT idx = ::SendMessageW(cmb, CB_GETCURSEL, 0, 0);
    if (idx >= 0 && idx < count) {
        return list[idx];
    }
    return fallback;
}

void ExecuteMouseModule(MouseDialogState* st, const std::string& cfg_json, bool update_xy_from_result) {
    if (!st->test_ctx || !st->test_ctx->module_dll_path || st->test_ctx->module_dll_path[0] == '\0') {
        SetControlTextUtf8(st->lbl_result, "未提供功能模塊 DLL 路徑");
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

    vt.instance_configure(inst, cfg_json.data(), cfg_json.size());
    RpaErrorInfo val_err{};
    val_err.struct_size = sizeof(RpaErrorInfo);
    if (vt.instance_validate(inst, &val_err) != RPA_OK) {
        SetControlTextUtf8(st->lbl_result, std::string("驗證失敗: ") + val_err.message);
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
    if (est == RPA_OK && outputs.count > 0 && outputs.items && outputs.items[0].value.type_id == RPA_TYPE_POINT) {
        RpaPoint pt = outputs.items[0].value.data.as_point;
        if (update_xy_from_result) {
            SetControlTextUtf8(st->edit_x, std::to_string(pt.x));
            SetControlTextUtf8(st->edit_y, std::to_string(pt.y));
        }
        char msg[128];
        std::snprintf(msg, sizeof(msg), "執行成功，目前座標: (%d, %d)", pt.x, pt.y);
        SetControlTextUtf8(st->lbl_result, msg);
    } else if (est == RPA_OK) {
        SetControlTextUtf8(st->lbl_result, "執行成功");
    } else {
        SetControlTextUtf8(st->lbl_result, std::string("執行失敗: ") + exec_res.error_info.message);
    }

    if (vt.release_outputs && (outputs.items || outputs.internal_ctx)) {
        vt.release_outputs(inst, &outputs);
    }
    vt.instance_destroy(inst);
    vt.module_shutdown(mod);
}

LRESULT CALLBACK MouseDlgProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    auto* st = reinterpret_cast<MouseDialogState*>(::GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    switch (msg) {
        case WM_CREATE: {
            auto* cs = reinterpret_cast<CREATESTRUCTW*>(lParam);
            st = static_cast<MouseDialogState*>(cs->lpCreateParams);
            ::SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(st));
            st->hwnd = hwnd;
            st->font = static_cast<HFONT>(::GetStockObject(DEFAULT_GUI_FONT));

            HWND l1 = ::CreateWindowExW(0, L"STATIC", L"動作類型:", WS_CHILD | WS_VISIBLE, 16, 18, 80, 20, hwnd, nullptr, g_hInst, nullptr);
            st->cmb_action = ::CreateWindowExW(0, L"COMBOBOX", L"",
                WS_CHILD | WS_VISIBLE | WS_TABSTOP | CBS_DROPDOWNLIST, 105, 14, 220, 150,
                hwnd, reinterpret_cast<HMENU>(static_cast<UINT_PTR>(IDC_COMBO_ACTION)), g_hInst, nullptr);

            HWND l2 = ::CreateWindowExW(0, L"STATIC", L"滑鼠按鍵:", WS_CHILD | WS_VISIBLE, 16, 50, 80, 20, hwnd, nullptr, g_hInst, nullptr);
            st->cmb_button = ::CreateWindowExW(0, L"COMBOBOX", L"",
                WS_CHILD | WS_VISIBLE | WS_TABSTOP | CBS_DROPDOWNLIST, 105, 46, 220, 120,
                hwnd, reinterpret_cast<HMENU>(static_cast<UINT_PTR>(IDC_COMBO_BUTTON)), g_hInst, nullptr);

            HWND l3 = ::CreateWindowExW(0, L"STATIC", L"X / Y 座標:", WS_CHILD | WS_VISIBLE, 16, 84, 80, 20, hwnd, nullptr, g_hInst, nullptr);
            st->edit_x = ::CreateWindowExW(WS_EX_CLIENTEDGE, L"EDIT", L"",
                WS_CHILD | WS_VISIBLE | WS_TABSTOP | ES_AUTOHSCROLL, 105, 80, 95, 24,
                hwnd, reinterpret_cast<HMENU>(static_cast<UINT_PTR>(IDC_EDIT_X)), g_hInst, nullptr);
            st->edit_y = ::CreateWindowExW(WS_EX_CLIENTEDGE, L"EDIT", L"",
                WS_CHILD | WS_VISIBLE | WS_TABSTOP | ES_AUTOHSCROLL, 210, 80, 95, 24,
                hwnd, reinterpret_cast<HMENU>(static_cast<UINT_PTR>(IDC_EDIT_Y)), g_hInst, nullptr);

            HWND btn_pick = ::CreateWindowExW(0, L"BUTTON", L"讀取目前座標",
                WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_PUSHBUTTON, 16, 118, 105, 28,
                hwnd, reinterpret_cast<HMENU>(static_cast<UINT_PTR>(IDC_BTN_PICK_POS)), g_hInst, nullptr);
            HWND btn_scr = ::CreateWindowExW(0, L"BUTTON", L"螢幕取點...",
                WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_PUSHBUTTON, 128, 118, 105, 28,
                hwnd, reinterpret_cast<HMENU>(static_cast<UINT_PTR>(IDC_BTN_SCREEN_PICK)), g_hInst, nullptr);
            HWND btn_test = ::CreateWindowExW(0, L"BUTTON", L"測試執行",
                WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_PUSHBUTTON, 240, 118, 95, 28,
                hwnd, reinterpret_cast<HMENU>(static_cast<UINT_PTR>(IDC_BTN_TEST)), g_hInst, nullptr);

            st->lbl_result = ::CreateWindowExW(0, L"STATIC", L"就緒",
                WS_CHILD | WS_VISIBLE, 16, 156, 320, 24,
                hwnd, reinterpret_cast<HMENU>(static_cast<UINT_PTR>(IDC_STATIC_RESULT)), g_hInst, nullptr);

            HWND btn_ok = ::CreateWindowExW(0, L"BUTTON", L"確定",
                WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_DEFPUSHBUTTON, 166, 190, 82, 28,
                hwnd, reinterpret_cast<HMENU>(static_cast<UINT_PTR>(IDOK)), g_hInst, nullptr);
            HWND btn_cancel = ::CreateWindowExW(0, L"BUTTON", L"取消",
                WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_PUSHBUTTON, 258, 190, 82, 28,
                hwnd, reinterpret_cast<HMENU>(static_cast<UINT_PTR>(IDCANCEL)), g_hInst, nullptr);

            HWND ctrls[] = { l1, st->cmb_action, l2, st->cmb_button, l3, st->edit_x, st->edit_y,
                             btn_pick, btn_scr, btn_test, st->lbl_result, btn_ok, btn_cancel };
            for (HWND c : ctrls) {
                if (c) ::SendMessageW(c, WM_SETFONT, reinterpret_cast<WPARAM>(st->font), TRUE);
            }

            int act_sel = 0;
            for (int i = 0; i < 6; ++i) {
                std::wstring wa = rpa::Utf8ToWide(kActions[i]);
                ::SendMessageW(st->cmb_action, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(wa.c_str()));
                if (st->action == kActions[i]) act_sel = i;
            }
            ::SendMessageW(st->cmb_action, CB_SETCURSEL, static_cast<WPARAM>(act_sel), 0);

            int btn_sel = 0;
            for (int i = 0; i < 3; ++i) {
                std::wstring wb = rpa::Utf8ToWide(kButtons[i]);
                ::SendMessageW(st->cmb_button, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(wb.c_str()));
                if (st->button == kButtons[i]) btn_sel = i;
            }
            ::SendMessageW(st->cmb_button, CB_SETCURSEL, static_cast<WPARAM>(btn_sel), 0);

            SetControlTextUtf8(st->edit_x, std::to_string(st->x));
            SetControlTextUtf8(st->edit_y, std::to_string(st->y));
            return 0;
        }
        case WM_COMMAND: {
            if (!st) break;
            WORD id = LOWORD(wParam);
            if (id == IDC_BTN_PICK_POS) {
                ExecuteMouseModule(st, "{\"action\":\"get_pos\"}", true);
                return 0;
            }
            if (id == IDC_BTN_SCREEN_PICK) {
                POINT pt{};
                if (rpa::ui::PickScreenPoint(hwnd, pt)) {
                    SetControlTextUtf8(st->edit_x, std::to_string(pt.x));
                    SetControlTextUtf8(st->edit_y, std::to_string(pt.y));
                    char msg[128];
                    std::snprintf(msg, sizeof(msg), "螢幕取點成功: (%ld, %ld)", pt.x, pt.y);
                    SetControlTextUtf8(st->lbl_result, msg);
                }
                return 0;
            }
            if (id == IDC_BTN_TEST) {
                std::string act = GetComboSelectedText(st->cmb_action, kActions, 6, "click");
                std::string btn = GetComboSelectedText(st->cmb_button, kButtons, 3, "left");
                int64_t xv = std::strtoll(GetControlTextUtf8(st->edit_x).c_str(), nullptr, 10);
                int64_t yv = std::strtoll(GetControlTextUtf8(st->edit_y).c_str(), nullptr, 10);

                rpa::JsonValue cfg = rpa::JsonValue::MakeObject();
                cfg.Set("action", act);
                cfg.Set("button", btn);
                cfg.Set("x", xv);
                cfg.Set("y", yv);
                ExecuteMouseModule(st, rpa::SerializeJson(cfg, false), false);
                return 0;
            }
            if (id == IDOK) {
                std::string sx = GetControlTextUtf8(st->edit_x);
                std::string sy = GetControlTextUtf8(st->edit_y);
                char* ex = nullptr;
                char* ey = nullptr;
                int64_t xv = std::strtoll(sx.c_str(), &ex, 10);
                int64_t yv = std::strtoll(sy.c_str(), &ey, 10);
                if (sx.empty() || *ex != '\0' || sy.empty() || *ey != '\0') {
                    SetControlTextUtf8(st->lbl_result, "X 與 Y 必須為有效整數");
                    return 0;
                }
                st->action    = GetComboSelectedText(st->cmb_action, kActions, 6, "click");
                st->button    = GetComboSelectedText(st->cmb_button, kButtons, 3, "left");
                st->x         = xv;
                st->y         = yv;
                st->confirmed = true;
                st->closed    = true;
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

const char* RPA_CALL MouseUi_GetTargetModuleId(void) {
    return "core.mouse.action";
}

RpaStatus RPA_CALL MouseUi_OpenConfigDialog(
    void*                   parent_hwnd,
    const char*             current_config_utf8,
    size_t                  current_config_len,
    const RpaUiTestContext* test_ctx,
    RpaUiResultCallback     on_result,
    void*                   user_data
) {
    try {
        MouseDialogState state{};
        state.test_ctx  = test_ctx;
        state.on_result = on_result;
        state.user_data = user_data;

        if (current_config_utf8 && current_config_len > 0) {
            rpa::JsonValue cfg;
            rpa::JsonError jerr;
            if (rpa::ParseJson(std::string_view(current_config_utf8, current_config_len), cfg, jerr) && cfg.IsObject()) {
                if (const auto* av = cfg.Find("action"); av && av->IsString()) state.action = av->AsString();
                if (const auto* bv = cfg.Find("button"); bv && bv->IsString()) state.button = bv->AsString();
                if (const auto* xv = cfg.Find("x");      xv && xv->IsInt64())  state.x      = xv->AsInt64();
                if (const auto* yv = cfg.Find("y");      yv && yv->IsInt64())  state.y      = yv->AsInt64();
            }
        }

        const wchar_t* cls_name = L"RpaCoreMouseUiDialog";
        WNDCLASSEXW wc{};
        if (!::GetClassInfoExW(g_hInst, cls_name, &wc)) {
            wc.cbSize        = sizeof(WNDCLASSEXW);
            wc.lpfnWndProc   = &MouseDlgProc;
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
            L"設定 - 滑鼠操控 (core.mouse.action)",
            WS_POPUP | WS_CAPTION | WS_SYSMENU | WS_VISIBLE,
            CW_USEDEFAULT, CW_USEDEFAULT, 370, 270,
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
                out_cfg.Set("action", state.action);
                out_cfg.Set("button", state.button);
                out_cfg.Set("x", state.x);
                out_cfg.Set("y", state.y);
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
        if (RPA_STRUCT_CAN_WRITE(caller_size, RpaModuleUiVTable, get_target_module_id)) out_vtable->get_target_module_id = &MouseUi_GetTargetModuleId;
        if (RPA_STRUCT_CAN_WRITE(caller_size, RpaModuleUiVTable, open_config_dialog))   out_vtable->open_config_dialog   = &MouseUi_OpenConfigDialog;
        return RPA_OK;
    } catch (...) {
        return RPA_ERR_INTERNAL;
    }
}
