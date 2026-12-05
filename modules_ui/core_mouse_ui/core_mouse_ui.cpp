/*
 * core_mouse_ui.cpp — core.mouse.action 功能模塊專屬 UI DLL (core.mouse.ui.dll)
 *
 * 規範依據：docs/ARCHITECTURE.md (v1.1) 第 7 節、docs/UI_UX_REFACTOR_PLAN.md 第 7.2 節
 */

#include "rpa_module_ui_api.h"
#include "rpa_module_api.h"
#include "rpa_ui_kit.h"
#include "rpa_ui_pickers.h"
#include "rpa_json.h"
#include "rpa_os_utils.h"
#include "rpa_theme_tokens.h"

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
    IDC_COMBO_ACTION    = 2001,
    IDC_COMBO_BUTTON    = 2002,
    IDC_EDIT_X          = 2003,
    IDC_EDIT_Y          = 2004,
    IDC_BTN_PICK_POS    = 2005,
    IDC_BTN_TEST        = 2006,
    IDC_STATIC_RESULT   = 2007,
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
    rpa::ui::DarkDialogTheme theme;

    HWND hwnd       = nullptr;
    HWND cmb_action = nullptr;
    HWND cmb_button = nullptr;
    HWND edit_x     = nullptr;
    HWND edit_y     = nullptr;
    HWND lbl_result = nullptr;
    bool closed     = false;
    bool confirmed  = false;
};

int FindIndex(const char* const* arr, size_t count, const std::string& val) {
    for (size_t i = 0; i < count; ++i) {
        if (val == arr[i]) return static_cast<int>(i);
    }
    return 0;
}

void UpdateButtonEnableState(MouseDialogState* st) {
    LRESULT idx = ::SendMessageW(st->cmb_action, CB_GETCURSEL, 0, 0);
    bool need_btn = (idx != 2 && idx != 5); /* move / get_pos 不需按鍵 */
    ::EnableWindow(st->cmb_button, need_btn ? TRUE : FALSE);
}

rpa::ui::ButtonVariant VariantForId(WORD id) {
    if (id == IDOK)              return rpa::ui::ButtonVariant::Primary;
    if (id == IDC_BTN_SCREEN_PICK) return rpa::ui::ButtonVariant::Primary;
    return rpa::ui::ButtonVariant::Secondary;
}

