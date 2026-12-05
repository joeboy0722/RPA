/*
 * core_keyboard_ui.cpp — core.keyboard.input 功能模塊專屬 UI DLL (core.keyboard.ui.dll)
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

#include <cstdlib>
#include <string>

namespace {

HINSTANCE g_hInst = nullptr;

enum {
    IDC_COMBO_MODE     = 4001,
    IDC_EDIT_HOTKEY    = 4002,
    IDC_EDIT_INTERVAL  = 4003,
    IDC_BTN_VALIDATE   = 4004,
    IDC_STATIC_RESULT  = 4005,
    IDC_BTN_RECORD_KEY = 4006,
    IDC_BTN_PRESET_KEY = 4007
};

const char* kModes[] = { "text", "key" };

struct KeyboardDialogState {
    std::string             mode        = "type_text";
    std::string             hotkey      = "CTRL+C";
    int64_t                 interval_ms = 10;
    const RpaUiTestContext* test_ctx    = nullptr;
    rpa::ui::DarkDialogTheme theme;

    HWND hwnd          = nullptr;
    HWND cmb_mode      = nullptr;
    HWND edit_hotkey   = nullptr;
    HWND edit_interval = nullptr;
    HWND lbl_result    = nullptr;
    HWND btn_rec       = nullptr;
    HWND btn_preset    = nullptr;
    bool recording     = false;
    bool closed        = false;
    bool confirmed     = false;
};

void UpdateModeControls(KeyboardDialogState* st) {
    LRESULT idx = ::SendMessageW(st->cmb_mode, CB_GETCURSEL, 0, 0);
    bool is_hotkey = (idx == 1);
    ::EnableWindow(st->btn_rec, is_hotkey ? TRUE : FALSE);
    ::EnableWindow(st->btn_preset, is_hotkey ? TRUE : FALSE);
}

std::string VkToKeyName(UINT vk) {
    if (vk >= 'A' && vk <= 'Z') return std::string(1, static_cast<char>(vk));
    if (vk >= '0' && vk <= '9') return std::string(1, static_cast<char>(vk));
    if (vk >= VK_F1 && vk <= VK_F12) return "F" + std::to_string(vk - VK_F1 + 1);
    switch (vk) {
        case VK_RETURN: return "ENTER";
        case VK_TAB:    return "TAB";
        case VK_ESCAPE: return "ESC";
        case VK_SPACE:  return "SPACE";
        case VK_BACK:   return "BACKSPACE";
        case VK_DELETE: return "DELETE";
        case VK_UP:     return "UP";
        case VK_DOWN:   return "DOWN";
        case VK_LEFT:   return "LEFT";
        case VK_RIGHT:  return "RIGHT";
        default:        return {};
    }
}

rpa::ui::ButtonVariant VariantForId(WORD id) {
    if (id == IDOK) return rpa::ui::ButtonVariant::Primary;
    return rpa::ui::ButtonVariant::Secondary;
}

LRESULT CALLBACK KeyboardDlgProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    auto* st = reinterpret_cast<KeyboardDialogState*>(::GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    switch (msg) {
        case WM_CREATE: {
            auto* cs = reinterpret_cast<CREATESTRUCTW*>(lParam);
            st = static_cast<KeyboardDialogState*>(cs->lpCreateParams);
            ::SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(st));
            st->hwnd = hwnd;
            st->theme.Init(hwnd);
            auto S = [&](int d) { return st->theme.S(d); };

            ::CreateWindowExW(0, L"STATIC", L"操作模式:", WS_CHILD | WS_VISIBLE | SS_CENTERIMAGE,
                S(28), S(90), S(82), S(24), hwnd, nullptr, g_hInst, nullptr);
            st->cmb_mode = ::CreateWindowExW(0, L"COMBOBOX", L"",
                WS_CHILD | WS_VISIBLE | WS_TABSTOP | CBS_DROPDOWNLIST,
                S(114), S(90), S(292), S(120), hwnd, reinterpret_cast<HMENU>(static_cast<UINT_PTR>(IDC_COMBO_MODE)), g_hInst, nullptr);

            ::CreateWindowExW(0, L"STATIC", L"快捷鍵:", WS_CHILD | WS_VISIBLE | SS_CENTERIMAGE,
                S(28), S(124), S(82), S(24), hwnd, nullptr, g_hInst, nullptr);
            st->edit_hotkey = ::CreateWindowExW(0, L"EDIT", L"",
                WS_CHILD | WS_VISIBLE | WS_TABSTOP | WS_BORDER | ES_AUTOHSCROLL,
                S(114), S(124), S(168), S(24), hwnd, reinterpret_cast<HMENU>(static_cast<UINT_PTR>(IDC_EDIT_HOTKEY)), g_hInst, nullptr);
            st->btn_rec = ::CreateWindowExW(0, L"BUTTON", L"錄製",
                WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_OWNERDRAW,
                S(288), S(123), S(56), S(26), hwnd, reinterpret_cast<HMENU>(static_cast<UINT_PTR>(IDC_BTN_RECORD_KEY)), g_hInst, nullptr);
            st->btn_preset = ::CreateWindowExW(0, L"BUTTON", L"常用 ▾",
                WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_OWNERDRAW,
                S(348), S(123), S(58), S(26), hwnd, reinterpret_cast<HMENU>(static_cast<UINT_PTR>(IDC_BTN_PRESET_KEY)), g_hInst, nullptr);

            ::CreateWindowExW(0, L"STATIC", L"按鍵間隔 (ms):", WS_CHILD | WS_VISIBLE | SS_CENTERIMAGE,
                S(28), S(160), S(104), S(24), hwnd, nullptr, g_hInst, nullptr);
            st->edit_interval = ::CreateWindowExW(0, L"EDIT", L"",
                WS_CHILD | WS_VISIBLE | WS_TABSTOP | WS_BORDER | ES_AUTOHSCROLL,
                S(136), S(160), S(100), S(24), hwnd, reinterpret_cast<HMENU>(static_cast<UINT_PTR>(IDC_EDIT_INTERVAL)), g_hInst, nullptr);

            st->lbl_result = ::CreateWindowExW(0, L"STATIC", L"就緒",
                WS_CHILD | WS_VISIBLE | SS_CENTERIMAGE,
                S(16), S(230), S(186), S(26), hwnd, reinterpret_cast<HMENU>(static_cast<UINT_PTR>(IDC_STATIC_RESULT)), g_hInst, nullptr);
            ::CreateWindowExW(0, L"BUTTON", L"驗證設定",
                WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_OWNERDRAW,
                S(206), S(229), S(82), S(28), hwnd, reinterpret_cast<HMENU>(static_cast<UINT_PTR>(IDC_BTN_VALIDATE)), g_hInst, nullptr);
            ::CreateWindowExW(0, L"BUTTON", L"取消",
                WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_OWNERDRAW,
                S(294), S(229), S(58), S(28), hwnd, reinterpret_cast<HMENU>(static_cast<UINT_PTR>(IDCANCEL)), g_hInst, nullptr);
            ::CreateWindowExW(0, L"BUTTON", L"確定",
                WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_OWNERDRAW,
                S(358), S(229), S(62), S(28), hwnd, reinterpret_cast<HMENU>(static_cast<UINT_PTR>(IDOK)), g_hInst, nullptr);

            st->theme.ApplyFontToChildren(hwnd);
            ::SendMessageW(st->edit_hotkey, WM_SETFONT, reinterpret_cast<WPARAM>(st->theme.FontMono()), TRUE);
            ::SendMessageW(st->edit_interval, WM_SETFONT, reinterpret_cast<WPARAM>(st->theme.FontMono()), TRUE);

            ::SendMessageW(st->cmb_mode, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(L"輸入文字 (type_text)"));
            ::SendMessageW(st->cmb_mode, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(L"快捷鍵組合 (hotkey)"));
            ::SendMessageW(st->cmb_mode, CB_SETCURSEL, (st->mode == "key" || st->mode == "hotkey") ? 1 : 0, 0);
            rpa::ui::SetCtrlTextUtf8(st->edit_hotkey, st->hotkey);
            rpa::ui::SetCtrlTextUtf8(st->edit_interval, std::to_string(st->interval_ms));
            UpdateModeControls(st);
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
                st->theme.DrawHeader(hdc, rc.right, L"鍵盤輸入", L"core.keyboard.input · 模擬文字輸入與組合快捷鍵");
                RECT c1{ st->theme.S(16), st->theme.S(64), rc.right - st->theme.S(16), st->theme.S(198) };
                st->theme.DrawCard(hdc, c1, L"輸入參數");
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
        case WM_KEYDOWN:
            if (st && st->recording) {
                UINT vk = static_cast<UINT>(wParam);
                if (vk != VK_CONTROL && vk != VK_SHIFT && vk != VK_MENU && vk != VK_LWIN && vk != VK_RWIN) {
                    std::string main_key = VkToKeyName(vk);
                    if (!main_key.empty()) {
                        std::string combo;
                        if (::GetKeyState(VK_CONTROL) & 0x8000) combo += "CTRL+";
                        if (::GetKeyState(VK_MENU)    & 0x8000) combo += "ALT+";
                        if (::GetKeyState(VK_SHIFT)   & 0x8000) combo += "SHIFT+";
                        combo += main_key;
                        rpa::ui::SetCtrlTextUtf8(st->edit_hotkey, combo);
                        ::SendMessageW(st->cmb_mode, CB_SETCURSEL, 1, 0);
                        UpdateModeControls(st);
                        rpa::ui::SetCtrlTextUtf8(st->lbl_result, "已錄製: " + combo);
                        st->recording = false;
                    }
                }
                return 0;
            }
            break;
        case WM_COMMAND: {
            if (!st) break;
            WORD id = LOWORD(wParam);
            if (id == IDC_COMBO_MODE && HIWORD(wParam) == CBN_SELCHANGE) {
                UpdateModeControls(st);
                return 0;
            }
            if (id == IDC_BTN_RECORD_KEY) {
                st->recording = true;
                ::SetFocus(hwnd);
                rpa::ui::SetCtrlTextUtf8(st->lbl_result, "請按下組合鍵…");
                return 0;
            }
            if (id == IDC_BTN_PRESET_KEY) {
                const char* presets[] = { "CTRL+C", "CTRL+V", "CTRL+A", "CTRL+S", "ALT+TAB", "ENTER", "ESC" };
                HMENU m = ::CreatePopupMenu();
                for (UINT i = 0; i < 7; ++i) ::AppendMenuW(m, MF_STRING, 8000 + i, rpa::Utf8ToWide(presets[i]).c_str());
                RECT br{};
                ::GetWindowRect(st->btn_preset, &br);
                UINT cmd = static_cast<UINT>(::TrackPopupMenu(m, TPM_RETURNCMD | TPM_RIGHTBUTTON, br.left, br.bottom, 0, hwnd, nullptr));
                ::DestroyMenu(m);
                if (cmd >= 8000 && cmd < 8007) {
                    rpa::ui::SetCtrlTextUtf8(st->edit_hotkey, presets[cmd - 8000]);
                    ::SendMessageW(st->cmb_mode, CB_SETCURSEL, 1, 0);
                    UpdateModeControls(st);
                }
                return 0;
            }
            if (id == IDC_BTN_VALIDATE) {
                LRESULT mi = ::SendMessageW(st->cmb_mode, CB_GETCURSEL, 0, 0);
                int64_t iv = static_cast<int64_t>(std::strtoll(rpa::ui::GetCtrlTextUtf8(st->edit_interval).c_str(), nullptr, 10));
                if (iv < 0 || iv > 5000) {
                    rpa::ui::SetCtrlTextUtf8(st->lbl_result, "間隔須為 0~5000 ms");
                    return 0;
                }
                if (mi == 1 && rpa::ui::GetCtrlTextUtf8(st->edit_hotkey).empty()) {
                    rpa::ui::SetCtrlTextUtf8(st->lbl_result, "請輸入快捷鍵組合");
                    return 0;
                }
                rpa::ui::SetCtrlTextUtf8(st->lbl_result, "設定格式正確");
                return 0;
            }
            if (id == IDOK) {
                LRESULT mi = ::SendMessageW(st->cmb_mode, CB_GETCURSEL, 0, 0);
                int64_t iv = static_cast<int64_t>(std::strtoll(rpa::ui::GetCtrlTextUtf8(st->edit_interval).c_str(), nullptr, 10));
                if (iv < 0 || iv > 5000) {
                    rpa::ui::SetCtrlTextUtf8(st->lbl_result, "間隔須為 0~5000 ms");
                    return 0;
                }
                st->mode        = kModes[(mi >= 0 && mi < 2) ? mi : 0];
                st->hotkey      = rpa::ui::GetCtrlTextUtf8(st->edit_hotkey);
                st->interval_ms = iv;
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

const char* RPA_CALL KeyboardUi_GetTargetModuleId(void) {
    return "core.keyboard.input";
}

RpaStatus RPA_CALL KeyboardUi_OpenConfigDialog(
    void*                   parent_hwnd,
    const char*             current_config_utf8,
    size_t                  current_config_len,
    const RpaUiTestContext* test_ctx,
    RpaUiResultCallback     on_result,
    void*                   user_data
) {
    try {
        KeyboardDialogState state{};
        state.test_ctx = test_ctx;
        if (current_config_utf8 && current_config_len > 0) {
            rpa::JsonValue cfg;
            rpa::JsonError jerr;
            if (rpa::ParseJson(std::string_view(current_config_utf8, current_config_len), cfg, jerr) && cfg.IsObject()) {
                if (const auto* v = cfg.Find("mode");        v && v->IsString()) state.mode        = v->AsString();
                if (const auto* v = cfg.Find("hotkey");      v && v->IsString()) state.hotkey      = v->AsString();
                if (const auto* v = cfg.Find("interval_ms"); v && v->IsInt64())  state.interval_ms = v->AsInt64();
            }
        }

        const wchar_t* cls_name = L"RpaCoreKeyboardUiDialog";
        WNDCLASSEXW wc{};
        if (!::GetClassInfoExW(g_hInst, cls_name, &wc)) {
            wc.cbSize        = sizeof(WNDCLASSEXW);
            wc.lpfnWndProc   = &KeyboardDlgProc;
            wc.hInstance     = g_hInst;
            wc.hCursor       = ::LoadCursorW(nullptr, IDC_ARROW);
            wc.lpszClassName = cls_name;
            if (!::RegisterClassExW(&wc)) return RPA_ERR_INTERNAL;
        }

        HWND parent = static_cast<HWND>(parent_hwnd);
        if (parent && !::IsWindow(parent)) parent = nullptr;

        UINT dpi = rpa::theme::GetWindowDpi(parent);
        int win_w = rpa::theme::ScaleDip(450, dpi);
        int win_h = rpa::theme::ScaleDip(308, dpi);

        HWND hwnd = ::CreateWindowExW(
            WS_EX_DLGMODALFRAME, cls_name, L"設定 - 鍵盤輸入 (core.keyboard.input)",
            WS_POPUP | WS_CAPTION | WS_SYSMENU | WS_VISIBLE,
            CW_USEDEFAULT, CW_USEDEFAULT, win_w, win_h,
            parent, nullptr, g_hInst, &state
        );
        if (!hwnd) return RPA_ERR_INTERNAL;

        rpa::ui::RunModalMessageLoop(hwnd, parent, state.closed, IDC_BTN_VALIDATE);

        if (on_result) {
            if (state.confirmed) {
                rpa::JsonValue out_cfg = rpa::JsonValue::MakeObject();
                out_cfg.Set("mode", state.mode);
                out_cfg.Set("hotkey", state.hotkey);
                out_cfg.Set("interval_ms", state.interval_ms);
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
        if (RPA_STRUCT_CAN_WRITE(caller_size, RpaModuleUiVTable, get_target_module_id)) out_vtable->get_target_module_id = &KeyboardUi_GetTargetModuleId;
        if (RPA_STRUCT_CAN_WRITE(caller_size, RpaModuleUiVTable, open_config_dialog))   out_vtable->open_config_dialog   = &KeyboardUi_OpenConfigDialog;
        return RPA_OK;
    } catch (...) {
        return RPA_ERR_INTERNAL;
    }
}
