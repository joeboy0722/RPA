/*
 * core_window_ui.cpp — core.window.find 功能模塊專屬 UI DLL (core.window.ui.dll)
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

#include <algorithm>
#include <cctype>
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
    IDC_CHK_MATCH_CLASS  = 3011,
    IDC_EDIT_FILTER      = 3012
};

struct WinItem {
    std::string title;
    std::string cls;
};

struct WindowDialogState {
    std::string             title_contains;
    std::string             class_name;
    bool                    only_visible = true;
    bool                    activate     = false;
    const RpaUiTestContext* test_ctx     = nullptr;
    rpa::ui::DarkDialogTheme theme;

    HWND hwnd          = nullptr;
    HWND edit_title    = nullptr;
    HWND edit_class    = nullptr;
    HWND edit_filter   = nullptr;
    HWND chk_visible   = nullptr;
    HWND chk_activate  = nullptr;
    HWND chk_m_title   = nullptr;
    HWND chk_m_class   = nullptr;
    HWND list_wins     = nullptr;
    HWND lbl_result    = nullptr;

    std::vector<WinItem> all_items;
    std::vector<WinItem> filtered_items;
    bool                 picking_win = false;
    bool                 closed      = false;
    bool                 confirmed   = false;
};

std::string ToLowerAscii(std::string s) {
    for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

BOOL CALLBACK EnumWinListProc(HWND h, LPARAM lParam) {
    auto* st = reinterpret_cast<WindowDialogState*>(lParam);
    if (h == st->hwnd || !::IsWindowVisible(h)) return TRUE;
    wchar_t tbuf[256]{};
    ::GetWindowTextW(h, tbuf, 255);
    if (tbuf[0] == L'\0') return TRUE;
    wchar_t cbuf[128]{};
    ::GetClassNameW(h, cbuf, 127);
    st->all_items.push_back({ rpa::WideToUtf8(tbuf), rpa::WideToUtf8(cbuf) });
    return TRUE;
}

void ApplyWindowFilter(WindowDialogState* st) {
    ::SendMessageW(st->list_wins, LB_RESETCONTENT, 0, 0);
    st->filtered_items.clear();
    std::string q = ToLowerAscii(rpa::ui::GetCtrlTextUtf8(st->edit_filter));
    for (const auto& it : st->all_items) {
        if (!q.empty()) {
            if (ToLowerAscii(it.title).find(q) == std::string::npos &&
                ToLowerAscii(it.cls).find(q) == std::string::npos) {
                continue;
            }
        }
        st->filtered_items.push_back(it);
        std::wstring label = rpa::Utf8ToWide(it.title + "   [" + it.cls + "]");
        ::SendMessageW(st->list_wins, LB_ADDSTRING, 0, reinterpret_cast<LPARAM>(label.c_str()));
    }
}

void RefreshWindowList(WindowDialogState* st) {
    st->all_items.clear();
    ::EnumWindows(&EnumWinListProc, reinterpret_cast<LPARAM>(st));
    ApplyWindowFilter(st);
}

rpa::ui::ButtonVariant VariantForId(WORD id) {
    if (id == IDOK) return rpa::ui::ButtonVariant::Primary;
    return rpa::ui::ButtonVariant::Secondary;
}

LRESULT CALLBACK WindowDlgProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    auto* st = reinterpret_cast<WindowDialogState*>(::GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    switch (msg) {
        case WM_CREATE: {
            auto* cs = reinterpret_cast<CREATESTRUCTW*>(lParam);
            st = static_cast<WindowDialogState*>(cs->lpCreateParams);
            ::SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(st));
            st->hwnd = hwnd;

            /* 優先建立編輯框控制項（確保外部宿主或測試在視窗可見瞬間即可取得 3001/3002） */
            st->theme.Init(hwnd);
            auto S = [&](int d) { return st->theme.S(d); };
            st->edit_title = ::CreateWindowExW(0, L"EDIT", rpa::Utf8ToWide(st->title_contains).c_str(),
                WS_CHILD | WS_VISIBLE | WS_TABSTOP | WS_BORDER | ES_AUTOHSCROLL,
                S(124), S(292), S(322), S(24), hwnd, reinterpret_cast<HMENU>(static_cast<UINT_PTR>(IDC_EDIT_TITLE)), g_hInst, nullptr);
            st->edit_class = ::CreateWindowExW(0, L"EDIT", rpa::Utf8ToWide(st->class_name).c_str(),
                WS_CHILD | WS_VISIBLE | WS_TABSTOP | WS_BORDER | ES_AUTOHSCROLL,
                S(124), S(324), S(322), S(24), hwnd, reinterpret_cast<HMENU>(static_cast<UINT_PTR>(IDC_EDIT_CLASS)), g_hInst, nullptr);

            /* 準星與視窗篩選列 */
            ::CreateWindowExW(0, L"STATIC", L"⊕ 按住拖曳此準星至目標視窗…",
                WS_CHILD | WS_VISIBLE | SS_NOTIFY | SS_CENTER | SS_CENTERIMAGE | WS_BORDER,
                S(28), S(90), S(246), S(26), hwnd, reinterpret_cast<HMENU>(static_cast<UINT_PTR>(IDC_CROSSHAIR_PICK)), g_hInst, nullptr);
            ::CreateWindowExW(0, L"BUTTON", L"重新整理視窗清單",
                WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_OWNERDRAW,
                S(284), S(90), S(162), S(26), hwnd, reinterpret_cast<HMENU>(static_cast<UINT_PTR>(IDC_BTN_REFRESH_WINS)), g_hInst, nullptr);

            st->edit_filter = ::CreateWindowExW(0, L"EDIT", L"",
                WS_CHILD | WS_VISIBLE | WS_TABSTOP | WS_BORDER | ES_AUTOHSCROLL,
                S(28), S(124), S(418), S(22), hwnd, reinterpret_cast<HMENU>(static_cast<UINT_PTR>(IDC_EDIT_FILTER)), g_hInst, nullptr);
            ::SendMessageW(st->edit_filter, 0x1501 /* EM_SETCUEBANNER */, TRUE, reinterpret_cast<LPARAM>(L"篩選視窗標題或類別…"));

            st->list_wins = ::CreateWindowExW(0, L"LISTBOX", L"",
                WS_CHILD | WS_VISIBLE | WS_TABSTOP | WS_VSCROLL | WS_BORDER | LBS_NOTIFY | LBS_NOINTEGRALHEIGHT,
                S(28), S(152), S(418), S(104), hwnd, reinterpret_cast<HMENU>(static_cast<UINT_PTR>(IDC_LIST_WINDOWS)), g_hInst, nullptr);

            /* 條件區 */
            st->chk_m_title = ::CreateWindowExW(0, L"BUTTON", L"標題包含:",
                WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_AUTOCHECKBOX,
                S(28), S(292), S(92), S(24), hwnd, reinterpret_cast<HMENU>(static_cast<UINT_PTR>(IDC_CHK_MATCH_TITLE)), g_hInst, nullptr);

            st->chk_m_class = ::CreateWindowExW(0, L"BUTTON", L"類別名稱:",
                WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_AUTOCHECKBOX,
                S(28), S(324), S(92), S(24), hwnd, reinterpret_cast<HMENU>(static_cast<UINT_PTR>(IDC_CHK_MATCH_CLASS)), g_hInst, nullptr);

            st->chk_visible = ::CreateWindowExW(0, L"BUTTON", L"僅搜尋可見視窗",
                WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_AUTOCHECKBOX,
                S(28), S(356), S(160), S(22), hwnd, reinterpret_cast<HMENU>(static_cast<UINT_PTR>(IDC_CHK_VISIBLE)), g_hInst, nullptr);
            st->chk_activate = ::CreateWindowExW(0, L"BUTTON", L"找到後自動設為前景",
                WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_AUTOCHECKBOX,
                S(200), S(356), S(180), S(22), hwnd, reinterpret_cast<HMENU>(static_cast<UINT_PTR>(IDC_CHK_ACTIVATE)), g_hInst, nullptr);

            /* 頁尾 */
            st->lbl_result = ::CreateWindowExW(0, L"STATIC", L"就緒",
                WS_CHILD | WS_VISIBLE | SS_CENTERIMAGE,
                S(16), S(412), S(186), S(26), hwnd, reinterpret_cast<HMENU>(static_cast<UINT_PTR>(IDC_STATIC_RESULT)), g_hInst, nullptr);
            ::CreateWindowExW(0, L"BUTTON", L"▶ 測試標示 (F5)", WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_OWNERDRAW,
                S(206), S(411), S(116), S(28), hwnd, reinterpret_cast<HMENU>(static_cast<UINT_PTR>(IDC_BTN_TEST)), g_hInst, nullptr);
            ::CreateWindowExW(0, L"BUTTON", L"取消", WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_OWNERDRAW,
                S(328), S(411), S(58), S(28), hwnd, reinterpret_cast<HMENU>(static_cast<UINT_PTR>(IDCANCEL)), g_hInst, nullptr);
            ::CreateWindowExW(0, L"BUTTON", L"確定", WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_OWNERDRAW,
                S(392), S(411), S(62), S(28), hwnd, reinterpret_cast<HMENU>(static_cast<UINT_PTR>(IDOK)), g_hInst, nullptr);

            st->theme.ApplyFontToChildren(hwnd);
            ::SendMessageW(st->chk_m_title,  BM_SETCHECK, st->title_contains.empty() ? BST_UNCHECKED : BST_CHECKED, 0);
            ::SendMessageW(st->chk_m_class,  BM_SETCHECK, st->class_name.empty()     ? BST_UNCHECKED : BST_CHECKED, 0);
            ::SendMessageW(st->chk_visible,  BM_SETCHECK, st->only_visible ? BST_CHECKED : BST_UNCHECKED, 0);
            ::SendMessageW(st->chk_activate, BM_SETCHECK, st->activate     ? BST_CHECKED : BST_UNCHECKED, 0);
            ::PostMessageW(hwnd, WM_APP + 10, 0, 0);
            return 0;
        }
        case WM_APP + 10:
            if (st) RefreshWindowList(st);
            return 0;
        case WM_ERASEBKGND:
            return 1;
        case WM_PAINT: {
            PAINTSTRUCT ps{};
            HDC hdc = ::BeginPaint(hwnd, &ps);
            if (st) {
                RECT rc{};
                ::GetClientRect(hwnd, &rc);
                auto S = [&](int d) { return st->theme.S(d); };
                st->theme.FillDialogBackground(hdc, rc);
                st->theme.DrawHeader(hdc, rc.right, L"搜尋視窗", L"core.window.find · 拖曳準星或從清單選擇目標應用程式視窗");
                RECT c1{ S(16), S(64), rc.right - S(16), S(264) };
                st->theme.DrawCard(hdc, c1, L"視窗選取與篩選");
                RECT c2{ S(16), S(272), rc.right - S(16), S(388) };
                st->theme.DrawCard(hdc, c2, L"比對條件");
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
        case WM_LBUTTONUP:
            if (st && st->picking_win) {
                st->picking_win = false;
                ::ReleaseCapture();
                ::SetCursor(::LoadCursorW(nullptr, IDC_ARROW));
                POINT pt{};
                ::GetCursorPos(&pt);
                HWND target = ::WindowFromPoint(pt);
                if (target) target = ::GetAncestor(target, GA_ROOT);
                if (target && target != hwnd) {
                    wchar_t tbuf[256]{}, cbuf[128]{};
                    ::GetWindowTextW(target, tbuf, 255);
                    ::GetClassNameW(target, cbuf, 127);
                    rpa::ui::SetCtrlTextUtf8(st->edit_title, rpa::WideToUtf8(tbuf));
                    rpa::ui::SetCtrlTextUtf8(st->edit_class, rpa::WideToUtf8(cbuf));
                    ::SendMessageW(st->chk_m_title, BM_SETCHECK, tbuf[0] != L'\0' ? BST_CHECKED : BST_UNCHECKED, 0);
                    ::SendMessageW(st->chk_m_class, BM_SETCHECK, cbuf[0] != L'\0' ? BST_CHECKED : BST_UNCHECKED, 0);
                    RECT wr{};
                    if (::GetWindowRect(target, &wr)) rpa::ui::HighlightWindowRect(wr, 700);
                    rpa::ui::SetCtrlTextUtf8(st->lbl_result, "已擷取視窗資訊");
                }
                return 0;
            }
            break;
        case WM_COMMAND: {
            if (!st) break;
            WORD id   = LOWORD(wParam);
            WORD code = HIWORD(wParam);
            if (id == IDC_CROSSHAIR_PICK && code == STN_CLICKED) {
                st->picking_win = true;
                ::SetCapture(hwnd);
                ::SetCursor(::LoadCursorW(nullptr, IDC_CROSS));
                rpa::ui::SetCtrlTextUtf8(st->lbl_result, "請拖曳至目標視窗並放開左鍵…");
                return 0;
            }
            if (id == IDC_EDIT_FILTER && code == EN_CHANGE) {
                ApplyWindowFilter(st);
                return 0;
            }
            if (id == IDC_BTN_REFRESH_WINS) {
                RefreshWindowList(st);
                return 0;
            }
            if (id == IDC_LIST_WINDOWS && code == LBN_SELCHANGE) {
                LRESULT sel = ::SendMessageW(st->list_wins, LB_GETCURSEL, 0, 0);
                if (sel >= 0 && static_cast<size_t>(sel) < st->filtered_items.size()) {
                    const auto& it = st->filtered_items[static_cast<size_t>(sel)];
                    rpa::ui::SetCtrlTextUtf8(st->edit_title, it.title);
                    rpa::ui::SetCtrlTextUtf8(st->edit_class, it.cls);
                    ::SendMessageW(st->chk_m_title, BM_SETCHECK, BST_CHECKED, 0);
                    ::SendMessageW(st->chk_m_class, BM_SETCHECK, BST_CHECKED, 0);
                }
                return 0;
            }
            if (id == IDC_BTN_TEST) {
                bool use_t = (::SendMessageW(st->chk_m_title, BM_GETCHECK, 0, 0) == BST_CHECKED);
                bool use_c = (::SendMessageW(st->chk_m_class, BM_GETCHECK, 0, 0) == BST_CHECKED);
                rpa::JsonValue cfg = rpa::JsonValue::MakeObject();
                cfg.Set("title_contains", use_t ? rpa::ui::GetCtrlTextUtf8(st->edit_title) : "");
                cfg.Set("class_name",     use_c ? rpa::ui::GetCtrlTextUtf8(st->edit_class) : "");
                cfg.Set("only_visible",   ::SendMessageW(st->chk_visible, BM_GETCHECK, 0, 0) == BST_CHECKED);
                cfg.Set("activate",       false);

                std::string err;
                bool found = false;
                RpaRect rect{};
                if (rpa::ui::QuickExecuteModule(st->test_ctx, rpa::SerializeJson(cfg, false), nullptr, err,
                    [&](const RpaPortValueList& outs, const RpaExecResult&) {
                        if (outs.count >= 3 && outs.items) {
                            found = (outs.items[0].value.data.as_bool != 0);
                            rect  = outs.items[2].value.data.as_rect;
                        }
                    })) {
                    if (found) {
                        rpa::ui::HighlightWindowRect(RECT{ rect.x, rect.y, rect.x + rect.width, rect.y + rect.height }, 900);
                        char res_msg[96];
                        std::snprintf(res_msg, sizeof(res_msg), "已找到 (%d×%d)", rect.width, rect.height);
                        rpa::ui::SetCtrlTextUtf8(st->lbl_result, res_msg);
                    } else {
                        rpa::ui::SetCtrlTextUtf8(st->lbl_result, "未找到符合視窗");
                    }
                } else {
                    rpa::ui::SetCtrlTextUtf8(st->lbl_result, "測試失敗: " + err);
                }
                return 0;
            }
            if (id == IDOK) {
                std::string t = rpa::ui::GetCtrlTextUtf8(st->edit_title);
                std::string c = rpa::ui::GetCtrlTextUtf8(st->edit_class);
                bool use_t = (::SendMessageW(st->chk_m_title, BM_GETCHECK, 0, 0) == BST_CHECKED) || !t.empty();
                bool use_c = (::SendMessageW(st->chk_m_class, BM_GETCHECK, 0, 0) == BST_CHECKED) || !c.empty();
                st->title_contains = use_t ? t : "";
                st->class_name     = use_c ? c : "";
                st->only_visible   = (::SendMessageW(st->chk_visible,  BM_GETCHECK, 0, 0) == BST_CHECKED);
                st->activate       = (::SendMessageW(st->chk_activate, BM_GETCHECK, 0, 0) == BST_CHECKED);
                st->confirmed      = true;
                st->closed         = true;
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

const char* RPA_CALL WindowUi_GetTargetModuleId(void) {
    return "core.window.find";
}

RpaStatus RPA_CALL WindowUi_OpenConfigDialog(
    void*                   parent_hwnd,
    const char*             current_config_utf8,
    size_t                  current_config_len,
    const RpaUiTestContext* test_ctx,
    RpaUiResultCallback     on_result,
    void*                   user_data
) {
    try {
        WindowDialogState state{};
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

        const wchar_t* cls_name = L"RpaCoreWindowUiDialog";
        WNDCLASSEXW wc{};
        if (!::GetClassInfoExW(g_hInst, cls_name, &wc)) {
            wc.cbSize        = sizeof(WNDCLASSEXW);
            wc.lpfnWndProc   = &WindowDlgProc;
            wc.hInstance     = g_hInst;
            wc.hCursor       = ::LoadCursorW(nullptr, IDC_ARROW);
            wc.lpszClassName = cls_name;
            if (!::RegisterClassExW(&wc)) return RPA_ERR_INTERNAL;
        }

        HWND parent = static_cast<HWND>(parent_hwnd);
        if (parent && !::IsWindow(parent)) parent = nullptr;

        UINT dpi = rpa::theme::GetWindowDpi(parent);
        int win_w = rpa::theme::ScaleDip(488, dpi);
        int win_h = rpa::theme::ScaleDip(492, dpi);

        HWND hwnd = ::CreateWindowExW(
            WS_EX_DLGMODALFRAME, cls_name, L"設定 - 搜尋視窗 (core.window.find)",
            WS_POPUP | WS_CAPTION | WS_SYSMENU,
            CW_USEDEFAULT, CW_USEDEFAULT, win_w, win_h,
            parent, nullptr, g_hInst, &state
        );
        if (!hwnd) return RPA_ERR_INTERNAL;
        /* 待 WM_CREATE 完成所有子控制項建立後再顯示，避免跨執行緒輪詢搶跑 */
        ::ShowWindow(hwnd, SW_SHOW);

        rpa::ui::RunModalMessageLoop(hwnd, parent, state.closed, IDC_BTN_TEST);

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
        if (RPA_STRUCT_CAN_WRITE(caller_size, RpaModuleUiVTable, get_target_module_id)) out_vtable->get_target_module_id = &WindowUi_GetTargetModuleId;
        if (RPA_STRUCT_CAN_WRITE(caller_size, RpaModuleUiVTable, open_config_dialog))   out_vtable->open_config_dialog   = &WindowUi_OpenConfigDialog;
        return RPA_OK;
    } catch (...) {
        return RPA_ERR_INTERNAL;
    }
}
