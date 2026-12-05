/*
 * core_capture_ui.cpp — core.screen.capture 功能模塊專屬 UI DLL (core.capture.ui.dll)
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
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

namespace {

HINSTANCE g_hInst = nullptr;

enum {
    IDC_EDIT_X          = 5001,
    IDC_EDIT_Y          = 5002,
    IDC_EDIT_W          = 5003,
    IDC_EDIT_H          = 5004,
    IDC_BTN_PICK_REGION = 5005,
    IDC_BTN_FULLSCREEN  = 5006,
    IDC_BTN_TEST_CAP    = 5007,
    IDC_STATIC_RESULT   = 5008,
    IDC_COMBO_MONITOR   = 5009
};

struct MonitorEntry {
    std::wstring label;
    RECT         rect{};
    bool         is_virtual = false;
};

struct CaptureDialogState {
    int64_t                 region_x      = 0;
    int64_t                 region_y      = 0;
    int64_t                 region_width  = 0;
    int64_t                 region_height = 0;
    const RpaUiTestContext* test_ctx      = nullptr;
    rpa::ui::DarkDialogTheme theme;

    HWND                    hwnd          = nullptr;
    HWND                    cmb_mon       = nullptr;
    HWND                    edit_x        = nullptr;
    HWND                    edit_y        = nullptr;
    HWND                    edit_w        = nullptr;
    HWND                    edit_h        = nullptr;
    HWND                    lbl_result    = nullptr;

    std::vector<MonitorEntry> monitors;
    std::vector<RECT>         mon_thumb_rects;

    std::vector<uint8_t>    preview_bgra;
    uint32_t                preview_w     = 0;
    uint32_t                preview_h     = 0;

    bool                    closed        = false;
    bool                    confirmed     = false;
};

BOOL CALLBACK EnumMonProc(HMONITOR hMon, HDC, LPRECT, LPARAM lParam) {
    auto* list = reinterpret_cast<std::vector<MonitorEntry>*>(lParam);
    MONITORINFOEXW mi{};
    mi.cbSize = sizeof(mi);
    if (::GetMonitorInfoW(hMon, &mi)) {
        MonitorEntry e;
        e.rect = mi.rcMonitor;
        int w = mi.rcMonitor.right - mi.rcMonitor.left;
        int h = mi.rcMonitor.bottom - mi.rcMonitor.top;
        wchar_t buf[128];
        std::swprintf(buf, 128, L"螢幕 %zu%s (%dx%d @ %ld,%ld)",
            list->size(), (mi.dwFlags & MONITORINFOF_PRIMARY) ? L" [主]" : L"",
            w, h, mi.rcMonitor.left, mi.rcMonitor.top);
        e.label = buf;
        list->push_back(std::move(e));
    }
    return TRUE;
}

void PopulateMonitorList(CaptureDialogState* st) {
    st->monitors.clear();
    int vx = ::GetSystemMetrics(SM_XVIRTUALSCREEN);
    int vy = ::GetSystemMetrics(SM_YVIRTUALSCREEN);
    int vw = ::GetSystemMetrics(SM_CXVIRTUALSCREEN);
    int vh = ::GetSystemMetrics(SM_CYVIRTUALSCREEN);

    MonitorEntry virt;
    virt.is_virtual = true;
    virt.rect = RECT{ vx, vy, vx + vw, vy + vh };
    wchar_t vbuf[128];
    std::swprintf(vbuf, 128, L"全部螢幕 / 虛擬桌面 (%dx%d)", vw, vh);
    virt.label = vbuf;
    st->monitors.push_back(std::move(virt));

    ::EnumDisplayMonitors(nullptr, nullptr, &EnumMonProc, reinterpret_cast<LPARAM>(&st->monitors));

    for (const auto& m : st->monitors) {
        ::SendMessageW(st->cmb_mon, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(m.label.c_str()));
    }
    ::SendMessageW(st->cmb_mon, CB_SETCURSEL, 0, 0);
}

void DrawMonitorTopology(HDC hdc, CaptureDialogState* st, RECT area) {
    st->mon_thumb_rects.clear();
    if (st->monitors.empty()) return;

    const RECT& virt = st->monitors[0].rect;
    int vw = std::max(1L, virt.right - virt.left);
    int vh = std::max(1L, virt.bottom - virt.top);
    int aw = std::max(1L, area.right - area.left);
    int ah = std::max(1L, area.bottom - area.top);

    double sc = std::min(static_cast<double>(aw) / vw, static_cast<double>(ah) / vh);
    int ox = area.left + (aw - static_cast<int>(vw * sc)) / 2;
    int oy = area.top  + (ah - static_cast<int>(vh * sc)) / 2;

    int cur_sel = static_cast<int>(::SendMessageW(st->cmb_mon, CB_GETCURSEL, 0, 0));

    for (size_t i = 1; i < st->monitors.size(); ++i) {
        const RECT& mr = st->monitors[i].rect;
        RECT tr{
            ox + static_cast<int>((mr.left   - virt.left) * sc) + 1,
            oy + static_cast<int>((mr.top    - virt.top)  * sc) + 1,
            ox + static_cast<int>((mr.right  - virt.left) * sc) - 1,
            oy + static_cast<int>((mr.bottom - virt.top)  * sc) - 1
        };
        st->mon_thumb_rects.push_back(tr);

        bool sel = (cur_sel == static_cast<int>(i));
        HBRUSH br = ::CreateSolidBrush(sel ? rpa::theme::kAccent.WithAlpha(0x40).ToColorRef()
                                           : rpa::theme::kSurfaceNode.ToColorRef());
        HPEN pen  = ::CreatePen(PS_SOLID, sel ? 2 : 1,
            sel ? rpa::theme::kAccent.ToColorRef() : rpa::theme::kBorderDefault.ToColorRef());
        HGDIOBJ ob = ::SelectObject(hdc, br);
        HGDIOBJ op = ::SelectObject(hdc, pen);
        ::Rectangle(hdc, tr.left, tr.top, tr.right, tr.bottom);
        ::SelectObject(hdc, op);
        ::SelectObject(hdc, ob);
        ::DeleteObject(pen);
        ::DeleteObject(br);

        wchar_t idx_s[16];
        std::swprintf(idx_s, 16, L"#%zu", i);
        ::SetBkMode(hdc, TRANSPARENT);
        ::SetTextColor(hdc, rpa::theme::kTextPrimary.ToColorRef());
        HGDIOBJ of = ::SelectObject(hdc, st->theme.FontUi());
        ::DrawTextW(hdc, idx_s, -1, &tr, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
        ::SelectObject(hdc, of);
    }

    /* 疊加目前框選區域 */
    int64_t rx = std::strtoll(rpa::ui::GetCtrlTextUtf8(st->edit_x).c_str(), nullptr, 10);
    int64_t ry = std::strtoll(rpa::ui::GetCtrlTextUtf8(st->edit_y).c_str(), nullptr, 10);
    int64_t rw = std::strtoll(rpa::ui::GetCtrlTextUtf8(st->edit_w).c_str(), nullptr, 10);
    int64_t rh = std::strtoll(rpa::ui::GetCtrlTextUtf8(st->edit_h).c_str(), nullptr, 10);
    if (rw > 0 && rh > 0) {
        RECT rr{
            ox + static_cast<int>((rx - virt.left) * sc),
            oy + static_cast<int>((ry - virt.top)  * sc),
            ox + static_cast<int>((rx + rw - virt.left) * sc),
            oy + static_cast<int>((ry + rh - virt.top)  * sc)
        };
        HPEN pen = ::CreatePen(PS_SOLID, 2, rpa::theme::kStateRunning.ToColorRef());
        HGDIOBJ op = ::SelectObject(hdc, pen);
        HGDIOBJ ob = ::SelectObject(hdc, ::GetStockObject(NULL_BRUSH));
        ::Rectangle(hdc, rr.left, rr.top, rr.right, rr.bottom);
        ::SelectObject(hdc, ob);
        ::SelectObject(hdc, op);
        ::DeleteObject(pen);
    }
}

