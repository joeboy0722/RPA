/*
 * core_window_ui.cpp — core.window.find 功能模塊專屬 UI DLL (core.window.ui.dll)
 *
 * 提供便利互動取參工具：
 * 1. 拖曳準星選取視窗（按住拖曳至目標視窗放開，自動取得標題與類別名稱）。
 * 2. 列舉目前桌面可見視窗清單（點選即自動填入條件）。
 * 3. 勾選搜尋條件（比對標題 / 比對類別 / 僅可見 / 啟用前景），同時保留手動輸入。
 * 4. 測試搜尋後自動在螢幕上紅框標示目標視窗位置。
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
#include <string>
#include <vector>

namespace {

HINSTANCE g_hInst = nullptr;

enum {
    IDC_EDIT_TITLE       = 3001,
    IDC_EDIT_CLASS       = 3002,
    IDC_CHK_VISIBLE      = 3003,
    IDC_CHK_ACTIVATE     = 3004,
    IDC_BTN_TEST         = 3005,
    IDC_STATIC_RESULT    = 3006,
    IDC_CROSSHAIR_PICK   = 3007,
    IDC_LIST_WINDOWS     = 3008,
    IDC_BTN_REFRESH_WINS = 3009,
    IDC_CHK_MATCH_TITLE  = 3010,
    IDC_CHK_MATCH_CLASS  = 3011
};

struct WindowEntry {
    HWND        hwnd = nullptr;
    std::string title;
    std::string cls;
};

struct WinDialogState {
    std::string              title_contains;
    std::string              class_name;
    bool                     only_visible = true;
    bool                     activate     = false;
    bool                     match_title  = true;
    bool                     match_class  = false;
    const RpaUiTestContext*  test_ctx     = nullptr;

    HWND                     hwnd         = nullptr;
    HWND                     edit_title   = nullptr;
    HWND                     edit_class   = nullptr;
    HWND                     chk_vis      = nullptr;
    HWND                     chk_act      = nullptr;
    HWND                     chk_mtitle   = nullptr;
    HWND                     chk_mclass   = nullptr;
    HWND                     pick_box     = nullptr;
    HWND                     list_wins    = nullptr;
    HWND                     lbl_result   = nullptr;
    HFONT                    font         = nullptr;
    std::vector<WindowEntry> win_entries;
    bool                     picking_win  = false;
    HWND                     last_hover   = nullptr;
    bool                     closed       = false;
    bool                     confirmed    = false;
};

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

void ReadWindowInfo(HWND target, std::string& out_title, std::string& out_cls) {
    int tlen = ::GetWindowTextLengthW(target);
    if (tlen > 0) {
        std::wstring wt(static_cast<size_t>(tlen + 1), L'\0');
        int got = ::GetWindowTextW(target, wt.data(), tlen + 1);
        wt.resize(static_cast<size_t>(got > 0 ? got : 0));
        out_title = rpa::WideToUtf8(wt);
    } else {
        out_title.clear();
    }
    wchar_t cbuf[256]{};
    int clen = ::GetClassNameW(target, cbuf, 256);
    out_cls = rpa::WideToUtf8(std::wstring_view(cbuf, clen > 0 ? clen : 0));
}

BOOL CALLBACK EnumListWinsProc(HWND hwnd, LPARAM lp) {
    auto* st = reinterpret_cast<WinDialogState*>(lp);
    if (!st || hwnd == st->hwnd || !::IsWindowVisible(hwnd)) return TRUE;
    std::string t, c;
    ReadWindowInfo(hwnd, t, c);
    if (t.empty()) return TRUE;
    st->win_entries.push_back({ hwnd, t, c });
    return TRUE;
}

void RefreshWindowList(WinDialogState* st) {
    st->win_entries.clear();
    ::SendMessageW(st->list_wins, LB_RESETCONTENT, 0, 0);
    ::EnumWindows(&EnumListWinsProc, reinterpret_cast<LPARAM>(st));
    for (const auto& e : st->win_entries) {
        std::wstring line = rpa::Utf8ToWide(e.title + "  [" + e.cls + "]");
        ::SendMessageW(st->list_wins, LB_ADDSTRING, 0, reinterpret_cast<LPARAM>(line.c_str()));
    }
}

void ApplyPickedWindow(WinDialogState* st, HWND target) {
    if (!target || !::IsWindow(target)) return;
    std::string title, cls;
    ReadWindowInfo(target, title, cls);
    SetTextUtf8(st->edit_title, title);
    SetTextUtf8(st->edit_class, cls);
    ::SendMessageW(st->chk_mtitle, BM_SETCHECK, title.empty() ? BST_UNCHECKED : BST_CHECKED, 0);
    ::SendMessageW(st->chk_mclass, BM_SETCHECK, cls.empty()   ? BST_UNCHECKED : BST_CHECKED, 0);
    SetTextUtf8(st->lbl_result, "已選取視窗: " + (title.empty() ? cls : title));
}

void RunWindowTest(WinDialogState* st) {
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
    if (!qfn || qfn(RPA_ABI_VERSION_CURRENT, &vt) != RPA_OK) {
        SetTextUtf8(st->lbl_result, "ABI 不相容");
        return;
    }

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

    bool use_t = (::SendMessageW(st->chk_mtitle, BM_GETCHECK, 0, 0) == BST_CHECKED);
    bool use_c = (::SendMessageW(st->chk_mclass, BM_GETCHECK, 0, 0) == BST_CHECKED);
    rpa::JsonValue cfg = rpa::JsonValue::MakeObject();
    cfg.Set("title_contains", use_t ? GetTextUtf8(st->edit_title) : "");
    cfg.Set("class_name",     use_c ? GetTextUtf8(st->edit_class) : "");
    cfg.Set("only_visible",   ::SendMessageW(st->chk_vis, BM_GETCHECK, 0, 0) == BST_CHECKED);
    cfg.Set("activate",       false);
    std::string cfg_str = rpa::SerializeJson(cfg, false);

    vt.instance_configure(inst, cfg_str.data(), cfg_str.size());
    RpaErrorInfo val_err{};
    val_err.struct_size = sizeof(RpaErrorInfo);
    if (vt.instance_validate(inst, &val_err) != RPA_OK) {
        SetTextUtf8(st->lbl_result, std::string("驗證失敗: ") + val_err.message);
        vt.instance_destroy(inst);
        vt.module_shutdown(mod);
        return;
    }

    RpaPortValueList outputs{};
    outputs.struct_size = sizeof(RpaPortValueList);
    RpaExecResult res{};
    res.struct_size = sizeof(RpaExecResult);
    res.error_info.struct_size = sizeof(RpaErrorInfo);

    if (vt.instance_execute(inst, nullptr, st->test_ctx->mock_inputs, &outputs, &res) == RPA_OK) {
        bool found = (res.next_exec_port_id && std::string(res.next_exec_port_id) == "found");
        if (found && outputs.count >= 4) {
            RpaRect rr = outputs.items[1].value.data.as_rect;
            RECT hl{ rr.x, rr.y, rr.x + rr.width, rr.y + rr.height };
            rpa::ui::HighlightWindowRect(hl, 1000);
            std::string title(outputs.items[3].value.data.as_string.data, outputs.items[3].value.data.as_string.length);
            SetTextUtf8(st->lbl_result, "已找到並紅框標示: " + title);
        } else {
            SetTextUtf8(st->lbl_result, "未找到符合條件的視窗");
        }
    } else {
        SetTextUtf8(st->lbl_result, std::string("執行失敗: ") + res.error_info.message);
    }

    if (vt.release_outputs && (outputs.items || outputs.internal_ctx)) {
        vt.release_outputs(inst, &outputs);
    }
    vt.instance_destroy(inst);
    vt.module_shutdown(mod);
}

LRESULT CALLBACK WinDlgProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    auto* st = reinterpret_cast<WinDialogState*>(::GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    switch (msg) {
        case WM_CREATE: {
            auto* cs = reinterpret_cast<CREATESTRUCTW*>(lParam);
            st = static_cast<WinDialogState*>(cs->lpCreateParams);
            ::SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(st));
            st->hwnd = hwnd;
            st->font = static_cast<HFONT>(::GetStockObject(DEFAULT_GUI_FONT));

            st->pick_box = ::CreateWindowExW(WS_EX_CLIENTEDGE, L"STATIC", L"[ + ] 按住拖曳準星至目標視窗",
                WS_CHILD | WS_VISIBLE | SS_CENTER | SS_CENTERIMAGE | SS_NOTIFY,
                16, 12, 230, 28, hwnd, reinterpret_cast<HMENU>(static_cast<UINT_PTR>(IDC_CROSSHAIR_PICK)), g_hInst, nullptr);
            HWND btn_ref = ::CreateWindowExW(0, L"BUTTON", L"重新整理視窗清單",
                WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_PUSHBUTTON,
                256, 12, 160, 28, hwnd, reinterpret_cast<HMENU>(static_cast<UINT_PTR>(IDC_BTN_REFRESH_WINS)), g_hInst, nullptr);

            st->list_wins = ::CreateWindowExW(WS_EX_CLIENTEDGE, L"LISTBOX", L"",
                WS_CHILD | WS_VISIBLE | WS_VSCROLL | LBS_NOTIFY | LBS_NOINTEGRALHEIGHT,
                16, 48, 400, 110, hwnd, reinterpret_cast<HMENU>(static_cast<UINT_PTR>(IDC_LIST_WINDOWS)), g_hInst, nullptr);

            st->chk_mtitle = ::CreateWindowExW(0, L"BUTTON", L"比對標題:", WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_AUTOCHECKBOX,
                16, 170, 92, 22, hwnd, reinterpret_cast<HMENU>(static_cast<UINT_PTR>(IDC_CHK_MATCH_TITLE)), g_hInst, nullptr);
            st->edit_title = ::CreateWindowExW(WS_EX_CLIENTEDGE, L"EDIT", L"", WS_CHILD | WS_VISIBLE | WS_TABSTOP | ES_AUTOHSCROLL,
                114, 168, 302, 24, hwnd, reinterpret_cast<HMENU>(static_cast<UINT_PTR>(IDC_EDIT_TITLE)), g_hInst, nullptr);

            st->chk_mclass = ::CreateWindowExW(0, L"BUTTON", L"比對類別:", WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_AUTOCHECKBOX,
                16, 202, 92, 22, hwnd, reinterpret_cast<HMENU>(static_cast<UINT_PTR>(IDC_CHK_MATCH_CLASS)), g_hInst, nullptr);
            st->edit_class = ::CreateWindowExW(WS_EX_CLIENTEDGE, L"EDIT", L"", WS_CHILD | WS_VISIBLE | WS_TABSTOP | ES_AUTOHSCROLL,
                114, 200, 302, 24, hwnd, reinterpret_cast<HMENU>(static_cast<UINT_PTR>(IDC_EDIT_CLASS)), g_hInst, nullptr);

            st->chk_vis = ::CreateWindowExW(0, L"BUTTON", L"僅搜尋可見視窗", WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_AUTOCHECKBOX,
                16, 234, 150, 22, hwnd, reinterpret_cast<HMENU>(static_cast<UINT_PTR>(IDC_CHK_VISIBLE)), g_hInst, nullptr);
            st->chk_act = ::CreateWindowExW(0, L"BUTTON", L"找到後啟用前景", WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_AUTOCHECKBOX,
                180, 234, 160, 22, hwnd, reinterpret_cast<HMENU>(static_cast<UINT_PTR>(IDC_CHK_ACTIVATE)), g_hInst, nullptr);

            HWND btn_test = ::CreateWindowExW(0, L"BUTTON", L"測試搜尋並標示", WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_PUSHBUTTON,
                16, 266, 120, 28, hwnd, reinterpret_cast<HMENU>(static_cast<UINT_PTR>(IDC_BTN_TEST)), g_hInst, nullptr);
            st->lbl_result = ::CreateWindowExW(0, L"STATIC", L"就緒", WS_CHILD | WS_VISIBLE,
                144, 270, 272, 34, hwnd, reinterpret_cast<HMENU>(static_cast<UINT_PTR>(IDC_STATIC_RESULT)), g_hInst, nullptr);

            HWND btn_ok = ::CreateWindowExW(0, L"BUTTON", L"確定", WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_DEFPUSHBUTTON,
                242, 314, 82, 28, hwnd, reinterpret_cast<HMENU>(static_cast<UINT_PTR>(IDOK)), g_hInst, nullptr);
            HWND btn_cancel = ::CreateWindowExW(0, L"BUTTON", L"取消", WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_PUSHBUTTON,
                334, 314, 82, 28, hwnd, reinterpret_cast<HMENU>(static_cast<UINT_PTR>(IDCANCEL)), g_hInst, nullptr);

            HWND ctrls[] = { st->pick_box, btn_ref, st->list_wins, st->chk_mtitle, st->edit_title,
                             st->chk_mclass, st->edit_class, st->chk_vis, st->chk_act, btn_test, st->lbl_result, btn_ok, btn_cancel };
            for (HWND c : ctrls) if (c) ::SendMessageW(c, WM_SETFONT, reinterpret_cast<WPARAM>(st->font), TRUE);

            SetTextUtf8(st->edit_title, st->title_contains);
            SetTextUtf8(st->edit_class, st->class_name);
            ::SendMessageW(st->chk_mtitle, BM_SETCHECK, st->match_title ? BST_CHECKED : BST_UNCHECKED, 0);
            ::SendMessageW(st->chk_mclass, BM_SETCHECK, st->match_class ? BST_CHECKED : BST_UNCHECKED, 0);
            ::SendMessageW(st->chk_vis,    BM_SETCHECK, st->only_visible ? BST_CHECKED : BST_UNCHECKED, 0);
            ::SendMessageW(st->chk_act,    BM_SETCHECK, st->activate ? BST_CHECKED : BST_UNCHECKED, 0);
            RefreshWindowList(st);
            return 0;
        }
        case WM_LBUTTONDOWN: {
            if (!st) break;
            POINT pt{ static_cast<short>(LOWORD(lParam)), static_cast<short>(HIWORD(lParam)) };
            ::ClientToScreen(hwnd, &pt);
            RECT pr{};
            ::GetWindowRect(st->pick_box, &pr);
            if (::PtInRect(&pr, pt)) {
                st->picking_win = true;
                st->last_hover  = nullptr;
                ::SetCapture(hwnd);
                ::SetCursor(::LoadCursorW(nullptr, IDC_CROSS));
                return 0;
            }
            break;
        }
        case WM_MOUSEMOVE: {
            if (st && st->picking_win) {
                POINT pt{};
                ::GetCursorPos(&pt);
                HWND hit = ::WindowFromPoint(pt);
                HWND root = hit ? ::GetAncestor(hit, GA_ROOT) : nullptr;
                if (root && root != hwnd && root != st->last_hover) {
                    st->last_hover = root;
                    RECT rc{};
                    if (::GetWindowRect(root, &rc)) {
                        rpa::ui::HighlightWindowRect(rc, 300);
                    }
                    std::string t, c;
                    ReadWindowInfo(root, t, c);
                    SetTextUtf8(st->lbl_result, "瞄準中: " + (t.empty() ? c : t));
                }
                return 0;
            }
            break;
        }
        case WM_LBUTTONUP: {
            if (st && st->picking_win) {
                st->picking_win = false;
                ::ReleaseCapture();
                ::SetCursor(::LoadCursorW(nullptr, IDC_ARROW));
                POINT pt{};
                ::GetCursorPos(&pt);
                HWND hit = ::WindowFromPoint(pt);
                HWND root = hit ? ::GetAncestor(hit, GA_ROOT) : nullptr;
                if (root && root != hwnd) {
                    ApplyPickedWindow(st, root);
                }
                return 0;
            }
            break;
        }
        case WM_COMMAND: {
            if (!st) break;
            WORD id   = LOWORD(wParam);
            WORD code = HIWORD(wParam);
            if (id == IDC_CROSSHAIR_PICK && code == STN_CLICKED) {
                return 0;
            }
            if (id == IDC_BTN_REFRESH_WINS) {
                RefreshWindowList(st);
                return 0;
            }
            if (id == IDC_LIST_WINDOWS && code == LBN_SELCHANGE) {
                LRESULT sel = ::SendMessageW(st->list_wins, LB_GETCURSEL, 0, 0);
                if (sel >= 0 && static_cast<size_t>(sel) < st->win_entries.size()) {
                    const auto& e = st->win_entries[static_cast<size_t>(sel)];
                    SetTextUtf8(st->edit_title, e.title);
                    SetTextUtf8(st->edit_class, e.cls);
                    ::SendMessageW(st->chk_mtitle, BM_SETCHECK, BST_CHECKED, 0);
                    ::SendMessageW(st->chk_mclass, BM_SETCHECK, BST_CHECKED, 0);
                }
                return 0;
            }
            if (id == IDC_BTN_TEST) {
                RunWindowTest(st);
                return 0;
            }
            if (id == IDOK) {
                bool use_t = (::SendMessageW(st->chk_mtitle, BM_GETCHECK, 0, 0) == BST_CHECKED);
                bool use_c = (::SendMessageW(st->chk_mclass, BM_GETCHECK, 0, 0) == BST_CHECKED);
                std::string t = GetTextUtf8(st->edit_title);
                std::string c = GetTextUtf8(st->edit_class);
                /* 若未特別取消勾選但手動輸入了內容，自動視為有效條件以相容直接設值 */
                if (!use_t && !use_c) {
                    use_t = !t.empty();
                    use_c = !c.empty();
                }
                st->title_contains = use_t ? t : "";
                st->class_name     = use_c ? c : "";
                st->only_visible   = (::SendMessageW(st->chk_vis, BM_GETCHECK, 0, 0) == BST_CHECKED);
                st->activate       = (::SendMessageW(st->chk_act, BM_GETCHECK, 0, 0) == BST_CHECKED);
                if (st->title_contains.empty() && st->class_name.empty()) {
                    SetTextUtf8(st->lbl_result, "標題與類別名稱不可同時為空");
                    return 0;
                }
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

