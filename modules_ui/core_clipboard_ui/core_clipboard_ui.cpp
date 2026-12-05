/*
 * core_clipboard_ui.cpp — core.clipboard 功能模塊專屬 UI DLL (core.clipboard.ui.dll)
 */

#include "rpa_module_ui_api.h"
#include "rpa_module_api.h"
#include "rpa_json.h"
#include "rpa_os_utils.h"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

#include <string>

namespace {

HINSTANCE g_hInst = nullptr;

enum {
    IDC_COMBO_MODE    = 7001,
    IDC_BTN_TEST_GET  = 7002,
    IDC_STATIC_RESULT = 7003
};

struct ClipDialogState {
    std::string             mode = "get";
    const RpaUiTestContext* test_ctx = nullptr;
    HWND                    hwnd = nullptr;
    HWND                    cmb_mode = nullptr;
    HWND                    lbl_result = nullptr;
    HFONT                   font = nullptr;
    bool                    closed = false;
    bool                    confirmed = false;
};

void SetTextUtf8(HWND ctrl, const std::string& utf8) {
    std::wstring w = rpa::Utf8ToWide(utf8);
    ::SetWindowTextW(ctrl, w.c_str());
}

void RunClipboardGetPreview(ClipDialogState* st) {
    if (!st->test_ctx || !st->test_ctx->module_dll_path || st->test_ctx->module_dll_path[0] == '\0') {
        SetTextUtf8(st->lbl_result, "未提供功能模塊 DLL 路徑");
        return;
    }
    rpa::SafeLibrary lib;
    std::string err;
    if (!lib.Load(st->test_ctx->module_dll_path, &err)) {
        SetTextUtf8(st->lbl_result, "載入失敗: " + err);
        return;
    }
    auto qfn = lib.GetSymbol<PFN_RpaModule_QueryInterface>(RPA_MODULE_QUERY_INTERFACE_SYMBOL);
    RpaModuleVTable vt{};
    vt.struct_size = sizeof(RpaModuleVTable);
    if (!qfn || qfn(RPA_ABI_VERSION_CURRENT, &vt) != RPA_OK) return;

    RpaHostContext host{ sizeof(RpaHostContext), RPA_ABI_VERSION_CURRENT, nullptr, nullptr };
    RpaModuleHandle mod = nullptr;
    if (vt.module_init(&host, &mod) != RPA_OK) return;
    RpaInstanceHandle inst = nullptr;
    if (vt.instance_create(mod, &inst) != RPA_OK) { vt.module_shutdown(mod); return; }

    const char* cfg = "{\"mode\":\"get\"}";
    vt.instance_configure(inst, cfg, std::strlen(cfg));

    RpaPortValueList out{ sizeof(RpaPortValueList), nullptr, 0, nullptr };
    RpaExecResult res{ sizeof(RpaExecResult), nullptr, { sizeof(RpaErrorInfo), 0, {}, {} } };
    if (vt.instance_execute(inst, nullptr, nullptr, &out, &res) == RPA_OK && out.count > 0) {
        std::string txt(out.items[0].value.data.as_string.data ? out.items[0].value.data.as_string.data : "",
                        out.items[0].value.data.as_string.length);
        if (txt.size() > 80) txt = txt.substr(0, 80) + "...";
        SetTextUtf8(st->lbl_result, "目前剪貼簿: " + txt);
    } else {
        SetTextUtf8(st->lbl_result, std::string("讀取失敗: ") + res.error_info.message);
    }

    if (vt.release_outputs && (out.items || out.internal_ctx)) vt.release_outputs(inst, &out);
    vt.instance_destroy(inst);
    vt.module_shutdown(mod);
}

LRESULT CALLBACK ClipDlgProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    auto* st = reinterpret_cast<ClipDialogState*>(::GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    switch (msg) {
        case WM_CREATE: {
            auto* cs = reinterpret_cast<CREATESTRUCTW*>(lParam);
            st = static_cast<ClipDialogState*>(cs->lpCreateParams);
            ::SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(st));
            st->hwnd = hwnd;
            st->font = static_cast<HFONT>(::GetStockObject(DEFAULT_GUI_FONT));

            HWND l1 = ::CreateWindowExW(0, L"STATIC", L"操作模式:", WS_CHILD | WS_VISIBLE, 16, 18, 80, 20, hwnd, nullptr, g_hInst, nullptr);
            st->cmb_mode = ::CreateWindowExW(0, L"COMBOBOX", L"", WS_CHILD | WS_VISIBLE | WS_TABSTOP | CBS_DROPDOWNLIST,
                105, 14, 225, 90, hwnd, reinterpret_cast<HMENU>(static_cast<UINT_PTR>(IDC_COMBO_MODE)), g_hInst, nullptr);
            HWND btn_test = ::CreateWindowExW(0, L"BUTTON", L"讀取剪貼簿預覽", WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_PUSHBUTTON,
                16, 52, 125, 28, hwnd, reinterpret_cast<HMENU>(static_cast<UINT_PTR>(IDC_BTN_TEST_GET)), g_hInst, nullptr);
            st->lbl_result = ::CreateWindowExW(0, L"STATIC", L"就緒", WS_CHILD | WS_VISIBLE,
                150, 56, 190, 44, hwnd, reinterpret_cast<HMENU>(static_cast<UINT_PTR>(IDC_STATIC_RESULT)), g_hInst, nullptr);

            HWND btn_ok = ::CreateWindowExW(0, L"BUTTON", L"確定", WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_DEFPUSHBUTTON,
                166, 112, 82, 28, hwnd, reinterpret_cast<HMENU>(static_cast<UINT_PTR>(IDOK)), g_hInst, nullptr);
            HWND btn_cancel = ::CreateWindowExW(0, L"BUTTON", L"取消", WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_PUSHBUTTON,
                258, 112, 82, 28, hwnd, reinterpret_cast<HMENU>(static_cast<UINT_PTR>(IDCANCEL)), g_hInst, nullptr);

            HWND ctrls[] = { l1, st->cmb_mode, btn_test, st->lbl_result, btn_ok, btn_cancel };
            for (HWND c : ctrls) if (c) ::SendMessageW(c, WM_SETFONT, reinterpret_cast<WPARAM>(st->font), TRUE);

            ::SendMessageW(st->cmb_mode, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(L"get (讀取剪貼簿)"));
            ::SendMessageW(st->cmb_mode, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(L"set (寫入剪貼簿)"));
            ::SendMessageW(st->cmb_mode, CB_SETCURSEL, (st->mode == "set") ? 1 : 0, 0);
            return 0;
        }
        case WM_COMMAND: {
            if (!st) break;
            WORD id = LOWORD(wParam);
            if (id == IDC_BTN_TEST_GET) {
                RunClipboardGetPreview(st);
                return 0;
            }
            if (id == IDOK) {
                LRESULT sel = ::SendMessageW(st->cmb_mode, CB_GETCURSEL, 0, 0);
                st->mode = (sel == 1) ? "set" : "get";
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
            if (st) { st->confirmed = false; st->closed = true; }
            ::DestroyWindow(hwnd);
            return 0;
        case WM_DESTROY:
            if (st) st->closed = true;
            ::PostMessageW(nullptr, WM_NULL, 0, 0);
            return 0;
    }
    return ::DefWindowProcW(hwnd, msg, wParam, lParam);
}

const char* RPA_CALL ClipUi_GetTargetModuleId(void) {
    return "core.clipboard";
}

RpaStatus RPA_CALL ClipUi_OpenConfigDialog(
    void*                   parent_hwnd,
    const char*             current_config_utf8,
    size_t                  current_config_len,
    const RpaUiTestContext* test_ctx,
    RpaUiResultCallback     on_result,
    void*                   user_data
) {
    try {
        ClipDialogState state{};
        state.test_ctx = test_ctx;
        if (current_config_utf8 && current_config_len > 0) {
            rpa::JsonValue cfg;
            rpa::JsonError jerr;
            if (rpa::ParseJson(std::string_view(current_config_utf8, current_config_len), cfg, jerr) && cfg.IsObject()) {
                if (const auto* v = cfg.Find("mode"); v && v->IsString()) state.mode = v->AsString();
            }
        }

        const wchar_t* cls_name = L"RpaCoreClipboardUiDialog";
        WNDCLASSEXW wc{};
        if (!::GetClassInfoExW(g_hInst, cls_name, &wc)) {
            wc.cbSize        = sizeof(WNDCLASSEXW);
            wc.lpfnWndProc   = &ClipDlgProc;
            wc.hInstance     = g_hInst;
            wc.hCursor       = ::LoadCursorW(nullptr, IDC_ARROW);
            wc.hbrBackground = reinterpret_cast<HBRUSH>(COLOR_BTNFACE + 1);
            wc.lpszClassName = cls_name;
            if (!::RegisterClassExW(&wc)) return RPA_ERR_INTERNAL;
        }

        HWND parent = static_cast<HWND>(parent_hwnd);
        if (parent && !::IsWindow(parent)) parent = nullptr;

        HWND hwnd = ::CreateWindowExW(
            WS_EX_DLGMODALFRAME, cls_name, L"設定 - 系統剪貼簿 (core.clipboard)",
            WS_POPUP | WS_CAPTION | WS_SYSMENU | WS_VISIBLE,
            CW_USEDEFAULT, CW_USEDEFAULT, 370, 190,
            parent, nullptr, g_hInst, &state
        );
        if (!hwnd) return RPA_ERR_INTERNAL;

        if (parent) ::EnableWindow(parent, FALSE);
        MSG msg{};
        while (!state.closed && ::GetMessageW(&msg, nullptr, 0, 0) > 0) {
            if (!::IsDialogMessageW(hwnd, &msg)) {
                ::TranslateMessage(&msg);
                ::DispatchMessageW(&msg);
            }
        }
        if (parent) {
            ::EnableWindow(parent, TRUE);
            ::SetForegroundWindow(parent);
        }

        if (on_result) {
            if (state.confirmed) {
                rpa::JsonValue out_cfg = rpa::JsonValue::MakeObject();
                out_cfg.Set("mode", state.mode);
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
        if (RPA_VERSION_MAJOR(requested_abi_version) != RPA_ABI_VERSION_MAJOR) return RPA_ERR_ABI_MISMATCH;
        const uint32_t caller_size = out_vtable->struct_size;
        if (!RPA_STRUCT_CAN_WRITE(caller_size, RpaModuleUiVTable, get_target_module_id)) return RPA_ERR_BUFFER_TOO_SMALL;

        if (RPA_STRUCT_CAN_WRITE(caller_size, RpaModuleUiVTable, abi_version))          out_vtable->abi_version          = RPA_ABI_VERSION_CURRENT;
        if (RPA_STRUCT_CAN_WRITE(caller_size, RpaModuleUiVTable, get_target_module_id)) out_vtable->get_target_module_id = &ClipUi_GetTargetModuleId;
        if (RPA_STRUCT_CAN_WRITE(caller_size, RpaModuleUiVTable, open_config_dialog))   out_vtable->open_config_dialog   = &ClipUi_OpenConfigDialog;
        return RPA_OK;
    } catch (...) {
        return RPA_ERR_INTERNAL;
    }
}