void RunCapturePreviewTest(CaptureDialogState* st) {
    rpa::JsonValue cfg = rpa::JsonValue::MakeObject();
    cfg.Set("x",      static_cast<int64_t>(std::strtoll(rpa::ui::GetCtrlTextUtf8(st->edit_x).c_str(), nullptr, 10)));
    cfg.Set("y",      static_cast<int64_t>(std::strtoll(rpa::ui::GetCtrlTextUtf8(st->edit_y).c_str(), nullptr, 10)));
    cfg.Set("width",  static_cast<int64_t>(std::strtoll(rpa::ui::GetCtrlTextUtf8(st->edit_w).c_str(), nullptr, 10)));
    cfg.Set("height", static_cast<int64_t>(std::strtoll(rpa::ui::GetCtrlTextUtf8(st->edit_h).c_str(), nullptr, 10)));

    std::string err;
    bool ok = rpa::ui::QuickExecuteModule(st->test_ctx, rpa::SerializeJson(cfg, false), nullptr, err,
        [&](const RpaPortValueList& outs, const RpaExecResult&) {
            if (outs.count > 0 && outs.items && outs.items[0].value.type_id == RPA_TYPE_IMAGE) {
                const auto& img = outs.items[0].value.data.as_image;
                st->preview_w = img.width;
                st->preview_h = img.height;
                st->preview_bgra.resize(static_cast<size_t>(img.width) * img.height * 4);
                for (uint32_t y = 0; y < img.height; ++y) {
                    std::memcpy(
                        st->preview_bgra.data() + static_cast<size_t>(y) * img.width * 4,
                        img.data + static_cast<size_t>(y) * img.stride,
                        static_cast<size_t>(img.width) * 4
                    );
                }
            }
        });
    if (ok) {
        rpa::ui::SetCtrlTextUtf8(st->lbl_result,
            "截圖成功: " + std::to_string(st->preview_w) + "×" + std::to_string(st->preview_h));
        ::InvalidateRect(st->hwnd, nullptr, FALSE);
    } else {
        rpa::ui::SetCtrlTextUtf8(st->lbl_result, "截圖失敗: " + err);
    }
}

