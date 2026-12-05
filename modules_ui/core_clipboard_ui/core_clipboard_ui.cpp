/*
 * core_clipboard_ui.cpp — core.clipboard 功能模塊專屬 UI DLL (core.clipboard.ui.dll)
 */

#include "rpa_module_ui_api.h"
#include "rpa_module_api.h"
#include "rpa_ui_kit.h"
#include "rpa_json.h"
#include "rpa_os_utils.h"
#include "rpa_theme_tokens.h"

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

struct ClipboardDialogState {
    std::string             mode = "get";
    const RpaUiTestContext* test_ctx = nullptr;
    rpa::ui::DarkDialogTheme theme;

    HWND hwnd       = nullptr;
    HWND cmb_mode   = nullptr;
    HWND lbl_result = nullptr;
    bool closed     = false;
    bool confirmed  = false;
};

LRESULT CALLBACK ClipboardDlgProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    auto* st = reinterpret_cast<ClipboardDialogState*>(::GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    switch (msg) {
        case WM_CREATE: {
            auto* cs = reinterpret_cast<CREATESTRUCTW*>(lParam);
            st = static_cast<ClipboardDialogState*>(cs->lpCreateParams);
            ::SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(st));
            st->hwnd = hwnd;
            st->theme.Init(hwnd);
            auto S = [&](int d) { return st->theme.S(d); };

            ::CreateWindowExW(0, L"STATIC", L"操作模式:", WS_CHILD | WS_VISIBLE | SS_CENTERIMAGE,
                S(28), S(90), S(80), S(24), hwnd, nullptr, g_hInst, nullptr);
            st->cmb_mode = ::CreateWindowExW(0, L"COMBOBOX", L"",
                WS_CHILD | WS_VISIBLE | WS_TABSTOP | CBS_DROPDOWNLIST,
                S(112), S(90), S(276), S(110), hwnd, reinterpret_cast<HMENU>(static_cast<UINT_PTR>(IDC_COMBO_MODE)), g_hInst, nullptr);

            st->lbl_result = ::CreateWindowExW(0, L"STATIC", L"就緒 · 寫入模式文字由輸入端口傳入",
                WS_CHILD | WS_VISIBLE,
                S(28), S(128), S(360), S(42), hwnd, reinterpret_cast<HMENU>(static_cast<UINT_PTR>(IDC_STATIC_RESULT)), g_hInst, nullptr);

            ::CreateWindowExW(0, L"BUTTON", L"▶ 讀取預覽 (F5)",
                WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_OWNERDRAW,
                S(16), S(198), S(124), S(28), hwnd, reinterpret_cast<HMENU>(static_cast<UINT_PTR>(IDC_BTN_TEST_GET)), g_hInst, nullptr);
            ::CreateWindowExW(0, L"BUTTON", L"取消",
                WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_OWNERDRAW,
                S(276), S(198), S(60), S(28), hwnd, reinterpret_cast<HMENU>(static_cast<UINT_PTR>(IDCANCEL)), g_hInst, nullptr);
            ::CreateWindowExW(0, L"BUTTON", L"確定",
                WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_OWNERDRAW,
                S(342), S(198), S(62), S(28), hwnd, reinterpret_cast<HMENU>(static_cast<UINT_PTR>(IDOK)), g_hInst, nullptr);

            st->theme.ApplyFontToChildren(hwnd);
            ::SendMessageW(st->cmb_mode, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(L"讀取剪貼簿文字 (get)"));
            ::SendMessageW(st->cmb_mode, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(L"寫入文字至剪貼簿 (set)"));
            ::SendMessageW(st->cmb_mode, CB_SETCURSEL, (st->mode == "set") ? 1 : 0, 0);
            return 0;
        }
        case WM_ERASEBKGND:
            return 1;
        case WM_PAINT: {
            PAINTSTRUCT ps{};
            HDC hdc = ::BeginPaint(hwnd, &ps);
            if (st) {
                RECT rc{};
                ::GetClientRect(hwnd, &rc);
                st->theme.FillDialogBackground(hdc, rc);
                st->theme.DrawHeader(hdc, rc.right, L"系統剪貼簿", L"core.clipboard · 讀取或寫入系統 UTF-8 剪貼簿");
                RECT c1{ st->theme.S(16), st->theme.S(64), rc.right - st->theme.S(16), st->theme.S(178) };
                st->theme.DrawCard(hdc, c1, L"模式與預覽");
                st->theme.DrawFooter(hdc, rc.right, rc.bottom, 48);
            }
            ::EndPaint(hwnd, &ps);
            return 0;
        }
        case WM_CTLCOLORSTATIC:
        case WM_CTLCOLOREDIT:
        case WM_CTLCOLORLISTBOX:
        case WM_CTLCOLORBTN:
        case WM_CTLCOLORDLG:
            if (st) return st->theme.HandleCtlColor(msg, reinterpret_cast<HDC>(wParam));
            break;
        case WM_DRAWITEM:
            if (st) {
                auto* dis = reinterpret_cast<const DRAWITEMSTRUCT*>(lParam);
                if (dis && dis->CtlType == ODT_BUTTON) {
                    auto var = (dis->CtlID == IDOK) ? rpa::ui::ButtonVariant::Primary : rpa::ui::ButtonVariant::Secondary;
                    st->theme.DrawButton(dis, var);
                    return TRUE;
                }
            }
            break;
        case WM_COMMAND: {
            if (!st) break;
            WORD id = LOWORD(wParam);
            if (id == IDC_BTN_TEST_GET) {
                std::string err;
                std::string preview;
                size_t total_len = 0;
                if (rpa::ui::QuickExecuteModule(st->test_ctx, "{\"mode\":\"get\"}", nullptr, err,
                    [&](const RpaPortValueList& outs, const RpaExecResult&) {
                        if (outs.count > 0 && outs.items && outs.items[0].value.type_id == RPA_TYPE_STRING) {
                            auto sv = outs.items[0].value.data.as_string;
                            total_len = sv.length;
                            if (sv.data && sv.length > 0) {
                                preview.assign(sv.data, sv.length > 64 ? 64 : sv.length);
                            }
                        }
                    })) {
                    if (preview.empty()) rpa::ui::SetCtrlTextUtf8(st->lbl_result, "剪貼簿目前為空");
                    else rpa::ui::SetCtrlTextUtf8(st->lbl_result, "內容 (" + std::to_string(total_len) + " bytes): " + preview);
                } else {
                    rpa::ui::SetCtrlTextUtf8(st->lbl_result, "讀取失敗: " + err);
                }
                return 0;
            }
            if (id == IDOK) {
                LRESULT sel = ::SendMessageW(st->cmb_mode, CB_GETCURSEL, 0, 0);
                st->mode      = (sel == 1) ? "set" : "get";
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

const char* RPA_CALL ClipboardUi_GetTargetModuleId(void) {
    return "core.clipboard";
}

RpaStatus RPA_CALL ClipboardUi_OpenConfigDialog(
    void*                   parent_hwnd,
    const char*             current_config_utf8,
    size_t                  current_config_len,
    const RpaUiTestContext* test_ctx,
    RpaUiResultCallback     on_result,
    void*                   user_data
) {
    try {
        ClipboardDialogState state{};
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
            wc.lpfnWndProc   = &ClipboardDlgProc;
            wc.hInstance     = g_hInst;
            wc.hCursor       = ::LoadCursorW(nullptr, IDC_ARROW);
            wc.lpszClassName = cls_name;
            if (!::RegisterClassExW(&wc)) return RPA_ERR_INTERNAL;
        }

        HWND parent = static_cast<HWND>(parent_hwnd);
        if (parent && !::IsWindow(parent)) parent = nullptr;

        UINT dpi = rpa::theme::GetWindowDpi(parent);
        int win_w = rpa::theme::ScaleDip(432, dpi);
        int win_h = rpa::theme::ScaleDip(278, dpi);

        HWND hwnd = ::CreateWindowExW(
            WS_EX_DLGMODALFRAME, cls_name, L"設定 - 系統剪貼簿 (core.clipboard)",
            WS_POPUP | WS_CAPTION | WS_SYSMENU | WS_VISIBLE,
            CW_USEDEFAULT, CW_USEDEFAULT, win_w, win_h,
            parent, nullptr, g_hInst, &state
        );
        if (!hwnd) return RPA_ERR_INTERNAL;

        rpa::ui::RunModalMessageLoop(hwnd, parent, state.closed, IDC_BTN_TEST_GET);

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
        if (RPA_STRUCT_CAN_WRITE(caller_size, RpaModuleUiVTable, get_target_module_id)) out_vtable->get_target_module_id = &ClipboardUi_GetTargetModuleId;
        if (RPA_STRUCT_CAN_WRITE(caller_size, RpaModuleUiVTable, open_config_dialog))   out_vtable->open_config_dialog   = &ClipboardUi_OpenConfigDialog;
        return RPA_OK;
    } catch (...) {
        return RPA_ERR_INTERNAL;
    }
}