const char* RPA_CALL WinUi_GetTargetModuleId(void) {
    return "core.window.find";
}

RpaStatus RPA_CALL WinUi_OpenConfigDialog(
    void*                   parent_hwnd,
    const char*             current_config_utf8,
    size_t                  current_config_len,
    const RpaUiTestContext* test_ctx,
    RpaUiResultCallback     on_result,
    void*                   user_data
) {
    try {
        WinDialogState state{};
        state.test_ctx = test_ctx;

        if (current_config_utf8 && current_config_len > 0) {
            rpa::JsonValue cfg;
            rpa::JsonError jerr;
            if (rpa::ParseJson(std::string_view(current_config_utf8, current_config_len), cfg, jerr) && cfg.IsObject()) {
                if (const auto* v = cfg.Find("title_contains"); v && v->IsString()) state.title_contains = v->AsString();
                if (const auto* v = cfg.Find("class_name");     v && v->IsString()) state.class_name     = v->AsString();
                if (const auto* v = cfg.Find("only_visible");   v && v->IsBool())   state.only_visible   = v->AsBool();
                if (const auto* v = cfg.Find("activate");       v && v->IsBool())   state.activate       = v->AsBool();
            }
        }
        state.match_title = !state.title_contains.empty() || state.class_name.empty();
        state.match_class = !state.class_name.empty();

        const wchar_t* cls_name = L"RpaCoreWindowUiDialog";
        WNDCLASSEXW wc{};
        if (!::GetClassInfoExW(g_hInst, cls_name, &wc)) {
            wc.cbSize        = sizeof(WNDCLASSEXW);
            wc.lpfnWndProc   = &WinDlgProc;
            wc.hInstance     = g_hInst;
            wc.hCursor       = ::LoadCursorW(nullptr, IDC_ARROW);
            wc.hbrBackground = reinterpret_cast<HBRUSH>(COLOR_BTNFACE + 1);
            wc.lpszClassName = cls_name;
            if (!::RegisterClassExW(&wc)) return RPA_ERR_INTERNAL;
        }

        HWND parent = static_cast<HWND>(parent_hwnd);
        if (parent && !::IsWindow(parent)) parent = nullptr;

        HWND hwnd = ::CreateWindowExW(
            WS_EX_DLGMODALFRAME, cls_name, L"設定 - 搜尋視窗 (core.window.find)",
            WS_POPUP | WS_CAPTION | WS_SYSMENU | WS_VISIBLE,
            CW_USEDEFAULT, CW_USEDEFAULT, 448, 392,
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
                out_cfg.Set("title_contains", state.title_contains);
                out_cfg.Set("class_name", state.class_name);
                out_cfg.Set("only_visible", state.only_visible);
                out_cfg.Set("activate", state.activate);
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
        if (RPA_STRUCT_CAN_WRITE(caller_size, RpaModuleUiVTable, get_target_module_id)) out_vtable->get_target_module_id = &WinUi_GetTargetModuleId;
        if (RPA_STRUCT_CAN_WRITE(caller_size, RpaModuleUiVTable, open_config_dialog))   out_vtable->open_config_dialog   = &WinUi_OpenConfigDialog;
        return RPA_OK;
    } catch (...) {
        return RPA_ERR_INTERNAL;
    }
}