LRESULT CALLBACK MouseDlgProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    auto* st = reinterpret_cast<MouseDialogState*>(::GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    switch (msg) {
        case WM_CREATE: {
            auto* cs = reinterpret_cast<CREATESTRUCTW*>(lParam);
            st = static_cast<MouseDialogState*>(cs->lpCreateParams);
            ::SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(st));
            st->hwnd = hwnd;
            st->theme.Init(hwnd);
            auto S = [&](int d) { return st->theme.S(d); };

            /* Card 1: 滑鼠動作 */
            ::CreateWindowExW(0, L"STATIC", L"動作類型:", WS_CHILD | WS_VISIBLE | SS_CENTERIMAGE,
                S(28), S(92), S(68), S(24), hwnd, nullptr, g_hInst, nullptr);
            st->cmb_action = ::CreateWindowExW(0, L"COMBOBOX", L"",
                WS_CHILD | WS_VISIBLE | WS_TABSTOP | CBS_DROPDOWNLIST,
                S(98), S(92), S(146), S(160), hwnd, reinterpret_cast<HMENU>(static_cast<UINT_PTR>(IDC_COMBO_ACTION)), g_hInst, nullptr);

            ::CreateWindowExW(0, L"STATIC", L"按鍵:", WS_CHILD | WS_VISIBLE | SS_CENTERIMAGE,
                S(258), S(92), S(44), S(24), hwnd, nullptr, g_hInst, nullptr);
            st->cmb_button = ::CreateWindowExW(0, L"COMBOBOX", L"",
                WS_CHILD | WS_VISIBLE | WS_TABSTOP | CBS_DROPDOWNLIST,
                S(304), S(92), S(112), S(120), hwnd, reinterpret_cast<HMENU>(static_cast<UINT_PTR>(IDC_COMBO_BUTTON)), g_hInst, nullptr);

            /* Card 2: 座標設定與螢幕取點 */
            ::CreateWindowExW(0, L"STATIC", L"X:", WS_CHILD | WS_VISIBLE | SS_CENTERIMAGE,
                S(28), S(162), S(22), S(24), hwnd, nullptr, g_hInst, nullptr);
            st->edit_x = ::CreateWindowExW(0, L"EDIT", L"",
                WS_CHILD | WS_VISIBLE | WS_TABSTOP | WS_BORDER | ES_AUTOHSCROLL,
                S(52), S(162), S(80), S(24), hwnd, reinterpret_cast<HMENU>(static_cast<UINT_PTR>(IDC_EDIT_X)), g_hInst, nullptr);

            ::CreateWindowExW(0, L"STATIC", L"Y:", WS_CHILD | WS_VISIBLE | SS_CENTERIMAGE,
                S(142), S(162), S(22), S(24), hwnd, nullptr, g_hInst, nullptr);
            st->edit_y = ::CreateWindowExW(0, L"EDIT", L"",
                WS_CHILD | WS_VISIBLE | WS_TABSTOP | WS_BORDER | ES_AUTOHSCROLL,
                S(166), S(162), S(80), S(24), hwnd, reinterpret_cast<HMENU>(static_cast<UINT_PTR>(IDC_EDIT_Y)), g_hInst, nullptr);

            ::CreateWindowExW(0, L"BUTTON", L"◎ 螢幕取點 (放大鏡)…",
                WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_OWNERDRAW,
                S(258), S(160), S(158), S(28), hwnd, reinterpret_cast<HMENU>(static_cast<UINT_PTR>(IDC_BTN_SCREEN_PICK)), g_hInst, nullptr);

            ::CreateWindowExW(0, L"BUTTON", L"讀取目前游標座標",
                WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_OWNERDRAW,
                S(28), S(196), S(156), S(26), hwnd, reinterpret_cast<HMENU>(static_cast<UINT_PTR>(IDC_BTN_PICK_POS)), g_hInst, nullptr);

            /* 頁尾 */
            st->lbl_result = ::CreateWindowExW(0, L"STATIC", L"就緒 · 虛擬桌面座標",
                WS_CHILD | WS_VISIBLE | SS_CENTERIMAGE,
                S(16), S(260), S(196), S(26), hwnd, reinterpret_cast<HMENU>(static_cast<UINT_PTR>(IDC_STATIC_RESULT)), g_hInst, nullptr);

            ::CreateWindowExW(0, L"BUTTON", L"▶ 測試 (F5)", WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_OWNERDRAW,
                S(216), S(259), S(86), S(28), hwnd, reinterpret_cast<HMENU>(static_cast<UINT_PTR>(IDC_BTN_TEST)), g_hInst, nullptr);
            ::CreateWindowExW(0, L"BUTTON", L"取消", WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_OWNERDRAW,
                S(308), S(259), S(58), S(28), hwnd, reinterpret_cast<HMENU>(static_cast<UINT_PTR>(IDCANCEL)), g_hInst, nullptr);
            ::CreateWindowExW(0, L"BUTTON", L"確定", WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_OWNERDRAW,
                S(372), S(259), S(62), S(28), hwnd, reinterpret_cast<HMENU>(static_cast<UINT_PTR>(IDOK)), g_hInst, nullptr);

            st->theme.ApplyFontToChildren(hwnd);
            ::SendMessageW(st->edit_x, WM_SETFONT, reinterpret_cast<WPARAM>(st->theme.FontMono()), TRUE);
            ::SendMessageW(st->edit_y, WM_SETFONT, reinterpret_cast<WPARAM>(st->theme.FontMono()), TRUE);

            const wchar_t* action_labels[] = { L"點擊 (click)", L"雙擊 (double_click)", L"移動 (move)", L"按下 (down)", L"放開 (up)", L"取得座標 (get_pos)" };
            for (const wchar_t* lbl : action_labels) ::SendMessageW(st->cmb_action, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(lbl));
            const wchar_t* btn_labels[] = { L"左鍵", L"右鍵", L"中鍵" };
            for (const wchar_t* lbl : btn_labels) ::SendMessageW(st->cmb_button, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(lbl));

            ::SendMessageW(st->cmb_action, CB_SETCURSEL, FindIndex(kActions, 6, st->action), 0);
            ::SendMessageW(st->cmb_button, CB_SETCURSEL, FindIndex(kButtons, 3, st->button), 0);
            rpa::ui::SetCtrlTextUtf8(st->edit_x, std::to_string(st->x));
            rpa::ui::SetCtrlTextUtf8(st->edit_y, std::to_string(st->y));
            UpdateButtonEnableState(st);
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
                st->theme.DrawHeader(hdc, rc.right, L"滑鼠操控", L"core.mouse.action · 模擬滑鼠點擊、移動與螢幕取點");
                RECT c1{ st->theme.S(16), st->theme.S(64), rc.right - st->theme.S(16), st->theme.S(126) };
                st->theme.DrawCard(hdc, c1, L"動作與按鍵");
                RECT c2{ st->theme.S(16), st->theme.S(134), rc.right - st->theme.S(16), st->theme.S(234) };
                st->theme.DrawCard(hdc, c2, L"目標座標");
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
                    st->theme.DrawButton(dis, VariantForId(static_cast<WORD>(dis->CtlID)));
                    return TRUE;
                }
            }
            break;
        case WM_COMMAND: {
            if (!st) break;
            WORD id = LOWORD(wParam);
            if (id == IDC_COMBO_ACTION && HIWORD(wParam) == CBN_SELCHANGE) {
                UpdateButtonEnableState(st);
                return 0;
            }
            if (id == IDC_BTN_SCREEN_PICK) {
                POINT pt{};
                if (rpa::ui::PickScreenPoint(hwnd, pt)) {
                    rpa::ui::SetCtrlTextUtf8(st->edit_x, std::to_string(pt.x));
                    rpa::ui::SetCtrlTextUtf8(st->edit_y, std::to_string(pt.y));
                    char buf[64];
                    std::snprintf(buf, sizeof(buf), "已取點: (%ld, %ld)", pt.x, pt.y);
                    rpa::ui::SetCtrlTextUtf8(st->lbl_result, buf);
                }
                return 0;
            }
            if (id == IDC_BTN_PICK_POS) {
                rpa::JsonValue cfg = rpa::JsonValue::MakeObject();
                cfg.Set("action", "get_pos");
                std::string err;
                int32_t px = 0, py = 0;
                if (rpa::ui::QuickExecuteModule(st->test_ctx, rpa::SerializeJson(cfg, false), nullptr, err,
                    [&](const RpaPortValueList& outs, const RpaExecResult&) {
                        if (outs.count > 0 && outs.items) {
                            px = outs.items[0].value.data.as_point.x;
                            py = outs.items[0].value.data.as_point.y;
                        }
                    })) {
                    rpa::ui::SetCtrlTextUtf8(st->edit_x, std::to_string(px));
                    rpa::ui::SetCtrlTextUtf8(st->edit_y, std::to_string(py));
                    char buf[64];
                    std::snprintf(buf, sizeof(buf), "執行成功，已讀取游標: (%d, %d)", px, py);
                    rpa::ui::SetCtrlTextUtf8(st->lbl_result, buf);
                } else {
                    rpa::ui::SetCtrlTextUtf8(st->lbl_result, "讀取失敗: " + err);
                }
                return 0;
            }
            if (id == IDC_BTN_TEST) {
                LRESULT ai = ::SendMessageW(st->cmb_action, CB_GETCURSEL, 0, 0);
                LRESULT bi = ::SendMessageW(st->cmb_button, CB_GETCURSEL, 0, 0);
                rpa::JsonValue cfg = rpa::JsonValue::MakeObject();
                cfg.Set("action", kActions[(ai >= 0 && ai < 6) ? ai : 0]);
                cfg.Set("button", kButtons[(bi >= 0 && bi < 3) ? bi : 0]);
                cfg.Set("x", static_cast<int64_t>(std::strtoll(rpa::ui::GetCtrlTextUtf8(st->edit_x).c_str(), nullptr, 10)));
                cfg.Set("y", static_cast<int64_t>(std::strtoll(rpa::ui::GetCtrlTextUtf8(st->edit_y).c_str(), nullptr, 10)));

                std::string err;
                int32_t rx = 0, ry = 0;
                if (rpa::ui::QuickExecuteModule(st->test_ctx, rpa::SerializeJson(cfg, false), nullptr, err,
                    [&](const RpaPortValueList& outs, const RpaExecResult&) {
                        if (outs.count > 0 && outs.items) {
                            rx = outs.items[0].value.data.as_point.x;
                            ry = outs.items[0].value.data.as_point.y;
                        }
                    })) {
                    char buf[64];
                    std::snprintf(buf, sizeof(buf), "執行成功 (%d, %d)", rx, ry);
                    rpa::ui::SetCtrlTextUtf8(st->lbl_result, buf);
                } else {
                    rpa::ui::SetCtrlTextUtf8(st->lbl_result, "測試失敗: " + err);
                }
                return 0;
            }
            if (id == IDOK) {
                LRESULT ai = ::SendMessageW(st->cmb_action, CB_GETCURSEL, 0, 0);
                LRESULT bi = ::SendMessageW(st->cmb_button, CB_GETCURSEL, 0, 0);
                st->action    = kActions[(ai >= 0 && ai < 6) ? ai : 0];
                st->button    = kButtons[(bi >= 0 && bi < 3) ? bi : 0];
                st->x         = static_cast<int64_t>(std::strtoll(rpa::ui::GetCtrlTextUtf8(st->edit_x).c_str(), nullptr, 10));
                st->y         = static_cast<int64_t>(std::strtoll(rpa::ui::GetCtrlTextUtf8(st->edit_y).c_str(), nullptr, 10));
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
        state.test_ctx = test_ctx;
        if (current_config_utf8 && current_config_len > 0) {
            rpa::JsonValue cfg;
            rpa::JsonError jerr;
            if (rpa::ParseJson(std::string_view(current_config_utf8, current_config_len), cfg, jerr) && cfg.IsObject()) {
                if (const auto* v = cfg.Find("action"); v && v->IsString()) state.action = v->AsString();
                if (const auto* v = cfg.Find("button"); v && v->IsString()) state.button = v->AsString();
                if (const auto* v = cfg.Find("x");      v && v->IsInt64())  state.x      = v->AsInt64();
                if (const auto* v = cfg.Find("y");      v && v->IsInt64())  state.y      = v->AsInt64();
            }
        }

        const wchar_t* cls_name = L"RpaCoreMouseUiDialog";
        WNDCLASSEXW wc{};
        if (!::GetClassInfoExW(g_hInst, cls_name, &wc)) {
            wc.cbSize        = sizeof(WNDCLASSEXW);
            wc.lpfnWndProc   = &MouseDlgProc;
            wc.hInstance     = g_hInst;
            wc.hCursor       = ::LoadCursorW(nullptr, IDC_ARROW);
            wc.lpszClassName = cls_name;
            if (!::RegisterClassExW(&wc)) return RPA_ERR_INTERNAL;
        }

        HWND parent = static_cast<HWND>(parent_hwnd);
        if (parent && !::IsWindow(parent)) parent = nullptr;

        UINT dpi = rpa::theme::GetWindowDpi(parent);
        int win_w = rpa::theme::ScaleDip(462, dpi);
        int win_h = rpa::theme::ScaleDip(338, dpi);

        HWND hwnd = ::CreateWindowExW(
            WS_EX_DLGMODALFRAME, cls_name, L"設定 - 滑鼠操控 (core.mouse.action)",
            WS_POPUP | WS_CAPTION | WS_SYSMENU | WS_VISIBLE,
            CW_USEDEFAULT, CW_USEDEFAULT, win_w, win_h,
            parent, nullptr, g_hInst, &state
        );
        if (!hwnd) return RPA_ERR_INTERNAL;

        rpa::ui::RunModalMessageLoop(hwnd, parent, state.closed, IDC_BTN_TEST);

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
        if (RPA_VERSION_MAJOR(requested_abi_version) != RPA_ABI_VERSION_MAJOR) return RPA_ERR_ABI_MISMATCH;
        const uint32_t caller_size = out_vtable->struct_size;
        if (!RPA_STRUCT_CAN_WRITE(caller_size, RpaModuleUiVTable, get_target_module_id)) return RPA_ERR_BUFFER_TOO_SMALL;

        if (RPA_STRUCT_CAN_WRITE(caller_size, RpaModuleUiVTable, abi_version))          out_vtable->abi_version          = RPA_ABI_VERSION_CURRENT;
        if (RPA_STRUCT_CAN_WRITE(caller_size, RpaModuleUiVTable, get_target_module_id)) out_vtable->get_target_module_id = &MouseUi_GetTargetModuleId;
        if (RPA_STRUCT_CAN_WRITE(caller_size, RpaModuleUiVTable, open_config_dialog))   out_vtable->open_config_dialog   = &MouseUi_OpenConfigDialog;
        return RPA_OK;
    } catch (...) {
        return RPA_ERR_INTERNAL;
    }
}
