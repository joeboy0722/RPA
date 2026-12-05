#include "rpa_ui_kit.h"
#include "rpa_dpi_utils.h"
#include "rpa_os_utils.h"
#include "rpa_theme_tokens.h"

#include <algorithm>

namespace rpa::ui {

DarkDialogTheme::~DarkDialogTheme() {
    Dispose();
}

void DarkDialogTheme::Dispose() {
    if (font_ui_)    { ::DeleteObject(font_ui_);    font_ui_    = nullptr; }
    if (font_bold_)  { ::DeleteObject(font_bold_);  font_bold_  = nullptr; }
    if (font_title_) { ::DeleteObject(font_title_); font_title_ = nullptr; }
    if (font_mono_)  { ::DeleteObject(font_mono_);  font_mono_  = nullptr; }
    if (font_icon_)  { ::DeleteObject(font_icon_);  font_icon_  = nullptr; }
    if (br_app_)     { ::DeleteObject(br_app_);     br_app_     = nullptr; }
    if (br_panel_)   { ::DeleteObject(br_panel_);   br_panel_   = nullptr; }
    if (br_input_)   { ::DeleteObject(br_input_);   br_input_   = nullptr; }
}

void DarkDialogTheme::Init(HWND hwnd) {
    Dispose();
    dpi_ = rpa::theme::GetWindowDpi(hwnd);
    rpa::theme::ApplyImmersiveDarkTitleBar(hwnd);
    br_app_   = ::CreateSolidBrush(rpa::theme::kBgApp.ToColorRef());
    br_panel_ = ::CreateSolidBrush(rpa::theme::kBgPanel.ToColorRef());
    br_input_ = ::CreateSolidBrush(rpa::theme::kBgInput.ToColorRef());
    UpdateDpi(hwnd, dpi_);
}

void DarkDialogTheme::UpdateDpi(HWND /*hwnd*/, UINT new_dpi) {
    dpi_ = (new_dpi >= 72) ? new_dpi : 96;
    if (font_ui_)    ::DeleteObject(font_ui_);
    if (font_bold_)  ::DeleteObject(font_bold_);
    if (font_title_) ::DeleteObject(font_title_);
    if (font_mono_)  ::DeleteObject(font_mono_);
    if (font_icon_)  ::DeleteObject(font_icon_);
    font_ui_    = rpa::theme::CreateScaledUiFont(dpi_, 12.0f, FW_NORMAL, false);
    font_bold_  = rpa::theme::CreateScaledUiFont(dpi_, 12.0f, FW_SEMIBOLD, false);
    font_title_ = rpa::theme::CreateScaledUiFont(dpi_, 15.0f, FW_SEMIBOLD, false);
    font_mono_  = rpa::theme::CreateScaledUiFont(dpi_, 11.5f, FW_NORMAL, true);
    font_icon_  = rpa::theme::CreateScaledIconFont(dpi_, 12.0f);
}

int DarkDialogTheme::S(int dip) const noexcept {
    return rpa::theme::ScaleDip(dip, dpi_);
}

LRESULT DarkDialogTheme::HandleCtlColor(UINT msg, HDC hdc) const noexcept {
    if (!hdc) return 0;
    if (msg == WM_CTLCOLOREDIT || msg == WM_CTLCOLORLISTBOX) {
        ::SetTextColor(hdc, rpa::theme::kTextPrimary.ToColorRef());
        ::SetBkColor(hdc, rpa::theme::kBgInput.ToColorRef());
        return reinterpret_cast<LRESULT>(br_input_);
    }
    if (msg == WM_CTLCOLORSTATIC || msg == WM_CTLCOLORBTN) {
        ::SetTextColor(hdc, rpa::theme::kTextPrimary.ToColorRef());
        ::SetBkColor(hdc, rpa::theme::kBgPanel.ToColorRef());
        return reinterpret_cast<LRESULT>(br_panel_);
    }
    if (msg == WM_CTLCOLORDLG) {
        return reinterpret_cast<LRESULT>(br_app_);
    }
    return 0;
}

void DarkDialogTheme::FillDialogBackground(HDC hdc, const RECT& rc) const noexcept {
    if (br_app_) ::FillRect(hdc, &rc, br_app_);
}

void DarkDialogTheme::DrawHeader(HDC hdc, int client_w, const wchar_t* title, const wchar_t* subtitle) const noexcept {
    RECT hdr_rc{ 0, 0, client_w, S(54) };
    HBRUSH hbr = ::CreateSolidBrush(rpa::theme::kBgPanel.ToColorRef());
    ::FillRect(hdc, &hdr_rc, hbr);
    ::DeleteObject(hbr);

    HPEN pen = ::CreatePen(PS_SOLID, 1, rpa::theme::kBorderSubtle.ToColorRef());
    HGDIOBJ op = ::SelectObject(hdc, pen);
    ::MoveToEx(hdc, 0, S(54) - 1, nullptr);
    ::LineTo(hdc, client_w, S(54) - 1);
    ::SelectObject(hdc, op);
    ::DeleteObject(pen);

    ::SetBkMode(hdc, TRANSPARENT);
    if (title) {
        HGDIOBJ of = ::SelectObject(hdc, font_title_);
        ::SetTextColor(hdc, rpa::theme::kTextPrimary.ToColorRef());
        RECT tr{ S(16), S(8), client_w - S(16), S(30) };
        ::DrawTextW(hdc, title, -1, &tr, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
        ::SelectObject(hdc, of);
    }
    if (subtitle) {
        HGDIOBJ of = ::SelectObject(hdc, font_ui_);
        ::SetTextColor(hdc, rpa::theme::kTextSecondary.ToColorRef());
        RECT sr{ S(16), S(30), client_w - S(16), S(48) };
        ::DrawTextW(hdc, subtitle, -1, &sr, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
        ::SelectObject(hdc, of);
    }
}

void DarkDialogTheme::DrawCard(HDC hdc, const RECT& card_rc, const wchar_t* title) const noexcept {
    HBRUSH bg = ::CreateSolidBrush(rpa::theme::kBgPanel.ToColorRef());
    HPEN pen  = ::CreatePen(PS_SOLID, 1, rpa::theme::kBorderSubtle.ToColorRef());
    HGDIOBJ ob = ::SelectObject(hdc, bg);
    HGDIOBJ op = ::SelectObject(hdc, pen);
    ::RoundRect(hdc, card_rc.left, card_rc.top, card_rc.right, card_rc.bottom, S(6), S(6));
    ::SelectObject(hdc, op);
    ::SelectObject(hdc, ob);
    ::DeleteObject(pen);
    ::DeleteObject(bg);

    if (title && title[0] != L'\0') {
        ::SetBkMode(hdc, TRANSPARENT);
        ::SetTextColor(hdc, rpa::theme::kTextSecondary.ToColorRef());
        HGDIOBJ of = ::SelectObject(hdc, font_bold_);
        RECT tr{ card_rc.left + S(12), card_rc.top + S(8), card_rc.right - S(12), card_rc.top + S(26) };
        ::DrawTextW(hdc, title, -1, &tr, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
        ::SelectObject(hdc, of);
    }
}

void DarkDialogTheme::DrawFooter(HDC hdc, int client_w, int client_h, int footer_dip) const noexcept {
    int fh = S(footer_dip);
    RECT frc{ 0, client_h - fh, client_w, client_h };
    HBRUSH bg = ::CreateSolidBrush(rpa::theme::kBgPanel.ToColorRef());
    ::FillRect(hdc, &frc, bg);
    ::DeleteObject(bg);

    HPEN pen = ::CreatePen(PS_SOLID, 1, rpa::theme::kBorderSubtle.ToColorRef());
    HGDIOBJ op = ::SelectObject(hdc, pen);
    ::MoveToEx(hdc, 0, client_h - fh, nullptr);
    ::LineTo(hdc, client_w, client_h - fh);
    ::SelectObject(hdc, op);
    ::DeleteObject(pen);
}

void DarkDialogTheme::DrawButton(const DRAWITEMSTRUCT* dis, ButtonVariant variant) const noexcept {
    if (!dis) return;
    bool disabled = (dis->itemState & ODS_DISABLED) != 0;
    bool pressed  = (dis->itemState & ODS_SELECTED) != 0;
    bool focused  = (dis->itemState & ODS_FOCUS) != 0;

    COLORREF bg  = rpa::theme::kSurfaceNode.ToColorRef();
    COLORREF bd  = rpa::theme::kBorderDefault.ToColorRef();
    COLORREF fg  = rpa::theme::kTextPrimary.ToColorRef();

    if (variant == ButtonVariant::Primary) {
        bg = pressed ? rpa::theme::kAccentPressed.ToColorRef() : rpa::theme::kAccent.ToColorRef();
        bd = bg;
        fg = RGB(255, 255, 255);
    } else if (variant == ButtonVariant::Danger) {
        bg = rpa::theme::kStateError.ToColorRef();
        bd = bg;
        fg = RGB(255, 255, 255);
    } else if (variant == ButtonVariant::Ghost) {
        bg = pressed ? rpa::theme::kSurfaceActive.ToColorRef() : rpa::theme::kBgPanel.ToColorRef();
        bd = rpa::theme::kBorderSubtle.ToColorRef();
    } else if (pressed) {
        bg = rpa::theme::kSurfaceActive.ToColorRef();
    }

    if (disabled) {
        bg = rpa::theme::kBgInput.ToColorRef();
        bd = rpa::theme::kBorderSubtle.ToColorRef();
        fg = rpa::theme::kTextDisabled.ToColorRef();
    } else if (focused && variant != ButtonVariant::Primary) {
        bd = rpa::theme::kAccent.ToColorRef();
    }

    HBRUSH hbr = ::CreateSolidBrush(rpa::theme::kBgPanel.ToColorRef());
    ::FillRect(dis->hDC, &dis->rcItem, hbr);
    ::DeleteObject(hbr);

    HBRUSH bbr = ::CreateSolidBrush(bg);
    HPEN   pen = ::CreatePen(PS_SOLID, 1, bd);
    HGDIOBJ ob = ::SelectObject(dis->hDC, bbr);
    HGDIOBJ op = ::SelectObject(dis->hDC, pen);
    ::RoundRect(dis->hDC, dis->rcItem.left, dis->rcItem.top, dis->rcItem.right, dis->rcItem.bottom, S(5), S(5));
    ::SelectObject(dis->hDC, op);
    ::SelectObject(dis->hDC, ob);
    ::DeleteObject(pen);
    ::DeleteObject(bbr);

    wchar_t txt[128]{};
    ::GetWindowTextW(dis->hwndItem, txt, 128);
    ::SetBkMode(dis->hDC, TRANSPARENT);
    ::SetTextColor(dis->hDC, fg);
    HGDIOBJ of = ::SelectObject(dis->hDC, font_ui_);
    RECT tr = dis->rcItem;
    ::DrawTextW(dis->hDC, txt, -1, &tr, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    ::SelectObject(dis->hDC, of);
}

static BOOL CALLBACK ApplyFontEnumProc(HWND child, LPARAM lParam) {
    ::SendMessageW(child, WM_SETFONT, static_cast<WPARAM>(lParam), TRUE);
    return TRUE;
}

void DarkDialogTheme::ApplyFontToChildren(HWND hwnd) const noexcept {
    if (hwnd && font_ui_) {
        ::EnumChildWindows(hwnd, &ApplyFontEnumProc, reinterpret_cast<LPARAM>(font_ui_));
    }
}

void RunModalMessageLoop(HWND hwnd, HWND parent, const bool& closed_flag, UINT test_btn_id) {
    if (parent) ::EnableWindow(parent, FALSE);
    MSG msg{};
    while (!closed_flag && ::GetMessageW(&msg, nullptr, 0, 0) > 0) {
        if (msg.message == WM_KEYDOWN) {
            if (msg.wParam == VK_ESCAPE) {
                ::PostMessageW(hwnd, WM_COMMAND, MAKEWPARAM(IDCANCEL, BN_CLICKED), 0);
                continue;
            }
            if (msg.wParam == VK_F5 && test_btn_id != 0) {
                ::PostMessageW(hwnd, WM_COMMAND, MAKEWPARAM(test_btn_id, BN_CLICKED), 0);
                continue;
            }
        }
        if (!::IsDialogMessageW(hwnd, &msg)) {
            ::TranslateMessage(&msg);
            ::DispatchMessageW(&msg);
        }
    }
    if (parent) {
        ::EnableWindow(parent, TRUE);
        ::SetForegroundWindow(parent);
    }
}

std::string GetCtrlTextUtf8(HWND ctrl) {
    int len = ::GetWindowTextLengthW(ctrl);
    if (len <= 0) return {};
    std::wstring w(static_cast<size_t>(len + 1), L'\0');
    int got = ::GetWindowTextW(ctrl, w.data(), len + 1);
    w.resize(static_cast<size_t>(got > 0 ? got : 0));
    return rpa::WideToUtf8(w);
}

void SetCtrlTextUtf8(HWND ctrl, const std::string& utf8) {
    std::wstring w = rpa::Utf8ToWide(utf8);
    ::SetWindowTextW(ctrl, w.c_str());
}

bool QuickExecuteModule(
    const RpaUiTestContext* test_ctx,
    const std::string&      config_json,
    const RpaPortValueList* inputs,
    std::string&            out_error,
    const std::function<void(const RpaPortValueList& outputs, const RpaExecResult& res)>& on_outputs
) {
    if (!test_ctx || !test_ctx->module_dll_path || test_ctx->module_dll_path[0] == '\0') {
        out_error = "未提供功能模塊 DLL 路徑";
        return false;
    }

    rpa::SafeLibrary lib;
    if (!lib.Load(test_ctx->module_dll_path, &out_error)) {
        return false;
    }
    auto qfn = lib.GetSymbol<PFN_RpaModule_QueryInterface>(RPA_MODULE_QUERY_INTERFACE_SYMBOL);
    RpaModuleVTable vt{};
    vt.struct_size = sizeof(RpaModuleVTable);
    if (!qfn || qfn(RPA_ABI_VERSION_CURRENT, &vt) != RPA_OK) {
        out_error = "模塊 ABI 查詢失敗";
        return false;
    }

    RpaHostContext host{ sizeof(RpaHostContext), RPA_ABI_VERSION_CURRENT, nullptr, nullptr };
    RpaModuleHandle mod = nullptr;
    if (vt.module_init(&host, &mod) != RPA_OK || !mod) {
        out_error = "模塊初始化失敗";
        return false;
    }

    RpaInstanceHandle inst = nullptr;
    if (vt.instance_create(mod, &inst) != RPA_OK || !inst) {
        vt.module_shutdown(mod);
        out_error = "建立實例失敗";
        return false;
    }

    RpaStatus st = vt.instance_configure(inst, config_json.data(), config_json.size());
    if (st != RPA_OK) {
        out_error = "參數組態無效 (code=" + std::to_string(st) + ")";
        vt.instance_destroy(inst);
        vt.module_shutdown(mod);
        return false;
    }

    RpaPortValueList empty_in{ sizeof(RpaPortValueList), nullptr, 0, nullptr };
    RpaPortValueList out_list{ sizeof(RpaPortValueList), nullptr, 0, nullptr };
    RpaExecResult    res{ sizeof(RpaExecResult), nullptr, { sizeof(RpaErrorInfo), 0, {}, {} } };

    st = vt.instance_execute(inst, nullptr, inputs ? inputs : &empty_in, &out_list, &res);
    if (st == RPA_OK) {
        if (on_outputs) on_outputs(out_list, res);
    } else {
        out_error = res.error_info.message[0] != '\0'
            ? std::string(res.error_info.message)
            : ("執行失敗 (code=" + std::to_string(st) + ")");
    }

    if (vt.release_outputs && (out_list.items || out_list.internal_ctx)) {
        vt.release_outputs(inst, &out_list);
    }
    vt.instance_destroy(inst);
    vt.module_shutdown(mod);
    return st == RPA_OK;
}

} /* namespace rpa::ui */
