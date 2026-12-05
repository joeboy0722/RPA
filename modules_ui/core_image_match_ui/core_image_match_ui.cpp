/*
 * core_image_match_ui.cpp — core.vision.template_match 功能模塊專屬 UI DLL (core.image_match.ui.dll)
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
#include <commctrl.h>
#include <commdlg.h>
#pragma comment(lib, "comctl32.lib")

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

namespace {

HINSTANCE g_hInst = nullptr;

enum {
    IDC_EDIT_TPL_PATH   = 6001,
    IDC_BTN_BROWSE_TPL  = 6002,
    IDC_BTN_SNIP_TPL    = 6003,
    IDC_EDIT_THRESHOLD  = 6004,
    IDC_EDIT_STEP       = 6005,
    IDC_EDIT_ROI_X      = 6006,
    IDC_EDIT_ROI_Y      = 6007,
    IDC_EDIT_ROI_W      = 6008,
    IDC_EDIT_ROI_H      = 6009,
    IDC_BTN_PICK_ROI    = 6010,
    IDC_BTN_FULL_ROI    = 6011,
    IDC_BTN_TEST_MATCH  = 6012,
    IDC_STATIC_RESULT   = 6013,
    IDC_SLIDER_THRESH   = 6014
};

struct MatchDialogState {
    std::string             template_path;
    double                  threshold  = 0.90;
    int64_t                 step       = 1;
    int64_t                 roi_x      = 0;
    int64_t                 roi_y      = 0;
    int64_t                 roi_width  = 0;
    int64_t                 roi_height = 0;
    const RpaUiTestContext* test_ctx   = nullptr;
    rpa::ui::DarkDialogTheme theme;

    HWND hwnd        = nullptr;
    HWND edit_tpl    = nullptr;
    HWND edit_th     = nullptr;
    HWND slider_th   = nullptr;
    HWND edit_step   = nullptr;
    HWND edit_rx     = nullptr;
    HWND edit_ry     = nullptr;
    HWND edit_rw     = nullptr;
    HWND edit_rh     = nullptr;
    HWND lbl_result  = nullptr;

    std::vector<uint8_t> tpl_bgra;
    uint32_t             tpl_w = 0;
    uint32_t             tpl_h = 0;

    std::vector<uint8_t> res_bgra;
    uint32_t             res_w = 0;
    uint32_t             res_h = 0;
    bool                 has_match_box = false;
    bool                 has_tested    = false;
    double               last_score    = 0.0;
    RECT                 match_box{};

    bool syncing_slider = false;
    bool closed         = false;
    bool confirmed      = false;
};

void ReloadTemplatePreview(MatchDialogState* st) {
    st->tpl_bgra.clear();
    st->tpl_w = st->tpl_h = 0;
    std::string path = rpa::ui::GetCtrlTextUtf8(st->edit_tpl);
    if (!path.empty()) {
        rpa::ui::LoadBgraFromBmpFile(path, st->tpl_bgra, st->tpl_w, st->tpl_h);
    }
    ::InvalidateRect(st->hwnd, nullptr, FALSE);
}

bool CaptureRegionToVector(const RECT& r, std::vector<uint8_t>& out_px, uint32_t& out_w, uint32_t& out_h) {
    int w = r.right - r.left;
    int h = r.bottom - r.top;
    if (w <= 0 || h <= 0) return false;
    HDC hScr = ::GetDC(nullptr);
    if (!hScr) return false;
    HDC hMem = ::CreateCompatibleDC(hScr);
    BITMAPINFO bmi{};
    bmi.bmiHeader.biSize        = sizeof(BITMAPINFOHEADER);
    bmi.bmiHeader.biWidth       = w;
    bmi.bmiHeader.biHeight      = -h;
    bmi.bmiHeader.biPlanes      = 1;
    bmi.bmiHeader.biBitCount    = 32;
    bmi.bmiHeader.biCompression = BI_RGB;
    void* bits = nullptr;
    HBITMAP hBmp = ::CreateDIBSection(hScr, &bmi, DIB_RGB_COLORS, &bits, nullptr, 0);
    if (!hBmp || !bits) {
        if (hBmp) ::DeleteObject(hBmp);
        ::DeleteDC(hMem);
        ::ReleaseDC(nullptr, hScr);
        return false;
    }
    HGDIOBJ old = ::SelectObject(hMem, hBmp);
    BOOL ok = ::BitBlt(hMem, 0, 0, w, h, hScr, r.left, r.top, SRCCOPY);
    if (ok) {
        out_w = static_cast<uint32_t>(w);
        out_h = static_cast<uint32_t>(h);
        out_px.resize(static_cast<size_t>(w) * h * 4);
        std::memcpy(out_px.data(), bits, out_px.size());
    }
    ::SelectObject(hMem, old);
    ::DeleteObject(hBmp);
    ::DeleteDC(hMem);
    ::ReleaseDC(nullptr, hScr);
    return ok == TRUE;
}

void RunMatchPreviewTest(MatchDialogState* st) {
    ReloadTemplatePreview(st);
    if (st->tpl_bgra.empty()) {
        rpa::ui::SetCtrlTextUtf8(st->lbl_result, "請先選取或框選有效的 BMP 模板圖片");
        return;
    }

    int vx = ::GetSystemMetrics(SM_XVIRTUALSCREEN);
    int vy = ::GetSystemMetrics(SM_YVIRTUALSCREEN);
    int sw = ::GetSystemMetrics(SM_CXVIRTUALSCREEN);
    int sh = ::GetSystemMetrics(SM_CYVIRTUALSCREEN);
    RECT scr_rc{ vx, vy, vx + sw, vy + sh };
    std::vector<uint8_t> scr_px;
    uint32_t scr_w = 0, scr_h = 0;
    if (!CaptureRegionToVector(scr_rc, scr_px, scr_w, scr_h)) {
        rpa::ui::SetCtrlTextUtf8(st->lbl_result, "目前桌面環境無法擷取測試來源圖");
        return;
    }

    rpa::JsonValue cfg = rpa::JsonValue::MakeObject();
    cfg.Set("template_path", rpa::ui::GetCtrlTextUtf8(st->edit_tpl));
    cfg.Set("threshold",  std::strtod(rpa::ui::GetCtrlTextUtf8(st->edit_th).c_str(), nullptr));
    cfg.Set("step",       static_cast<int64_t>(std::strtoll(rpa::ui::GetCtrlTextUtf8(st->edit_step).c_str(), nullptr, 10)));
    cfg.Set("roi_x",      static_cast<int64_t>(std::strtoll(rpa::ui::GetCtrlTextUtf8(st->edit_rx).c_str(), nullptr, 10)));
    cfg.Set("roi_y",      static_cast<int64_t>(std::strtoll(rpa::ui::GetCtrlTextUtf8(st->edit_ry).c_str(), nullptr, 10)));
    cfg.Set("roi_width",  static_cast<int64_t>(std::strtoll(rpa::ui::GetCtrlTextUtf8(st->edit_rw).c_str(), nullptr, 10)));
    cfg.Set("roi_height", static_cast<int64_t>(std::strtoll(rpa::ui::GetCtrlTextUtf8(st->edit_rh).c_str(), nullptr, 10)));

    RpaPortValue in_src{};
    in_src.port_id = "source_image";
    in_src.value.type_id = RPA_TYPE_IMAGE;
    in_src.value.data.as_image = { scr_w, scr_h, scr_w * 4, RPA_PIXEL_BGRA8, scr_px.data(), scr_px.size(), nullptr, nullptr, nullptr };
    RpaPortValueList in_list{ sizeof(RpaPortValueList), &in_src, 1, nullptr };

    std::string err;
    bool ok = rpa::ui::QuickExecuteModule(st->test_ctx, rpa::SerializeJson(cfg, false), &in_list, err,
        [&](const RpaPortValueList& outs, const RpaExecResult&) {
            if (outs.count >= 4 && outs.items) {
                bool found = (outs.items[0].value.data.as_bool != 0);
                double score = outs.items[3].value.data.as_float;
                RpaRect mr = outs.items[2].value.data.as_rect;
                st->res_bgra = std::move(scr_px);
                st->res_w    = scr_w;
                st->res_h    = scr_h;
                st->has_match_box = found;
                st->has_tested    = true;
                st->last_score    = score;
                st->match_box = RECT{ mr.x, mr.y, mr.x + mr.width, mr.y + mr.height };
                char msg[128];
                std::snprintf(msg, sizeof(msg), "%s · 相似度 %.3f (%d,%d)",
                    found ? "比對成功" : "未達門檻", score, mr.x, mr.y);
                rpa::ui::SetCtrlTextUtf8(st->lbl_result, msg);
                ::InvalidateRect(st->hwnd, nullptr, FALSE);
            }
        });
    if (!ok) {
        rpa::ui::SetCtrlTextUtf8(st->lbl_result, "測試失敗: " + err);
    }
}

void DrawSimilarityMeter(HDC hdc, const MatchDialogState* st, RECT rc) {
    HBRUSH bg = ::CreateSolidBrush(rpa::theme::kBgInput.ToColorRef());
    ::FillRect(hdc, &rc, bg);
    ::DeleteObject(bg);

    int w = rc.right - rc.left;
    double th = std::clamp(std::strtod(rpa::ui::GetCtrlTextUtf8(st->edit_th).c_str(), nullptr), 0.0, 1.0);

    if (st->has_tested) {
        int fill_w = static_cast<int>(std::clamp(st->last_score, 0.0, 1.0) * w);
        COLORREF col = st->has_match_box ? rpa::theme::kStateSuccess.ToColorRef() : rpa::theme::kStateError.ToColorRef();
        HBRUSH fbr = ::CreateSolidBrush(col);
        RECT fr{ rc.left, rc.top + 2, rc.left + fill_w, rc.bottom - 2 };
        ::FillRect(hdc, &fr, fbr);
        ::DeleteObject(fbr);
    }

    /* 門檻參考線 */
    int tx = rc.left + static_cast<int>(th * w);
    HPEN pen = ::CreatePen(PS_SOLID, 2, rpa::theme::kTextPrimary.ToColorRef());
    HGDIOBJ op = ::SelectObject(hdc, pen);
    ::MoveToEx(hdc, tx, rc.top, nullptr);
    ::LineTo(hdc, tx, rc.bottom);
    ::SelectObject(hdc, op);
    ::DeleteObject(pen);
}

