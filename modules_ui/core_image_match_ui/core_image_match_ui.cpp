/*
 * core_image_match_ui.cpp — core.vision.template_match 功能模塊專屬 UI DLL (core.image_match.ui.dll)
 *
 * 提供：
 * 1. 框選擷取模板（螢幕框選並另存為 .bmp）與瀏覽既有模板 (.bmp) + 縮圖預覽。
 * 2. 框選搜尋區域 (ROI) 與重設為全圖搜尋。
 * 3. 手動調整 threshold、step、ROI 數值。
 * 4. 測試比對並於預覽區紅框標示匹配結果與相似度分數。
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
#include <commdlg.h>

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
    IDC_STATIC_RESULT   = 6013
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

    HWND                    hwnd       = nullptr;
    HWND                    edit_tpl   = nullptr;
    HWND                    edit_th    = nullptr;
    HWND                    edit_step  = nullptr;
    HWND                    edit_rx    = nullptr;
    HWND                    edit_ry    = nullptr;
    HWND                    edit_rw    = nullptr;
    HWND                    edit_rh    = nullptr;
    HWND                    lbl_result = nullptr;
    HFONT                   font       = nullptr;

    std::vector<uint8_t>    tpl_bgra;
    uint32_t                tpl_w = 0;
    uint32_t                tpl_h = 0;

    std::vector<uint8_t>    res_bgra;
    uint32_t                res_w = 0;
    uint32_t                res_h = 0;
    bool                    has_match_box = false;
    RECT                    match_box{};

    bool                    closed    = false;
    bool                    confirmed = false;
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

void ReloadTemplatePreview(MatchDialogState* st) {
    st->tpl_bgra.clear();
    st->tpl_w = st->tpl_h = 0;
    std::string path = GetTextUtf8(st->edit_tpl);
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
    bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bmi.bmiHeader.biWidth = w;
    bmi.bmiHeader.biHeight = -h;
    bmi.bmiHeader.biPlanes = 1;
    bmi.bmiHeader.biBitCount = 32;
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
    if (!st->test_ctx || !st->test_ctx->module_dll_path || st->test_ctx->module_dll_path[0] == '\0') {
        SetTextUtf8(st->lbl_result, "未提供功能模塊 DLL 路徑");
        return;
    }
    ReloadTemplatePreview(st);
    if (st->tpl_bgra.empty()) {
        SetTextUtf8(st->lbl_result, "請先選取或框選有效的 BMP 模板圖片");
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
        SetTextUtf8(st->lbl_result, "目前桌面環境無法擷取測試來源圖");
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
    if (vt.instance_create(mod, &inst) != RPA_OK) {
        vt.module_shutdown(mod);
        return;
    }

    rpa::JsonValue cfg = rpa::JsonValue::MakeObject();
    cfg.Set("template_path", GetTextUtf8(st->edit_tpl));
    cfg.Set("threshold",  std::strtod(GetTextUtf8(st->edit_th).c_str(), nullptr));
    cfg.Set("step",       static_cast<int64_t>(std::strtoll(GetTextUtf8(st->edit_step).c_str(), nullptr, 10)));
    cfg.Set("roi_x",      static_cast<int64_t>(std::strtoll(GetTextUtf8(st->edit_rx).c_str(), nullptr, 10)));
    cfg.Set("roi_y",      static_cast<int64_t>(std::strtoll(GetTextUtf8(st->edit_ry).c_str(), nullptr, 10)));
    cfg.Set("roi_width",  static_cast<int64_t>(std::strtoll(GetTextUtf8(st->edit_rw).c_str(), nullptr, 10)));
    cfg.Set("roi_height", static_cast<int64_t>(std::strtoll(GetTextUtf8(st->edit_rh).c_str(), nullptr, 10)));
    std::string cfg_str = rpa::SerializeJson(cfg, false);
    vt.instance_configure(inst, cfg_str.data(), cfg_str.size());

    RpaPortValue in_src{};
    in_src.port_id = "source_image";
    in_src.value.type_id = RPA_TYPE_IMAGE;
    in_src.value.data.as_image = { scr_w, scr_h, scr_w * 4, RPA_PIXEL_BGRA8, scr_px.data(), scr_px.size(), nullptr, nullptr, nullptr };
    RpaPortValueList in_list{ sizeof(RpaPortValueList), &in_src, 1, nullptr };
    RpaPortValueList out_list{ sizeof(RpaPortValueList), nullptr, 0, nullptr };
    RpaExecResult res{ sizeof(RpaExecResult), nullptr, { sizeof(RpaErrorInfo), 0, {}, {} } };

    if (vt.instance_execute(inst, nullptr, &in_list, &out_list, &res) == RPA_OK && out_list.count >= 4) {
        bool found = (out_list.items[0].value.data.as_bool != 0);
        double score = out_list.items[3].value.data.as_float;
        RpaRect mr = out_list.items[2].value.data.as_rect;
        st->res_bgra = std::move(scr_px);
        st->res_w    = scr_w;
        st->res_h    = scr_h;
        st->has_match_box = found;
        st->match_box = RECT{ mr.x, mr.y, mr.x + mr.width, mr.y + mr.height };
        char msg[128];
        std::snprintf(msg, sizeof(msg), "%s (相似度: %.3f, 位置: %d,%d)",
            found ? "比對成功" : "未達門檻", score, mr.x, mr.y);
        SetTextUtf8(st->lbl_result, msg);
        ::InvalidateRect(st->hwnd, nullptr, FALSE);
    } else {
        SetTextUtf8(st->lbl_result, std::string("測試失敗: ") + res.error_info.message);
    }

    if (vt.release_outputs && (out_list.items || out_list.internal_ctx)) vt.release_outputs(inst, &out_list);
    vt.instance_destroy(inst);
    vt.module_shutdown(mod);
}

LRESULT CALLBACK MatchDlgProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    auto* st = reinterpret_cast<MatchDialogState*>(::GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    switch (msg) {
        case WM_CREATE: {
            auto* cs = reinterpret_cast<CREATESTRUCTW*>(lParam);
            st = static_cast<MatchDialogState*>(cs->lpCreateParams);
            ::SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(st));
            st->hwnd = hwnd;
            st->font = static_cast<HFONT>(::GetStockObject(DEFAULT_GUI_FONT));

            HWND l1 = ::CreateWindowExW(0, L"STATIC", L"模板 (.bmp):", WS_CHILD | WS_VISIBLE, 16, 18, 82, 20, hwnd, nullptr, g_hInst, nullptr);
            st->edit_tpl = ::CreateWindowExW(WS_EX_CLIENTEDGE, L"EDIT", L"", WS_CHILD | WS_VISIBLE | WS_TABSTOP | ES_AUTOHSCROLL,
                100, 15, 220, 24, hwnd, reinterpret_cast<HMENU>(static_cast<UINT_PTR>(IDC_EDIT_TPL_PATH)), g_hInst, nullptr);
            HWND btn_brw = ::CreateWindowExW(0, L"BUTTON", L"瀏覽...", WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_PUSHBUTTON,
                326, 14, 65, 26, hwnd, reinterpret_cast<HMENU>(static_cast<UINT_PTR>(IDC_BTN_BROWSE_TPL)), g_hInst, nullptr);
            HWND btn_snip = ::CreateWindowExW(0, L"BUTTON", L"框選擷取模板...", WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_PUSHBUTTON,
                396, 14, 118, 26, hwnd, reinterpret_cast<HMENU>(static_cast<UINT_PTR>(IDC_BTN_SNIP_TPL)), g_hInst, nullptr);

            HWND l2 = ::CreateWindowExW(0, L"STATIC", L"門檻 (0~1):", WS_CHILD | WS_VISIBLE, 16, 52, 80, 20, hwnd, nullptr, g_hInst, nullptr);
            st->edit_th = ::CreateWindowExW(WS_EX_CLIENTEDGE, L"EDIT", L"", WS_CHILD | WS_VISIBLE | WS_TABSTOP | ES_AUTOHSCROLL,
                100, 49, 75, 24, hwnd, reinterpret_cast<HMENU>(static_cast<UINT_PTR>(IDC_EDIT_THRESHOLD)), g_hInst, nullptr);
            HWND l3 = ::CreateWindowExW(0, L"STATIC", L"步長:", WS_CHILD | WS_VISIBLE, 186, 52, 42, 20, hwnd, nullptr, g_hInst, nullptr);
            st->edit_step = ::CreateWindowExW(WS_EX_CLIENTEDGE, L"EDIT", L"", WS_CHILD | WS_VISIBLE | WS_TABSTOP | ES_AUTOHSCROLL,
                232, 49, 55, 24, hwnd, reinterpret_cast<HMENU>(static_cast<UINT_PTR>(IDC_EDIT_STEP)), g_hInst, nullptr);

            HWND btn_roi = ::CreateWindowExW(0, L"BUTTON", L"框選搜尋區域...", WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_PUSHBUTTON,
                298, 48, 120, 26, hwnd, reinterpret_cast<HMENU>(static_cast<UINT_PTR>(IDC_BTN_PICK_ROI)), g_hInst, nullptr);
            HWND btn_full = ::CreateWindowExW(0, L"BUTTON", L"全圖", WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_PUSHBUTTON,
                424, 48, 90, 26, hwnd, reinterpret_cast<HMENU>(static_cast<UINT_PTR>(IDC_BTN_FULL_ROI)), g_hInst, nullptr);

            HWND l4 = ::CreateWindowExW(0, L"STATIC", L"ROI (X/Y/W/H):", WS_CHILD | WS_VISIBLE, 16, 86, 95, 20, hwnd, nullptr, g_hInst, nullptr);
            st->edit_rx = ::CreateWindowExW(WS_EX_CLIENTEDGE, L"EDIT", L"", WS_CHILD | WS_VISIBLE | WS_TABSTOP | ES_AUTOHSCROLL,
                116, 83, 65, 24, hwnd, reinterpret_cast<HMENU>(static_cast<UINT_PTR>(IDC_EDIT_ROI_X)), g_hInst, nullptr);
            st->edit_ry = ::CreateWindowExW(WS_EX_CLIENTEDGE, L"EDIT", L"", WS_CHILD | WS_VISIBLE | WS_TABSTOP | ES_AUTOHSCROLL,
                186, 83, 65, 24, hwnd, reinterpret_cast<HMENU>(static_cast<UINT_PTR>(IDC_EDIT_ROI_Y)), g_hInst, nullptr);
            st->edit_rw = ::CreateWindowExW(WS_EX_CLIENTEDGE, L"EDIT", L"", WS_CHILD | WS_VISIBLE | WS_TABSTOP | ES_AUTOHSCROLL,
                256, 83, 65, 24, hwnd, reinterpret_cast<HMENU>(static_cast<UINT_PTR>(IDC_EDIT_ROI_W)), g_hInst, nullptr);
            st->edit_rh = ::CreateWindowExW(WS_EX_CLIENTEDGE, L"EDIT", L"", WS_CHILD | WS_VISIBLE | WS_TABSTOP | ES_AUTOHSCROLL,
                326, 83, 65, 24, hwnd, reinterpret_cast<HMENU>(static_cast<UINT_PTR>(IDC_EDIT_ROI_H)), g_hInst, nullptr);

            HWND btn_test = ::CreateWindowExW(0, L"BUTTON", L"測試比對並預覽", WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_PUSHBUTTON,
                16, 118, 130, 28, hwnd, reinterpret_cast<HMENU>(static_cast<UINT_PTR>(IDC_BTN_TEST_MATCH)), g_hInst, nullptr);
            st->lbl_result = ::CreateWindowExW(0, L"STATIC", L"就緒", WS_CHILD | WS_VISIBLE,
                156, 122, 358, 24, hwnd, reinterpret_cast<HMENU>(static_cast<UINT_PTR>(IDC_STATIC_RESULT)), g_hInst, nullptr);

            HWND btn_ok = ::CreateWindowExW(0, L"BUTTON", L"確定", WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_DEFPUSHBUTTON,
                340, 340, 82, 28, hwnd, reinterpret_cast<HMENU>(static_cast<UINT_PTR>(IDOK)), g_hInst, nullptr);
            HWND btn_cancel = ::CreateWindowExW(0, L"BUTTON", L"取消", WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_PUSHBUTTON,
                432, 340, 82, 28, hwnd, reinterpret_cast<HMENU>(static_cast<UINT_PTR>(IDCANCEL)), g_hInst, nullptr);

            HWND ctrls[] = { l1, st->edit_tpl, btn_brw, btn_snip, l2, st->edit_th, l3, st->edit_step,
                             btn_roi, btn_full, l4, st->edit_rx, st->edit_ry, st->edit_rw, st->edit_rh,
                             btn_test, st->lbl_result, btn_ok, btn_cancel };
            for (HWND c : ctrls) if (c) ::SendMessageW(c, WM_SETFONT, reinterpret_cast<WPARAM>(st->font), TRUE);

            char th_buf[32];
            std::snprintf(th_buf, sizeof(th_buf), "%.2f", st->threshold);
            SetTextUtf8(st->edit_tpl, st->template_path);
            SetTextUtf8(st->edit_th, th_buf);
            SetTextUtf8(st->edit_step, std::to_string(st->step));
            SetTextUtf8(st->edit_rx, std::to_string(st->roi_x));
            SetTextUtf8(st->edit_ry, std::to_string(st->roi_y));
            SetTextUtf8(st->edit_rw, std::to_string(st->roi_width));
            SetTextUtf8(st->edit_rh, std::to_string(st->roi_height));
            ReloadTemplatePreview(st);
            return 0;
        }
        case WM_PAINT: {
            PAINTSTRUCT ps{};
            HDC hdc = ::BeginPaint(hwnd, &ps);
            if (st) {
                RECT tpl_rc{ 16, 154, 176, 326 };
                rpa::ui::DrawBgraPreview(hdc, tpl_rc,
                    st->tpl_bgra.empty() ? nullptr : st->tpl_bgra.data(),
                    st->tpl_w, st->tpl_h);

                RECT res_rc{ 186, 154, 514, 326 };
                rpa::ui::DrawBgraPreview(hdc, res_rc,
                    st->res_bgra.empty() ? nullptr : st->res_bgra.data(),
                    st->res_w, st->res_h,
                    st->has_match_box ? &st->match_box : nullptr);
            }
            ::EndPaint(hwnd, &ps);
            return 0;
        }
        case WM_COMMAND: {
            if (!st) break;
            WORD id = LOWORD(wParam);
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
                    SetTextUtf8(st->edit_tpl, rpa::WideToUtf8(buf));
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
                                SetTextUtf8(st->edit_tpl, p);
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
                    SetTextUtf8(st->edit_rx, std::to_string(r.left));
                    SetTextUtf8(st->edit_ry, std::to_string(r.top));
                    SetTextUtf8(st->edit_rw, std::to_string(r.right - r.left));
                    SetTextUtf8(st->edit_rh, std::to_string(r.bottom - r.top));
                }
                return 0;
            }
            if (id == IDC_BTN_FULL_ROI) {
                SetTextUtf8(st->edit_rx, "0");
                SetTextUtf8(st->edit_ry, "0");
                SetTextUtf8(st->edit_rw, "0");
                SetTextUtf8(st->edit_rh, "0");
                return 0;
            }
            if (id == IDC_BTN_TEST_MATCH) {
                RunMatchPreviewTest(st);
                return 0;
            }
            if (id == IDOK) {
                double th = std::strtod(GetTextUtf8(st->edit_th).c_str(), nullptr);
                int64_t sp = std::strtoll(GetTextUtf8(st->edit_step).c_str(), nullptr, 10);
                if (th < 0.0 || th > 1.0 || sp < 1 || sp > 16) {
                    SetTextUtf8(st->lbl_result, "門檻須為 0.0~1.0，步長須為 1~16");
                    return 0;
                }
                st->template_path = GetTextUtf8(st->edit_tpl);
                st->threshold     = th;
                st->step          = sp;
                st->roi_x         = std::strtoll(GetTextUtf8(st->edit_rx).c_str(), nullptr, 10);
                st->roi_y         = std::strtoll(GetTextUtf8(st->edit_ry).c_str(), nullptr, 10);
                st->roi_width     = std::strtoll(GetTextUtf8(st->edit_rw).c_str(), nullptr, 10);
                st->roi_height    = std::strtoll(GetTextUtf8(st->edit_rh).c_str(), nullptr, 10);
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
            wc.hbrBackground = reinterpret_cast<HBRUSH>(COLOR_BTNFACE + 1);
            wc.lpszClassName = cls_name;
            if (!::RegisterClassExW(&wc)) return RPA_ERR_INTERNAL;
        }

        HWND parent = static_cast<HWND>(parent_hwnd);
        if (parent && !::IsWindow(parent)) parent = nullptr;

        HWND hwnd = ::CreateWindowExW(
            WS_EX_DLGMODALFRAME, cls_name, L"設定 - 影像模板比對 (core.vision.template_match)",
            WS_POPUP | WS_CAPTION | WS_SYSMENU | WS_VISIBLE,
            CW_USEDEFAULT, CW_USEDEFAULT, 546, 422,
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