rpa::ui::ButtonVariant VariantForId(WORD id) {
    if (id == IDOK || id == IDC_BTN_PICK_REGION) return rpa::ui::ButtonVariant::Primary;
    return rpa::ui::ButtonVariant::Secondary;
}

LRESULT CALLBACK CaptureDlgProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    auto* st = reinterpret_cast<CaptureDialogState*>(::GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    switch (msg) {
        case WM_CREATE: {
            auto* cs = reinterpret_cast<CREATESTRUCTW*>(lParam);
            st = static_cast<CaptureDialogState*>(cs->lpCreateParams);
            ::SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(st));
            st->hwnd = hwnd;
            st->theme.Init(hwnd);
            auto S = [&](int d) { return st->theme.S(d); };

            /* 左欄：螢幕與區域設定 */
            ::CreateWindowExW(0, L"STATIC", L"螢幕:", WS_CHILD | WS_VISIBLE | SS_CENTERIMAGE,
                S(28), S(90), S(44), S(24), hwnd, nullptr, g_hInst, nullptr);
            st->cmb_mon = ::CreateWindowExW(0, L"COMBOBOX", L"",
                WS_CHILD | WS_VISIBLE | WS_TABSTOP | CBS_DROPDOWNLIST,
                S(76), S(90), S(246), S(200), hwnd, reinterpret_cast<HMENU>(static_cast<UINT_PTR>(IDC_COMBO_MONITOR)), g_hInst, nullptr);

            ::CreateWindowExW(0, L"BUTTON", L"▭ 框選區域…", WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_OWNERDRAW,
                S(28), S(204), S(142), S(26), hwnd, reinterpret_cast<HMENU>(static_cast<UINT_PTR>(IDC_BTN_PICK_REGION)), g_hInst, nullptr);
            ::CreateWindowExW(0, L"BUTTON", L"重設為全螢幕", WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_OWNERDRAW,
                S(178), S(204), S(144), S(26), hwnd, reinterpret_cast<HMENU>(static_cast<UINT_PTR>(IDC_BTN_FULLSCREEN)), g_hInst, nullptr);

            ::CreateWindowExW(0, L"STATIC", L"X / Y:", WS_CHILD | WS_VISIBLE | SS_CENTERIMAGE,
                S(28), S(240), S(48), S(24), hwnd, nullptr, g_hInst, nullptr);
            st->edit_x = ::CreateWindowExW(0, L"EDIT", L"", WS_CHILD | WS_VISIBLE | WS_TABSTOP | WS_BORDER | ES_AUTOHSCROLL,
                S(80), S(240), S(114), S(24), hwnd, reinterpret_cast<HMENU>(static_cast<UINT_PTR>(IDC_EDIT_X)), g_hInst, nullptr);
            st->edit_y = ::CreateWindowExW(0, L"EDIT", L"", WS_CHILD | WS_VISIBLE | WS_TABSTOP | WS_BORDER | ES_AUTOHSCROLL,
                S(202), S(240), S(120), S(24), hwnd, reinterpret_cast<HMENU>(static_cast<UINT_PTR>(IDC_EDIT_Y)), g_hInst, nullptr);

            ::CreateWindowExW(0, L"STATIC", L"W / H:", WS_CHILD | WS_VISIBLE | SS_CENTERIMAGE,
                S(28), S(272), S(48), S(24), hwnd, nullptr, g_hInst, nullptr);
            st->edit_w = ::CreateWindowExW(0, L"EDIT", L"", WS_CHILD | WS_VISIBLE | WS_TABSTOP | WS_BORDER | ES_AUTOHSCROLL,
                S(80), S(272), S(114), S(24), hwnd, reinterpret_cast<HMENU>(static_cast<UINT_PTR>(IDC_EDIT_W)), g_hInst, nullptr);
            st->edit_h = ::CreateWindowExW(0, L"EDIT", L"", WS_CHILD | WS_VISIBLE | WS_TABSTOP | WS_BORDER | ES_AUTOHSCROLL,
                S(202), S(272), S(120), S(24), hwnd, reinterpret_cast<HMENU>(static_cast<UINT_PTR>(IDC_EDIT_H)), g_hInst, nullptr);

            /* 頁尾 */
            st->lbl_result = ::CreateWindowExW(0, L"STATIC", L"就緒 · W/H=0 擷取全部螢幕",
                WS_CHILD | WS_VISIBLE | SS_CENTERIMAGE,
                S(16), S(334), S(310), S(26), hwnd, reinterpret_cast<HMENU>(static_cast<UINT_PTR>(IDC_STATIC_RESULT)), g_hInst, nullptr);
            ::CreateWindowExW(0, L"BUTTON", L"▶ 測試截圖 (F5)", WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_OWNERDRAW,
                S(334), S(333), S(118), S(28), hwnd, reinterpret_cast<HMENU>(static_cast<UINT_PTR>(IDC_BTN_TEST_CAP)), g_hInst, nullptr);
            ::CreateWindowExW(0, L"BUTTON", L"取消", WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_OWNERDRAW,
                S(458), S(333), S(66), S(28), hwnd, reinterpret_cast<HMENU>(static_cast<UINT_PTR>(IDCANCEL)), g_hInst, nullptr);
            ::CreateWindowExW(0, L"BUTTON", L"確定", WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_OWNERDRAW,
                S(530), S(333), S(74), S(28), hwnd, reinterpret_cast<HMENU>(static_cast<UINT_PTR>(IDOK)), g_hInst, nullptr);

            st->theme.ApplyFontToChildren(hwnd);
            HWND edits[] = { st->edit_x, st->edit_y, st->edit_w, st->edit_h };
            for (HWND e : edits) ::SendMessageW(e, WM_SETFONT, reinterpret_cast<WPARAM>(st->theme.FontMono()), TRUE);

            PopulateMonitorList(st);
            rpa::ui::SetCtrlTextUtf8(st->edit_x, std::to_string(st->region_x));
            rpa::ui::SetCtrlTextUtf8(st->edit_y, std::to_string(st->region_y));
            rpa::ui::SetCtrlTextUtf8(st->edit_w, std::to_string(st->region_width));
            rpa::ui::SetCtrlTextUtf8(st->edit_h, std::to_string(st->region_height));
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
                auto S = [&](int d) { return st->theme.S(d); };
                st->theme.FillDialogBackground(hdc, rc);
                st->theme.DrawHeader(hdc, rc.right, L"螢幕截圖", L"core.screen.capture · 擷取多螢幕虛擬桌面或指定區域");

                RECT left_card{ S(16), S(64), S(334), S(310) };
                st->theme.DrawCard(hdc, left_card, L"螢幕與區域");
                RECT topo_rc{ S(28), S(122), S(322), S(196) };
                DrawMonitorTopology(hdc, st, topo_rc);

                RECT right_card{ S(344), S(64), rc.right - S(16), S(310) };
                st->theme.DrawCard(hdc, right_card, L"截圖預覽");
                RECT prev_rc{ S(356), S(94), rc.right - S(28), S(298) };
                rpa::ui::DrawBgraPreview(hdc, prev_rc,
                    st->preview_bgra.empty() ? nullptr : st->preview_bgra.data(),
                    st->preview_w, st->preview_h);

                st->theme.DrawFooter(hdc, rc.right, rc.bottom, 48);
            }
            ::EndPaint(hwnd, &ps);
            return 0;
        }
        case WM_LBUTTONDOWN:
            if (st) {
                POINT pt{ static_cast<short>(LOWORD(lParam)), static_cast<short>(HIWORD(lParam)) };
                for (size_t i = 0; i < st->mon_thumb_rects.size(); ++i) {
                    if (::PtInRect(&st->mon_thumb_rects[i], pt) && i + 1 < st->monitors.size()) {
                        ::SendMessageW(st->cmb_mon, CB_SETCURSEL, static_cast<WPARAM>(i + 1), 0);
                        const RECT& mr = st->monitors[i + 1].rect;
                        rpa::ui::SetCtrlTextUtf8(st->edit_x, std::to_string(mr.left));
                        rpa::ui::SetCtrlTextUtf8(st->edit_y, std::to_string(mr.top));
                        rpa::ui::SetCtrlTextUtf8(st->edit_w, std::to_string(mr.right - mr.left));
                        rpa::ui::SetCtrlTextUtf8(st->edit_h, std::to_string(mr.bottom - mr.top));
                        ::InvalidateRect(hwnd, nullptr, FALSE);
                        return 0;
                    }
                }
            }
            break;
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
            if (id == IDC_BTN_PICK_REGION) {
                RECT r{};
                if (rpa::ui::PickScreenRect(hwnd, r)) {
                    rpa::ui::SetCtrlTextUtf8(st->edit_x, std::to_string(r.left));
                    rpa::ui::SetCtrlTextUtf8(st->edit_y, std::to_string(r.top));
                    rpa::ui::SetCtrlTextUtf8(st->edit_w, std::to_string(r.right - r.left));
                    rpa::ui::SetCtrlTextUtf8(st->edit_h, std::to_string(r.bottom - r.top));
                    ::InvalidateRect(hwnd, nullptr, FALSE);
                }
                return 0;
            }
            if (id == IDC_COMBO_MONITOR && HIWORD(wParam) == CBN_SELCHANGE) {
                LRESULT sel = ::SendMessageW(st->cmb_mon, CB_GETCURSEL, 0, 0);
                if (sel >= 0 && static_cast<size_t>(sel) < st->monitors.size()) {
                    const auto& m = st->monitors[static_cast<size_t>(sel)];
                    if (m.is_virtual) {
                        rpa::ui::SetCtrlTextUtf8(st->edit_x, "0");
                        rpa::ui::SetCtrlTextUtf8(st->edit_y, "0");
                        rpa::ui::SetCtrlTextUtf8(st->edit_w, "0");
                        rpa::ui::SetCtrlTextUtf8(st->edit_h, "0");
                    } else {
                        rpa::ui::SetCtrlTextUtf8(st->edit_x, std::to_string(m.rect.left));
                        rpa::ui::SetCtrlTextUtf8(st->edit_y, std::to_string(m.rect.top));
                        rpa::ui::SetCtrlTextUtf8(st->edit_w, std::to_string(m.rect.right - m.rect.left));
                        rpa::ui::SetCtrlTextUtf8(st->edit_h, std::to_string(m.rect.bottom - m.rect.top));
                    }
                    ::InvalidateRect(hwnd, nullptr, FALSE);
                }
                return 0;
            }
            if (id == IDC_BTN_FULLSCREEN) {
                ::SendMessageW(st->cmb_mon, CB_SETCURSEL, 0, 0);
                rpa::ui::SetCtrlTextUtf8(st->edit_x, "0");
                rpa::ui::SetCtrlTextUtf8(st->edit_y, "0");
                rpa::ui::SetCtrlTextUtf8(st->edit_w, "0");
                rpa::ui::SetCtrlTextUtf8(st->edit_h, "0");
                ::InvalidateRect(hwnd, nullptr, FALSE);
                return 0;
            }
            if (id == IDC_BTN_TEST_CAP) {
                RunCapturePreviewTest(st);
                return 0;
            }
            if (id == IDOK) {
                st->region_x      = static_cast<int64_t>(std::strtoll(rpa::ui::GetCtrlTextUtf8(st->edit_x).c_str(), nullptr, 10));
                st->region_y      = static_cast<int64_t>(std::strtoll(rpa::ui::GetCtrlTextUtf8(st->edit_y).c_str(), nullptr, 10));
                st->region_width  = static_cast<int64_t>(std::strtoll(rpa::ui::GetCtrlTextUtf8(st->edit_w).c_str(), nullptr, 10));
                st->region_height = static_cast<int64_t>(std::strtoll(rpa::ui::GetCtrlTextUtf8(st->edit_h).c_str(), nullptr, 10));
                st->confirmed     = true;
                st->closed        = true;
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

const char* RPA_CALL CaptureUi_GetTargetModuleId(void) {
    return "core.screen.capture";
}

RpaStatus RPA_CALL CaptureUi_OpenConfigDialog(
    void*                   parent_hwnd,
    const char*             current_config_utf8,
    size_t                  current_config_len,
    const RpaUiTestContext* test_ctx,
    RpaUiResultCallback     on_result,
    void*                   user_data
) {
    try {
        CaptureDialogState state{};
        state.test_ctx = test_ctx;
        if (current_config_utf8 && current_config_len > 0) {
            rpa::JsonValue cfg;
            rpa::JsonError jerr;
            if (rpa::ParseJson(std::string_view(current_config_utf8, current_config_len), cfg, jerr) && cfg.IsObject()) {
                if (const auto* v = cfg.Find("x");      v && v->IsInt64()) state.region_x      = v->AsInt64();
                if (const auto* v = cfg.Find("y");      v && v->IsInt64()) state.region_y      = v->AsInt64();
                if (const auto* v = cfg.Find("width");  v && v->IsInt64()) state.region_width  = v->AsInt64();
                if (const auto* v = cfg.Find("height"); v && v->IsInt64()) state.region_height = v->AsInt64();
            }
        }

        const wchar_t* cls_name = L"RpaCoreCaptureUiDialog";
        WNDCLASSEXW wc{};
        if (!::GetClassInfoExW(g_hInst, cls_name, &wc)) {
            wc.cbSize        = sizeof(WNDCLASSEXW);
            wc.lpfnWndProc   = &CaptureDlgProc;
            wc.hInstance     = g_hInst;
            wc.hCursor       = ::LoadCursorW(nullptr, IDC_ARROW);
            wc.lpszClassName = cls_name;
            if (!::RegisterClassExW(&wc)) return RPA_ERR_INTERNAL;
        }

        HWND parent = static_cast<HWND>(parent_hwnd);
        if (parent && !::IsWindow(parent)) parent = nullptr;

        UINT dpi = rpa::theme::GetWindowDpi(parent);
        int win_w = rpa::theme::ScaleDip(636, dpi);
        int win_h = rpa::theme::ScaleDip(414, dpi);

        HWND hwnd = ::CreateWindowExW(
            WS_EX_DLGMODALFRAME, cls_name, L"設定 - 螢幕截圖 (core.screen.capture)",
            WS_POPUP | WS_CAPTION | WS_SYSMENU | WS_VISIBLE,
            CW_USEDEFAULT, CW_USEDEFAULT, win_w, win_h,
            parent, nullptr, g_hInst, &state
        );
        if (!hwnd) return RPA_ERR_INTERNAL;

        rpa::ui::RunModalMessageLoop(hwnd, parent, state.closed, IDC_BTN_TEST_CAP);

        if (on_result) {
            if (state.confirmed) {
                rpa::JsonValue out_cfg = rpa::JsonValue::MakeObject();
                out_cfg.Set("x", state.region_x);
                out_cfg.Set("y", state.region_y);
                out_cfg.Set("width", state.region_width);
                out_cfg.Set("height", state.region_height);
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
        if (RPA_STRUCT_CAN_WRITE(caller_size, RpaModuleUiVTable, get_target_module_id)) out_vtable->get_target_module_id = &CaptureUi_GetTargetModuleId;
        if (RPA_STRUCT_CAN_WRITE(caller_size, RpaModuleUiVTable, open_config_dialog))   out_vtable->open_config_dialog   = &CaptureUi_OpenConfigDialog;
        return RPA_OK;
    } catch (...) {
        return RPA_ERR_INTERNAL;
    }
}