rpa::ui::ButtonVariant VariantForId(WORD id) {
    if (id == IDOK || id == IDC_BTN_SNIP_TPL) return rpa::ui::ButtonVariant::Primary;
    return rpa::ui::ButtonVariant::Secondary;
}

LRESULT CALLBACK MatchDlgProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    auto* st = reinterpret_cast<MatchDialogState*>(::GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    switch (msg) {
        case WM_CREATE: {
            INITCOMMONCONTROLSEX icc{ sizeof(icc), ICC_BAR_CLASSES };
            ::InitCommonControlsEx(&icc);
            auto* cs = reinterpret_cast<CREATESTRUCTW*>(lParam);
            st = static_cast<MatchDialogState*>(cs->lpCreateParams);
            ::SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(st));
            st->hwnd = hwnd;
            st->theme.Init(hwnd);
            auto S = [&](int d) { return st->theme.S(d); };

            /* 左欄 Card 1: 模板設定 */
            ::CreateWindowExW(0, L"STATIC", L"模板 (.bmp):", WS_CHILD | WS_VISIBLE | SS_CENTERIMAGE,
                S(28), S(90), S(78), S(24), hwnd, nullptr, g_hInst, nullptr);
            st->edit_tpl = ::CreateWindowExW(0, L"EDIT", L"", WS_CHILD | WS_VISIBLE | WS_TABSTOP | WS_BORDER | ES_AUTOHSCROLL,
                S(110), S(90), S(238), S(24), hwnd, reinterpret_cast<HMENU>(static_cast<UINT_PTR>(IDC_EDIT_TPL_PATH)), g_hInst, nullptr);
            ::CreateWindowExW(0, L"BUTTON", L"瀏覽…", WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_OWNERDRAW,
                S(28), S(122), S(78), S(26), hwnd, reinterpret_cast<HMENU>(static_cast<UINT_PTR>(IDC_BTN_BROWSE_TPL)), g_hInst, nullptr);
            ::CreateWindowExW(0, L"BUTTON", L"▭ 框選擷取模板…", WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_OWNERDRAW,
                S(112), S(122), S(136), S(26), hwnd, reinterpret_cast<HMENU>(static_cast<UINT_PTR>(IDC_BTN_SNIP_TPL)), g_hInst, nullptr);

            /* 左欄 Card 2: 比對門檻與步長 */
            ::CreateWindowExW(0, L"STATIC", L"相似度門檻:", WS_CHILD | WS_VISIBLE | SS_CENTERIMAGE,
                S(28), S(238), S(82), S(24), hwnd, nullptr, g_hInst, nullptr);
            st->slider_th = ::CreateWindowExW(0, TRACKBAR_CLASSW, L"",
                WS_CHILD | WS_VISIBLE | WS_TABSTOP | TBS_HORZ | TBS_NOTICKS,
                S(110), S(238), S(118), S(24), hwnd, reinterpret_cast<HMENU>(static_cast<UINT_PTR>(IDC_SLIDER_THRESH)), g_hInst, nullptr);
            ::SendMessageW(st->slider_th, TBM_SETRANGE, TRUE, MAKELPARAM(0, 100));
            st->edit_th = ::CreateWindowExW(0, L"EDIT", L"", WS_CHILD | WS_VISIBLE | WS_TABSTOP | WS_BORDER | ES_AUTOHSCROLL,
                S(232), S(238), S(52), S(24), hwnd, reinterpret_cast<HMENU>(static_cast<UINT_PTR>(IDC_EDIT_THRESHOLD)), g_hInst, nullptr);
            ::CreateWindowExW(0, L"STATIC", L"步長:", WS_CHILD | WS_VISIBLE | SS_CENTERIMAGE,
                S(290), S(238), S(36), S(24), hwnd, nullptr, g_hInst, nullptr);
            st->edit_step = ::CreateWindowExW(0, L"EDIT", L"", WS_CHILD | WS_VISIBLE | WS_TABSTOP | WS_BORDER | ES_AUTOHSCROLL,
                S(328), S(238), S(34), S(24), hwnd, reinterpret_cast<HMENU>(static_cast<UINT_PTR>(IDC_EDIT_STEP)), g_hInst, nullptr);

            /* 左欄 Card 3: ROI 搜尋區域 */
            ::CreateWindowExW(0, L"BUTTON", L"▭ 框選搜尋區域…", WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_OWNERDRAW,
                S(28), S(304), S(148), S(26), hwnd, reinterpret_cast<HMENU>(static_cast<UINT_PTR>(IDC_BTN_PICK_ROI)), g_hInst, nullptr);
            ::CreateWindowExW(0, L"BUTTON", L"重設為全圖", WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_OWNERDRAW,
                S(184), S(304), S(104), S(26), hwnd, reinterpret_cast<HMENU>(static_cast<UINT_PTR>(IDC_BTN_FULL_ROI)), g_hInst, nullptr);

            ::CreateWindowExW(0, L"STATIC", L"ROI (X/Y/W/H):", WS_CHILD | WS_VISIBLE | SS_CENTERIMAGE,
                S(28), S(338), S(96), S(24), hwnd, nullptr, g_hInst, nullptr);
            st->edit_rx = ::CreateWindowExW(0, L"EDIT", L"", WS_CHILD | WS_VISIBLE | WS_TABSTOP | WS_BORDER | ES_AUTOHSCROLL,
                S(126), S(338), S(54), S(24), hwnd, reinterpret_cast<HMENU>(static_cast<UINT_PTR>(IDC_EDIT_ROI_X)), g_hInst, nullptr);
            st->edit_ry = ::CreateWindowExW(0, L"EDIT", L"", WS_CHILD | WS_VISIBLE | WS_TABSTOP | WS_BORDER | ES_AUTOHSCROLL,
                S(184), S(338), S(54), S(24), hwnd, reinterpret_cast<HMENU>(static_cast<UINT_PTR>(IDC_EDIT_ROI_Y)), g_hInst, nullptr);
            st->edit_rw = ::CreateWindowExW(0, L"EDIT", L"", WS_CHILD | WS_VISIBLE | WS_TABSTOP | WS_BORDER | ES_AUTOHSCROLL,
                S(242), S(338), S(54), S(24), hwnd, reinterpret_cast<HMENU>(static_cast<UINT_PTR>(IDC_EDIT_ROI_W)), g_hInst, nullptr);
            st->edit_rh = ::CreateWindowExW(0, L"EDIT", L"", WS_CHILD | WS_VISIBLE | WS_TABSTOP | WS_BORDER | ES_AUTOHSCROLL,
                S(300), S(338), S(54), S(24), hwnd, reinterpret_cast<HMENU>(static_cast<UINT_PTR>(IDC_EDIT_ROI_H)), g_hInst, nullptr);

            /* 頁尾 */
            st->lbl_result = ::CreateWindowExW(0, L"STATIC", L"就緒",
                WS_CHILD | WS_VISIBLE | SS_CENTERIMAGE,
                S(16), S(402), S(360), S(26), hwnd, reinterpret_cast<HMENU>(static_cast<UINT_PTR>(IDC_STATIC_RESULT)), g_hInst, nullptr);
            ::CreateWindowExW(0, L"BUTTON", L"▶ 測試比對 (F5)", WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_OWNERDRAW,
                S(386), S(401), S(124), S(28), hwnd, reinterpret_cast<HMENU>(static_cast<UINT_PTR>(IDC_BTN_TEST_MATCH)), g_hInst, nullptr);
            ::CreateWindowExW(0, L"BUTTON", L"取消", WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_OWNERDRAW,
                S(518), S(401), S(68), S(28), hwnd, reinterpret_cast<HMENU>(static_cast<UINT_PTR>(IDCANCEL)), g_hInst, nullptr);
            ::CreateWindowExW(0, L"BUTTON", L"確定", WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_OWNERDRAW,
                S(592), S(401), S(74), S(28), hwnd, reinterpret_cast<HMENU>(static_cast<UINT_PTR>(IDOK)), g_hInst, nullptr);

            st->theme.ApplyFontToChildren(hwnd);
            HWND monos[] = { st->edit_th, st->edit_step, st->edit_rx, st->edit_ry, st->edit_rw, st->edit_rh };
            for (HWND e : monos) ::SendMessageW(e, WM_SETFONT, reinterpret_cast<WPARAM>(st->theme.FontMono()), TRUE);

            char th_buf[32];
            std::snprintf(th_buf, sizeof(th_buf), "%.2f", st->threshold);
            rpa::ui::SetCtrlTextUtf8(st->edit_tpl, st->template_path);
            rpa::ui::SetCtrlTextUtf8(st->edit_th, th_buf);
            ::SendMessageW(st->slider_th, TBM_SETPOS, TRUE, static_cast<LPARAM>(std::clamp(static_cast<int>(st->threshold * 100.0 + 0.5), 0, 100)));
            rpa::ui::SetCtrlTextUtf8(st->edit_step, std::to_string(st->step));
            rpa::ui::SetCtrlTextUtf8(st->edit_rx, std::to_string(st->roi_x));
            rpa::ui::SetCtrlTextUtf8(st->edit_ry, std::to_string(st->roi_y));
            rpa::ui::SetCtrlTextUtf8(st->edit_rw, std::to_string(st->roi_width));
            rpa::ui::SetCtrlTextUtf8(st->edit_rh, std::to_string(st->roi_height));
            ReloadTemplatePreview(st);
            return 0;
        }
        case WM_HSCROLL:
            if (st && reinterpret_cast<HWND>(lParam) == st->slider_th && !st->syncing_slider) {
                LRESULT pos = ::SendMessageW(st->slider_th, TBM_GETPOS, 0, 0);
                char buf[32];
                std::snprintf(buf, sizeof(buf), "%.2f", static_cast<double>(pos) / 100.0);
                st->syncing_slider = true;
                rpa::ui::SetCtrlTextUtf8(st->edit_th, buf);
                st->syncing_slider = false;
                ::InvalidateRect(hwnd, nullptr, FALSE);
                return 0;
            }
            break;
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
                st->theme.DrawHeader(hdc, rc.right, L"影像模板比對", L"core.vision.template_match · 在螢幕畫面尋找指定模板圖像");

                RECT c1{ S(16), S(64), S(372), S(202) };
                st->theme.DrawCard(hdc, c1, L"模板圖片");
                RECT tpl_rc{ S(258), S(122), S(358), S(190) };
                rpa::ui::DrawBgraPreview(hdc, tpl_rc,
                    st->tpl_bgra.empty() ? nullptr : st->tpl_bgra.data(), st->tpl_w, st->tpl_h);

                RECT c2{ S(16), S(210), S(372), S(272) };
                st->theme.DrawCard(hdc, c2, L"比對參數");

                RECT c3{ S(16), S(280), S(372), S(376) };
                st->theme.DrawCard(hdc, c3, L"搜尋區域 (ROI)");

                RECT cr{ S(382), S(64), rc.right - S(16), S(376) };
                st->theme.DrawCard(hdc, cr, L"比對結果預覽");
                RECT res_rc{ S(394), S(94), rc.right - S(28), S(340) };
                rpa::ui::DrawBgraPreview(hdc, res_rc,
                    st->res_bgra.empty() ? nullptr : st->res_bgra.data(), st->res_w, st->res_h,
                    st->has_match_box ? &st->match_box : nullptr);

                RECT meter_rc{ S(394), S(348), rc.right - S(28), S(364) };
                DrawSimilarityMeter(hdc, st, meter_rc);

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
            if (id == IDC_EDIT_THRESHOLD && HIWORD(wParam) == EN_CHANGE && !st->syncing_slider) {
                double th = std::clamp(std::strtod(rpa::ui::GetCtrlTextUtf8(st->edit_th).c_str(), nullptr), 0.0, 1.0);
                st->syncing_slider = true;
                ::SendMessageW(st->slider_th, TBM_SETPOS, TRUE, static_cast<LPARAM>(th * 100.0 + 0.5));
                st->syncing_slider = false;
                ::InvalidateRect(hwnd, nullptr, FALSE);
                return 0;
            }
            if (id == IDC_BTN_BROWSE_TPL) {
                wchar_t buf[MAX_PATH]{};
                OPENFILENAMEW ofn{};
                ofn.lStructSize = sizeof(OPENFILENAMEW);
                ofn.hwndOwner   = hwnd;
                ofn.lpstrFilter = L"Bitmap (*.bmp)\0*.bmp\0";
                ofn.lpstrFile   = buf;
                ofn.nMaxFile    = MAX_PATH;
                ofn.Flags       = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST;
                if (::GetOpenFileNameW(&ofn)) {
                    rpa::ui::SetCtrlTextUtf8(st->edit_tpl, rpa::WideToUtf8(buf));
                    ReloadTemplatePreview(st);
                }
                return 0;
            }
            if (id == IDC_BTN_SNIP_TPL) {
                RECT r{};
                if (rpa::ui::PickScreenRect(hwnd, r)) {
                    std::vector<uint8_t> px;
                    uint32_t w = 0, h = 0;
                    if (CaptureRegionToVector(r, px, w, h)) {
                        wchar_t save_buf[MAX_PATH] = L"template.bmp";
                        OPENFILENAMEW ofn{};
                        ofn.lStructSize = sizeof(OPENFILENAMEW);
                        ofn.hwndOwner   = hwnd;
                        ofn.lpstrFilter = L"Bitmap (*.bmp)\0*.bmp\0";
                        ofn.lpstrFile   = save_buf;
                        ofn.nMaxFile    = MAX_PATH;
                        ofn.lpstrDefExt = L"bmp";
                        ofn.Flags       = OFN_OVERWRITEPROMPT | OFN_PATHMUSTEXIST;
                        if (::GetSaveFileNameW(&ofn)) {
                            std::string p = rpa::WideToUtf8(save_buf);
                            if (rpa::ui::SaveBgraToBmpFile(p, px.data(), w, h, w * 4)) {
                                rpa::ui::SetCtrlTextUtf8(st->edit_tpl, p);
                                ReloadTemplatePreview(st);
                            }
                        }
                    }
                }
                return 0;
            }
            if (id == IDC_BTN_PICK_ROI) {
                RECT r{};
                if (rpa::ui::PickScreenRect(hwnd, r)) {
                    rpa::ui::SetCtrlTextUtf8(st->edit_rx, std::to_string(r.left));
                    rpa::ui::SetCtrlTextUtf8(st->edit_ry, std::to_string(r.top));
                    rpa::ui::SetCtrlTextUtf8(st->edit_rw, std::to_string(r.right - r.left));
                    rpa::ui::SetCtrlTextUtf8(st->edit_rh, std::to_string(r.bottom - r.top));
                }
                return 0;
            }
            if (id == IDC_BTN_FULL_ROI) {
                rpa::ui::SetCtrlTextUtf8(st->edit_rx, "0");
                rpa::ui::SetCtrlTextUtf8(st->edit_ry, "0");
                rpa::ui::SetCtrlTextUtf8(st->edit_rw, "0");
                rpa::ui::SetCtrlTextUtf8(st->edit_rh, "0");
                return 0;
            }
            if (id == IDC_BTN_TEST_MATCH) {
                RunMatchPreviewTest(st);
                return 0;
            }
            if (id == IDOK) {
                double th = std::strtod(rpa::ui::GetCtrlTextUtf8(st->edit_th).c_str(), nullptr);
                int64_t sp = std::strtoll(rpa::ui::GetCtrlTextUtf8(st->edit_step).c_str(), nullptr, 10);
                if (th < 0.0 || th > 1.0 || sp < 1 || sp > 16) {
                    rpa::ui::SetCtrlTextUtf8(st->lbl_result, "門檻須為 0.0~1.0，步長須為 1~16");
                    return 0;
                }
                st->template_path = rpa::ui::GetCtrlTextUtf8(st->edit_tpl);
                st->threshold     = th;
                st->step          = sp;
                st->roi_x         = std::strtoll(rpa::ui::GetCtrlTextUtf8(st->edit_rx).c_str(), nullptr, 10);
                st->roi_y         = std::strtoll(rpa::ui::GetCtrlTextUtf8(st->edit_ry).c_str(), nullptr, 10);
                st->roi_width     = std::strtoll(rpa::ui::GetCtrlTextUtf8(st->edit_rw).c_str(), nullptr, 10);
                st->roi_height    = std::strtoll(rpa::ui::GetCtrlTextUtf8(st->edit_rh).c_str(), nullptr, 10);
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

const char* RPA_CALL MatchUi_GetTargetModuleId(void) {
    return "core.vision.template_match";
}

RpaStatus RPA_CALL MatchUi_OpenConfigDialog(
    void*                   parent_hwnd,
    const char*             current_config_utf8,
    size_t                  current_config_len,
    const RpaUiTestContext* test_ctx,
    RpaUiResultCallback     on_result,
    void*                   user_data
) {
    try {
        MatchDialogState state{};
        state.test_ctx = test_ctx;
        if (current_config_utf8 && current_config_len > 0) {
            rpa::JsonValue cfg;
            rpa::JsonError jerr;
            if (rpa::ParseJson(std::string_view(current_config_utf8, current_config_len), cfg, jerr) && cfg.IsObject()) {
                if (const auto* v = cfg.Find("template_path"); v && v->IsString()) state.template_path = v->AsString();
                if (const auto* v = cfg.Find("threshold");     v && v->IsNumber()) state.threshold     = v->AsDouble();
                if (const auto* v = cfg.Find("step");          v && v->IsInt64())  state.step          = v->AsInt64();
                if (const auto* v = cfg.Find("roi_x");         v && v->IsInt64())  state.roi_x         = v->AsInt64();
                if (const auto* v = cfg.Find("roi_y");         v && v->IsInt64())  state.roi_y         = v->AsInt64();
                if (const auto* v = cfg.Find("roi_width");     v && v->IsInt64())  state.roi_width     = v->AsInt64();
                if (const auto* v = cfg.Find("roi_height");    v && v->IsInt64())  state.roi_height    = v->AsInt64();
            }
        }

        const wchar_t* cls_name = L"RpaCoreImageMatchUiDialog";
        WNDCLASSEXW wc{};
        if (!::GetClassInfoExW(g_hInst, cls_name, &wc)) {
            wc.cbSize        = sizeof(WNDCLASSEXW);
            wc.lpfnWndProc   = &MatchDlgProc;
            wc.hInstance     = g_hInst;
            wc.hCursor       = ::LoadCursorW(nullptr, IDC_ARROW);
            wc.lpszClassName = cls_name;
            if (!::RegisterClassExW(&wc)) return RPA_ERR_INTERNAL;
        }

        HWND parent = static_cast<HWND>(parent_hwnd);
        if (parent && !::IsWindow(parent)) parent = nullptr;

        UINT dpi = rpa::theme::GetWindowDpi(parent);
        int win_w = rpa::theme::ScaleDip(696, dpi);
        int win_h = rpa::theme::ScaleDip(482, dpi);

        HWND hwnd = ::CreateWindowExW(
            WS_EX_DLGMODALFRAME, cls_name, L"設定 - 影像模板比對 (core.vision.template_match)",
            WS_POPUP | WS_CAPTION | WS_SYSMENU | WS_VISIBLE,
            CW_USEDEFAULT, CW_USEDEFAULT, win_w, win_h,
            parent, nullptr, g_hInst, &state
        );
        if (!hwnd) return RPA_ERR_INTERNAL;

        rpa::ui::RunModalMessageLoop(hwnd, parent, state.closed, IDC_BTN_TEST_MATCH);

        if (on_result) {
            if (state.confirmed) {
                rpa::JsonValue out_cfg = rpa::JsonValue::MakeObject();
                out_cfg.Set("template_path", state.template_path);
                out_cfg.Set("threshold", state.threshold);
                out_cfg.Set("step", state.step);
                out_cfg.Set("roi_x", state.roi_x);
                out_cfg.Set("roi_y", state.roi_y);
                out_cfg.Set("roi_width", state.roi_width);
                out_cfg.Set("roi_height", state.roi_height);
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
        if (RPA_STRUCT_CAN_WRITE(caller_size, RpaModuleUiVTable, get_target_module_id)) out_vtable->get_target_module_id = &MatchUi_GetTargetModuleId;
        if (RPA_STRUCT_CAN_WRITE(caller_size, RpaModuleUiVTable, open_config_dialog))   out_vtable->open_config_dialog   = &MatchUi_OpenConfigDialog;
        return RPA_OK;
    } catch (...) {
        return RPA_ERR_INTERNAL;
    }
}
