/*
 * core_delay_ui.cpp — core.delay 功能模塊專屬 UI DLL (core.delay.ui.dll)
 *
 * 規範依據：docs/ARCHITECTURE.md (v1.1) 第 7 節、docs/UI_UX_REFACTOR_PLAN.md 第 7.2 節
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

#include <algorithm>
#include <cstdio>
#include <cstdlib>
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
    IDC_BTN_3000MS    = 1007,
    IDC_BTN_5000MS    = 1008,
    IDC_BTN_UNIT_SEC  = 1009
};

struct DelayDialogState {
    int64_t                 duration_ms = 1000;
    const RpaUiTestContext* test_ctx    = nullptr;
    rpa::ui::DarkDialogTheme theme;

    HWND hwnd        = nullptr;
    HWND edit_dur    = nullptr;
    HWND lbl_result  = nullptr;
    HWND btn_unit    = nullptr;
    bool unit_sec    = false;
    bool closed      = false;
    bool confirmed   = false;
};

int64_t ParseDurationMs(const DelayDialogState* st) {
    std::string raw = rpa::ui::GetCtrlTextUtf8(st->edit_dur);
    if (st->unit_sec) {
        double sec = std::strtod(raw.c_str(), nullptr);
        return static_cast<int64_t>(sec * 1000.0 + 0.5);
    }
    return static_cast<int64_t>(std::strtoll(raw.c_str(), nullptr, 10));
}

void SetDurationDisplay(DelayDialogState* st, int64_t ms) {
    if (st->unit_sec) {
        char buf[32];
        std::snprintf(buf, sizeof(buf), "%.2f", static_cast<double>(ms) / 1000.0);
        rpa::ui::SetCtrlTextUtf8(st->edit_dur, buf);
    } else {
        rpa::ui::SetCtrlTextUtf8(st->edit_dur, std::to_string(ms));
    }
}

rpa::ui::ButtonVariant VariantForId(WORD id) {
    if (id == IDOK)         return rpa::ui::ButtonVariant::Primary;
    if (id == IDC_BTN_TEST) return rpa::ui::ButtonVariant::Secondary;
    if (id >= IDC_BTN_100MS && id <= IDC_BTN_UNIT_SEC) return rpa::ui::ButtonVariant::Ghost;
    return rpa::ui::ButtonVariant::Secondary;
}

LRESULT CALLBACK DelayDlgProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    auto* st = reinterpret_cast<DelayDialogState*>(::GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    switch (msg) {
        case WM_CREATE: {
            auto* cs = reinterpret_cast<CREATESTRUCTW*>(lParam);
            st = static_cast<DelayDialogState*>(cs->lpCreateParams);
            ::SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(st));
            st->hwnd = hwnd;
            st->theme.Init(hwnd);
            auto S = [&](int d) { return st->theme.S(d); };

            /* Card 1: 延遲設定 */
            ::CreateWindowExW(0, L"STATIC", L"等待時間 (ms):", WS_CHILD | WS_VISIBLE | SS_CENTERIMAGE,
                S(28), S(92), S(104), S(26), hwnd, nullptr, g_hInst, nullptr);

            st->edit_dur = ::CreateWindowExW(0, L"EDIT", L"",
                WS_CHILD | WS_VISIBLE | WS_TABSTOP | WS_BORDER | ES_AUTOHSCROLL,
                S(136), S(92), S(160), S(26), hwnd, reinterpret_cast<HMENU>(static_cast<UINT_PTR>(IDC_EDIT_DURATION)), g_hInst, nullptr);

            st->btn_unit = ::CreateWindowExW(0, L"BUTTON", L"單位: 毫秒",
                WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_OWNERDRAW,
                S(304), S(92), S(88), S(26), hwnd, reinterpret_cast<HMENU>(static_cast<UINT_PTR>(IDC_BTN_UNIT_SEC)), g_hInst, nullptr);

            ::CreateWindowExW(0, L"STATIC", L"快速預設:", WS_CHILD | WS_VISIBLE | SS_CENTERIMAGE,
                S(28), S(130), S(74), S(24), hwnd, nullptr, g_hInst, nullptr);

            ::CreateWindowExW(0, L"BUTTON", L"100ms", WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_OWNERDRAW,
                S(104), S(130), S(54), S(24), hwnd, reinterpret_cast<HMENU>(static_cast<UINT_PTR>(IDC_BTN_100MS)), g_hInst, nullptr);
            ::CreateWindowExW(0, L"BUTTON", L"500ms", WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_OWNERDRAW,
                S(162), S(130), S(54), S(24), hwnd, reinterpret_cast<HMENU>(static_cast<UINT_PTR>(IDC_BTN_500MS)), g_hInst, nullptr);
            ::CreateWindowExW(0, L"BUTTON", L"1s", WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_OWNERDRAW,
                S(220), S(130), S(48), S(24), hwnd, reinterpret_cast<HMENU>(static_cast<UINT_PTR>(IDC_BTN_1000MS)), g_hInst, nullptr);
            ::CreateWindowExW(0, L"BUTTON", L"3s", WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_OWNERDRAW,
                S(272), S(130), S(48), S(24), hwnd, reinterpret_cast<HMENU>(static_cast<UINT_PTR>(IDC_BTN_3000MS)), g_hInst, nullptr);
            ::CreateWindowExW(0, L"BUTTON", L"5s", WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_OWNERDRAW,
                S(324), S(130), S(48), S(24), hwnd, reinterpret_cast<HMENU>(static_cast<UINT_PTR>(IDC_BTN_5000MS)), g_hInst, nullptr);

            /* 頁尾 */
            st->lbl_result = ::CreateWindowExW(0, L"STATIC", L"就緒 · 0 ~ 86,400,000 ms",
                WS_CHILD | WS_VISIBLE | SS_CENTERIMAGE,
                S(16), S(204), S(186), S(26), hwnd, reinterpret_cast<HMENU>(static_cast<UINT_PTR>(IDC_STATIC_RESULT)), g_hInst, nullptr);

            ::CreateWindowExW(0, L"BUTTON", L"▶ 測試 (F5)", WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_OWNERDRAW,
                S(206), S(203), S(86), S(28), hwnd, reinterpret_cast<HMENU>(static_cast<UINT_PTR>(IDC_BTN_TEST)), g_hInst, nullptr);
            ::CreateWindowExW(0, L"BUTTON", L"取消", WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_OWNERDRAW,
                S(298), S(203), S(58), S(28), hwnd, reinterpret_cast<HMENU>(static_cast<UINT_PTR>(IDCANCEL)), g_hInst, nullptr);
            ::CreateWindowExW(0, L"BUTTON", L"確定", WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_OWNERDRAW,
                S(362), S(203), S(62), S(28), hwnd, reinterpret_cast<HMENU>(static_cast<UINT_PTR>(IDOK)), g_hInst, nullptr);

            st->theme.ApplyFontToChildren(hwnd);
            ::SendMessageW(st->edit_dur, WM_SETFONT, reinterpret_cast<WPARAM>(st->theme.FontMono()), TRUE);
            rpa::ui::SetCtrlTextUtf8(st->edit_dur, std::to_string(st->duration_ms));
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
                st->theme.DrawHeader(hdc, rc.right, L"延遲等待", L"core.delay · 暫停工作流執行並支援即時協作中止");
                RECT card{ st->theme.S(16), st->theme.S(66), rc.right - st->theme.S(16), st->theme.S(172) };
                st->theme.DrawCard(hdc, card, L"等待時間設定");
                st->theme.DrawFooter(hdc, rc.right, rc.bottom, 48);
            }
            ::EndPaint(hwnd, &ps);
            return 0;
        }
        case WM_CTLCOLORSTATIC:
        case WM_CTLCOLOREDIT:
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
            if (id == IDC_BTN_100MS)  { SetDurationDisplay(st, 100);  return 0; }
            if (id == IDC_BTN_500MS)  { SetDurationDisplay(st, 500);  return 0; }
            if (id == IDC_BTN_1000MS) { SetDurationDisplay(st, 1000); return 0; }
            if (id == IDC_BTN_3000MS) { SetDurationDisplay(st, 3000); return 0; }
            if (id == IDC_BTN_5000MS) { SetDurationDisplay(st, 5000); return 0; }
            if (id == IDC_BTN_UNIT_SEC) {
                int64_t ms = ParseDurationMs(st);
                st->unit_sec = !st->unit_sec;
                ::SetWindowTextW(st->btn_unit, st->unit_sec ? L"單位: 秒" : L"單位: 毫秒");
                SetDurationDisplay(st, ms);
                return 0;
            }
            if (id == IDC_BTN_TEST) {
                int64_t ms = ParseDurationMs(st);
                if (ms < 0 || ms > 86400000) {
                    rpa::ui::SetCtrlTextUtf8(st->lbl_result, "請輸入 0 ~ 86400000 ms");
                    return 0;
                }
                rpa::JsonValue cfg = rpa::JsonValue::MakeObject();
                cfg.Set("default_duration_ms", ms);
                std::string err;
                int64_t elapsed = 0;
                bool ok = rpa::ui::QuickExecuteModule(
                    st->test_ctx, rpa::SerializeJson(cfg, false), nullptr, err,
                    [&](const RpaPortValueList& outs, const RpaExecResult&) {
                        if (outs.count > 0 && outs.items) elapsed = outs.items[0].value.data.as_int;
                    }
                );
                if (ok) {
                    rpa::ui::SetCtrlTextUtf8(st->lbl_result, "測試成功: " + std::to_string(elapsed) + " ms");
                } else {
                    rpa::ui::SetCtrlTextUtf8(st->lbl_result, "測試失敗: " + err);
                }
                return 0;
            }
            if (id == IDOK) {
                int64_t ms = ParseDurationMs(st);
                if (ms < 0 || ms > 86400000) {
                    rpa::ui::SetCtrlTextUtf8(st->lbl_result, "數值須介於 0 ~ 86400000 ms");
                    return 0;
                }
                st->duration_ms = ms;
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
        state.test_ctx = test_ctx;
        if (current_config_utf8 && current_config_len > 0) {
            rpa::JsonValue cfg;
            rpa::JsonError jerr;
            if (rpa::ParseJson(std::string_view(current_config_utf8, current_config_len), cfg, jerr) && cfg.IsObject()) {
                if (const auto* v = cfg.Find("default_duration_ms"); v && v->IsInt64()) {
                    state.duration_ms = v->AsInt64();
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
            wc.lpszClassName = cls_name;
            if (!::RegisterClassExW(&wc)) return RPA_ERR_INTERNAL;
        }

        HWND parent = static_cast<HWND>(parent_hwnd);
        if (parent && !::IsWindow(parent)) parent = nullptr;

        UINT dpi = rpa::theme::GetWindowDpi(parent);
        int win_w = rpa::theme::ScaleDip(454, dpi);
        int win_h = rpa::theme::ScaleDip(282, dpi);

        HWND hwnd = ::CreateWindowExW(
            WS_EX_DLGMODALFRAME, cls_name, L"設定 - 延遲等待 (core.delay)",
            WS_POPUP | WS_CAPTION | WS_SYSMENU | WS_VISIBLE,
            CW_USEDEFAULT, CW_USEDEFAULT, win_w, win_h,
            parent, nullptr, g_hInst, &state
        );
        if (!hwnd) return RPA_ERR_INTERNAL;

        rpa::ui::RunModalMessageLoop(hwnd, parent, state.closed, IDC_BTN_TEST);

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
        if (RPA_VERSION_MAJOR(requested_abi_version) != RPA_ABI_VERSION_MAJOR) return RPA_ERR_ABI_MISMATCH;
        const uint32_t caller_size = out_vtable->struct_size;
        if (!RPA_STRUCT_CAN_WRITE(caller_size, RpaModuleUiVTable, get_target_module_id)) return RPA_ERR_BUFFER_TOO_SMALL;

        if (RPA_STRUCT_CAN_WRITE(caller_size, RpaModuleUiVTable, abi_version))          out_vtable->abi_version          = RPA_ABI_VERSION_CURRENT;
        if (RPA_STRUCT_CAN_WRITE(caller_size, RpaModuleUiVTable, get_target_module_id)) out_vtable->get_target_module_id = &DelayUi_GetTargetModuleId;
        if (RPA_STRUCT_CAN_WRITE(caller_size, RpaModuleUiVTable, open_config_dialog))   out_vtable->open_config_dialog   = &DelayUi_OpenConfigDialog;
        return RPA_OK;
    } catch (...) {
        return RPA_ERR_INTERNAL;
    }
}
