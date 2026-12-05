/*
 * core_keyboard_ui.cpp — core.keyboard.input 功能模塊專屬 UI DLL (core.keyboard.ui.dll)
 */

#include "rpa_module_ui_api.h"
#include "rpa_module_api.h"
#include "rpa_json.h"
#include "rpa_os_utils.h"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

#include <cstdlib>
#include <string>

namespace {

HINSTANCE g_hInst = nullptr;

enum {
    IDC_COMBO_MODE    = 4001,
    IDC_EDIT_HOTKEY   = 4002,
    IDC_EDIT_INTERVAL = 4003,
    IDC_BTN_VALIDATE  = 4004,
    IDC_STATIC_RESULT = 4005,
    IDC_BTN_RECORD_KEY = 4006,
    IDC_BTN_PRESET_KEY = 4007
};

const char* kModes[] = { "text", "key" };

struct KbDialogState {
    std::string             mode        = "text";
    std::string             hotkey      = "";
    int64_t                 interval_ms = 0;
    const RpaUiTestContext* test_ctx    = nullptr;

    HWND                    hwnd        = nullptr;
    HWND                    cmb_mode    = nullptr;
    HWND                    edit_hotkey = nullptr;
    HWND                    edit_int    = nullptr;
    HWND                    lbl_result  = nullptr;
    HFONT                   font        = nullptr;
    bool                    recording   = false;
    bool                    closed      = false;
    bool                    confirmed   = false;
};

std::string VkToTokenName(WPARAM vk) {
    if ((vk >= 'A' && vk <= 'Z') || (vk >= '0' && vk <= '9')) {
        return std::string(1, static_cast<char>(vk));
    }
    if (vk >= VK_F1 && vk <= VK_F12) {
        return "F" + std::to_string(static_cast<int>(vk - VK_F1 + 1));
    }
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
        case VK_HOME:   return "HOME";
        case VK_END:    return "END";
        default:        return {};
    }
}

std::string GetTextUtf8(HWND ctrl) {
    int len = ::GetWindowTextLengthW(ctrl);
    if (len <= 0) return {};
    std::wstring wbuf(static_cast<size_t>(len + 1), L'\0');
    int got = ::GetWindowTextW(ctrl, wbuf.data(), len + 1);
    wbuf.resize(static_cast<size_t>(got > 0 ? got : 0));
    return rpa::WideToUtf8(wbuf);
}

void SetTextUtf8(HWND ctrl, const std::string& utf8) {
    std::wstring w = rpa::Utf8ToWide(utf8);
    ::SetWindowTextW(ctrl, w.c_str());
}

std::string GetSelectedMode(HWND cmb) {
    LRESULT idx = ::SendMessageW(cmb, CB_GETCURSEL, 0, 0);
    return (idx == 1) ? "key" : "text";
}

void RunKeyboardValidate(KbDialogState* st) {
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

    RpaHostContext host{};
    host.struct_size = sizeof(RpaHostContext);
    host.host_abi_version = RPA_ABI_VERSION_CURRENT;
    RpaModuleHandle mod = nullptr;
    if (vt.module_init(&host, &mod) != RPA_OK) return;

    RpaInstanceHandle inst = nullptr;
    if (vt.instance_create(mod, &inst) != RPA_OK) {
        vt.module_shutdown(mod);
        return;
    }

    rpa::JsonValue cfg = rpa::JsonValue::MakeObject();
    cfg.Set("mode", GetSelectedMode(st->cmb_mode));
    cfg.Set("hotkey", GetTextUtf8(st->edit_hotkey));
    cfg.Set("interval_ms", static_cast<int64_t>(std::strtoll(GetTextUtf8(st->edit_int).c_str(), nullptr, 10)));
    std::string cfg_str = rpa::SerializeJson(cfg, false);

    vt.instance_configure(inst, cfg_str.data(), cfg_str.size());
    RpaErrorInfo val_err{};
    val_err.struct_size = sizeof(RpaErrorInfo);
    if (vt.instance_validate(inst, &val_err) == RPA_OK) {
        SetTextUtf8(st->lbl_result, "驗證通過：設定合法");
    } else {
        SetTextUtf8(st->lbl_result, std::string("驗證失敗: ") + val_err.message);
    }

    vt.instance_destroy(inst);
    vt.module_shutdown(mod);
}

LRESULT CALLBACK KbDlgProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    auto* st = reinterpret_cast<KbDialogState*>(::GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    switch (msg) {
        case WM_CREATE: {
            auto* cs = reinterpret_cast<CREATESTRUCTW*>(lParam);
            st = static_cast<KbDialogState*>(cs->lpCreateParams);
            ::SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(st));
            st->hwnd = hwnd;
            st->font = static_cast<HFONT>(::GetStockObject(DEFAULT_GUI_FONT));

            HWND l1 = ::CreateWindowExW(0, L"STATIC", L"輸入模式:", WS_CHILD | WS_VISIBLE, 16, 18, 80, 20, hwnd, nullptr, g_hInst, nullptr);
            st->cmb_mode = ::CreateWindowExW(0, L"COMBOBOX", L"", WS_CHILD | WS_VISIBLE | WS_TABSTOP | CBS_DROPDOWNLIST,
                105, 14, 225, 90, hwnd, reinterpret_cast<HMENU>(static_cast<UINT_PTR>(IDC_COMBO_MODE)), g_hInst, nullptr);

            HWND l2 = ::CreateWindowExW(0, L"STATIC", L"熱鍵組合:", WS_CHILD | WS_VISIBLE, 16, 52, 80, 20, hwnd, nullptr, g_hInst, nullptr);
            st->edit_hotkey = ::CreateWindowExW(WS_EX_CLIENTEDGE, L"EDIT", L"", WS_CHILD | WS_VISIBLE | WS_TABSTOP | ES_AUTOHSCROLL,
                105, 49, 130, 24, hwnd, reinterpret_cast<HMENU>(static_cast<UINT_PTR>(IDC_EDIT_HOTKEY)), g_hInst, nullptr);
            HWND btn_rec = ::CreateWindowExW(0, L"BUTTON", L"錄製", WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_PUSHBUTTON,
                240, 48, 48, 26, hwnd, reinterpret_cast<HMENU>(static_cast<UINT_PTR>(IDC_BTN_RECORD_KEY)), g_hInst, nullptr);
            HWND btn_pre = ::CreateWindowExW(0, L"BUTTON", L"常用", WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_PUSHBUTTON,
                292, 48, 48, 26, hwnd, reinterpret_cast<HMENU>(static_cast<UINT_PTR>(IDC_BTN_PRESET_KEY)), g_hInst, nullptr);

            HWND l3 = ::CreateWindowExW(0, L"STATIC", L"字元間隔(ms):", WS_CHILD | WS_VISIBLE, 16, 86, 85, 20, hwnd, nullptr, g_hInst, nullptr);
            st->edit_int = ::CreateWindowExW(WS_EX_CLIENTEDGE, L"EDIT", L"", WS_CHILD | WS_VISIBLE | WS_TABSTOP | ES_AUTOHSCROLL,
                105, 83, 225, 24, hwnd, reinterpret_cast<HMENU>(static_cast<UINT_PTR>(IDC_EDIT_INTERVAL)), g_hInst, nullptr);

            HWND btn_val = ::CreateWindowExW(0, L"BUTTON", L"驗證設定", WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_PUSHBUTTON,
                16, 118, 95, 28, hwnd, reinterpret_cast<HMENU>(static_cast<UINT_PTR>(IDC_BTN_VALIDATE)), g_hInst, nullptr);
            st->lbl_result = ::CreateWindowExW(0, L"STATIC", L"就緒", WS_CHILD | WS_VISIBLE,
                120, 122, 220, 32, hwnd, reinterpret_cast<HMENU>(static_cast<UINT_PTR>(IDC_STATIC_RESULT)), g_hInst, nullptr);

            HWND btn_ok = ::CreateWindowExW(0, L"BUTTON", L"確定", WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_DEFPUSHBUTTON,
                166, 164, 82, 28, hwnd, reinterpret_cast<HMENU>(static_cast<UINT_PTR>(IDOK)), g_hInst, nullptr);
            HWND btn_cancel = ::CreateWindowExW(0, L"BUTTON", L"取消", WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_PUSHBUTTON,
                258, 164, 82, 28, hwnd, reinterpret_cast<HMENU>(static_cast<UINT_PTR>(IDCANCEL)), g_hInst, nullptr);

            HWND ctrls[] = { l1, st->cmb_mode, l2, st->edit_hotkey, btn_rec, btn_pre, l3, st->edit_int, btn_val, st->lbl_result, btn_ok, btn_cancel };
            for (HWND c : ctrls) if (c) ::SendMessageW(c, WM_SETFONT, reinterpret_cast<WPARAM>(st->font), TRUE);

            for (int i = 0; i < 2; ++i) {
                std::wstring wm = rpa::Utf8ToWide(kModes[i]);
                ::SendMessageW(st->cmb_mode, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(wm.c_str()));
            }
            ::SendMessageW(st->cmb_mode, CB_SETCURSEL, (st->mode == "key") ? 1 : 0, 0);
            SetTextUtf8(st->edit_hotkey, st->hotkey);
            SetTextUtf8(st->edit_int, std::to_string(st->interval_ms));
            return 0;
        }
        case WM_COMMAND: {
            if (!st) break;
            WORD id = LOWORD(wParam);
            if (id == IDC_BTN_RECORD_KEY) {
                st->recording = true;
                ::SetFocus(hwnd);
                SetTextUtf8(st->lbl_result, "請直接按下目標熱鍵組合...");
                return 0;
            }
            if (id == IDC_BTN_PRESET_KEY) {
                const char* presets[] = { "CTRL+C", "CTRL+V", "CTRL+A", "ALT+TAB", "ENTER", "ESC", "F5" };
                HMENU menu = ::CreatePopupMenu();
                for (int i = 0; i < 7; ++i) {
                    std::wstring wp = rpa::Utf8ToWide(presets[i]);
                    ::AppendMenuW(menu, MF_STRING, 5000 + i, wp.c_str());
                }
                RECT rc{};
                ::GetWindowRect(st->edit_hotkey, &rc);
                UINT cmd = static_cast<UINT>(::TrackPopupMenu(menu, TPM_RETURNCMD, rc.left, rc.bottom, 0, hwnd, nullptr));
                ::DestroyMenu(menu);
                if (cmd >= 5000 && cmd < 5007) {
                    ::SendMessageW(st->cmb_mode, CB_SETCURSEL, 1, 0);
                    SetTextUtf8(st->edit_hotkey, presets[cmd - 5000]);
                }
                return 0;
            }
            if (id == IDC_BTN_VALIDATE) {
                RunKeyboardValidate(st);
                return 0;
            }
            if (id == IDOK) {
                std::string sint = GetTextUtf8(st->edit_int);
                char* ep = nullptr;
                int64_t iv = std::strtoll(sint.c_str(), &ep, 10);
                if (sint.empty() || *ep != '\0' || iv < 0) {
                    SetTextUtf8(st->lbl_result, "interval_ms 必須為 >= 0 整數");
                    return 0;
                }
                st->mode        = GetSelectedMode(st->cmb_mode);
                st->hotkey      = GetTextUtf8(st->edit_hotkey);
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
        case WM_KEYDOWN:
        case WM_SYSKEYDOWN: {
            if (st && st->recording) {
                if (wParam == VK_CONTROL || wParam == VK_SHIFT || wParam == VK_MENU ||
                    wParam == VK_LWIN || wParam == VK_RWIN) {
                    return 0;
                }
                std::string tok = VkToTokenName(wParam);
                if (!tok.empty()) {
                    std::string combo;
                    if ((::GetKeyState(VK_CONTROL) & 0x8000) != 0) combo += "CTRL+";
                    if ((::GetKeyState(VK_MENU)    & 0x8000) != 0) combo += "ALT+";
                    if ((::GetKeyState(VK_SHIFT)   & 0x8000) != 0) combo += "SHIFT+";
                    combo += tok;
                    ::SendMessageW(st->cmb_mode, CB_SETCURSEL, 1, 0);
                    SetTextUtf8(st->edit_hotkey, combo);
                    SetTextUtf8(st->lbl_result, "已錄製熱鍵: " + combo);
                    st->recording = false;
                }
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

const char* RPA_CALL KbUi_GetTargetModuleId(void) {
    return "core.keyboard.input";
}

RpaStatus RPA_CALL KbUi_OpenConfigDialog(
    void*                   parent_hwnd,
    const char*             current_config_utf8,
    size_t                  current_config_len,
    const RpaUiTestContext* test_ctx,
    RpaUiResultCallback     on_result,
    void*                   user_data
) {
    try {
        KbDialogState state{};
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
            wc.lpfnWndProc   = &KbDlgProc;
            wc.hInstance     = g_hInst;
            wc.hCursor       = ::LoadCursorW(nullptr, IDC_ARROW);
            wc.hbrBackground = reinterpret_cast<HBRUSH>(COLOR_BTNFACE + 1);
            wc.lpszClassName = cls_name;
            if (!::RegisterClassExW(&wc)) return RPA_ERR_INTERNAL;
        }

        HWND parent = static_cast<HWND>(parent_hwnd);
        if (parent && !::IsWindow(parent)) parent = nullptr;

        HWND hwnd = ::CreateWindowExW(
            WS_EX_DLGMODALFRAME, cls_name, L"設定 - 鍵盤輸入 (core.keyboard.input)",
            WS_POPUP | WS_CAPTION | WS_SYSMENU | WS_VISIBLE,
            CW_USEDEFAULT, CW_USEDEFAULT, 370, 240,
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
        if (RPA_STRUCT_CAN_WRITE(caller_size, RpaModuleUiVTable, get_target_module_id)) out_vtable->get_target_module_id = &KbUi_GetTargetModuleId;
        if (RPA_STRUCT_CAN_WRITE(caller_size, RpaModuleUiVTable, open_config_dialog))   out_vtable->open_config_dialog   = &KbUi_OpenConfigDialog;
        return RPA_OK;
    } catch (...) {
        return RPA_ERR_INTERNAL;
    }
}
