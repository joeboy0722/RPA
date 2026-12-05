#include "command_bar.h"
#include "rpa_d2d_primitives.h"
#include "rpa_dpi_utils.h"
#include "rpa_os_utils.h"
#include "rpa_theme_tokens.h"

#include <cstdio>

namespace rpa::studio {
namespace {

template <typename T>
void SafeRel(T*& p) {
    if (p) { p->Release(); p = nullptr; }
}

} /* namespace */

CommandBar::~CommandBar() {
    DiscardResources();
    SafeRel(icon_fmt_);
    SafeRel(txt_fmt_);
    SafeRel(dw_);
    SafeRel(d2d_);
}

bool CommandBar::Create(HWND parent, HINSTANCE hInst, int x, int y, int w, int h) {
    if (FAILED(::D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED, &d2d_))) return false;
    if (FAILED(::DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED, __uuidof(IDWriteFactory),
        reinterpret_cast<IUnknown**>(&dw_)))) return false;

    rpa::theme::CreateTextFormatD2D(dw_, 12.0f, DWRITE_FONT_WEIGHT_NORMAL, false, &txt_fmt_);
    if (txt_fmt_) txt_fmt_->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
    rpa::theme::CreateIconFormatD2D(dw_, 13.5f, &icon_fmt_);

    const wchar_t* cls = L"RpaStudioCommandBar";
    WNDCLASSEXW wc{};
    if (!::GetClassInfoExW(hInst, cls, &wc)) {
        wc.cbSize        = sizeof(WNDCLASSEXW);
        wc.lpfnWndProc   = &CommandBar::WndProc;
        wc.hInstance     = hInst;
        wc.hCursor       = ::LoadCursorW(nullptr, IDC_ARROW);
        wc.lpszClassName = cls;
        if (!::RegisterClassExW(&wc)) return false;
    }

    hwnd_ = ::CreateWindowExW(0, cls, L"", WS_CHILD | WS_VISIBLE, x, y, w, h, parent, nullptr, hInst, this);
    if (!hwnd_) return false;
    dpi_ = rpa::theme::GetWindowDpi(hwnd_);
    RebuildLayout();
    return true;
}

void CommandBar::Resize(int x, int y, int w, int h) {
    if (!hwnd_) return;
    dpi_ = rpa::theme::GetWindowDpi(hwnd_);
    ::MoveWindow(hwnd_, x, y, w, h, TRUE);
    if (rt_) {
        rt_->SetDpi(static_cast<float>(dpi_), static_cast<float>(dpi_));
        rt_->Resize(D2D1::SizeU(static_cast<UINT32>(w > 1 ? w : 1), static_cast<UINT32>(h > 1 ? h : 1)));
    }
    RebuildLayout();
    Invalidate();
}

void CommandBar::Invalidate() {
    if (hwnd_) ::InvalidateRect(hwnd_, nullptr, FALSE);
}

void CommandBar::SetState(bool is_running, bool can_undo, bool can_redo, float zoom, const std::string& status_text) {
    is_running_  = is_running;
    can_undo_    = can_undo;
    can_redo_    = can_redo;
    zoom_        = zoom;
    status_text_ = status_text;
    RebuildLayout();
    Invalidate();
}

bool CommandBar::EnsureResources() {
    if (rt_) return true;
    if (!hwnd_ || !d2d_) return false;
    RECT rc{};
    ::GetClientRect(hwnd_, &rc);
    D2D1_SIZE_U sz = D2D1::SizeU(
        static_cast<UINT32>(rc.right - rc.left > 1 ? rc.right - rc.left : 1),
        static_cast<UINT32>(rc.bottom - rc.top > 1 ? rc.bottom - rc.top : 1)
    );
    HRESULT hr = d2d_->CreateHwndRenderTarget(
        D2D1::RenderTargetProperties(D2D1_RENDER_TARGET_TYPE_DEFAULT,
            D2D1::PixelFormat(), static_cast<float>(dpi_), static_cast<float>(dpi_)),
        D2D1::HwndRenderTargetProperties(hwnd_, sz, D2D1_PRESENT_OPTIONS_IMMEDIATELY),
        &rt_
    );
    return SUCCEEDED(hr);
}

void CommandBar::DiscardResources() {
    SafeRel(rt_);
}

void CommandBar::RebuildLayout() {
    items_.clear();
    float x = 8.0f;
    const float top = 6.0f;
    const float bot = 32.0f;

    auto add_menu = [&](CommandAction act, const wchar_t* lbl, float w) {
        items_.push_back({ act, D2D1::RectF(x, top, x + w, bot), lbl, 0, true, false, false, false });
        x += w + 2.0f;
    };
    add_menu(CommandAction::MenuFile, L"檔案", 46.0f);
    add_menu(CommandAction::MenuEdit, L"編輯", 46.0f);
    add_menu(CommandAction::MenuView, L"檢視", 46.0f);
    add_menu(CommandAction::MenuRun,  L"執行", 46.0f);

    x += 12.0f;
    auto add_btn = [&](CommandAction act, wchar_t glyph, const std::wstring& lbl, float w,
                       bool primary, bool danger, bool disabled) {
        items_.push_back({ act, D2D1::RectF(x, top, x + w, bot), lbl, glyph, false, primary, danger, disabled });
        x += w + 4.0f;
    };

    add_btn(CommandAction::Undo, rpa::theme::IconGlyph::Undo, L"", 28.0f, false, false, !can_undo_ || is_running_);
    add_btn(CommandAction::Redo, rpa::theme::IconGlyph::Redo, L"", 28.0f, false, false, !can_redo_ || is_running_);
    x += 8.0f;

    add_btn(CommandAction::Run,    rpa::theme::IconGlyph::Play, L"執行", 68.0f, !is_running_, false, is_running_);
    add_btn(CommandAction::Cancel, rpa::theme::IconGlyph::Stop, L"中止", 64.0f, false, is_running_, !is_running_);
    x += 8.0f;

    add_btn(CommandAction::FitView, rpa::theme::IconGlyph::FitView, L"全部顯示", 82.0f, false, false, false);

    wchar_t zbuf[32];
    std::swprintf(zbuf, 32, L"%d%% ▾", static_cast<int>(zoom_ * 100.0f + 0.5f));
    add_btn(CommandAction::ZoomPreset, 0, zbuf, 58.0f, false, false, false);
    x += 8.0f;

    add_btn(CommandAction::AddNote, rpa::theme::IconGlyph::Note, L"備註", 64.0f, false, false, is_running_);
    add_btn(CommandAction::ToggleVariables, rpa::theme::IconGlyph::Variable, L"變數", 64.0f, false, false, false);
}

int CommandBar::HitTest(float dip_x, float dip_y) const {
    for (size_t i = 0; i < items_.size(); ++i) {
        const auto& r = items_[i].rect;
        if (dip_x >= r.left && dip_x <= r.right && dip_y >= r.top && dip_y <= r.bottom) {
            return static_cast<int>(i);
        }
    }
    return -1;
}

void CommandBar::Render() {
    if (!EnsureResources()) return;
    RECT rc{};
    ::GetClientRect(hwnd_, &rc);
    float w = rpa::theme::UnscaleDipF(static_cast<float>(rc.right - rc.left), dpi_);
    float h = rpa::theme::UnscaleDipF(static_cast<float>(rc.bottom - rc.top), dpi_);

    rt_->BeginDraw();
    rt_->Clear(rpa::theme::kBgApp.ToD2D());

    ID2D1SolidColorBrush* br = nullptr;
    rt_->CreateSolidColorBrush(rpa::theme::kTextPrimary.ToD2D(), &br);

    for (size_t i = 0; i < items_.size(); ++i) {
        const auto& it = items_[i];
        bool hov = (static_cast<int>(i) == hover_idx_) && !it.disabled;
        bool prs = (static_cast<int>(i) == pressed_idx_) && !it.disabled;

        D2D1_ROUNDED_RECT rr = D2D1::RoundedRect(it.rect, rpa::theme::kRadiusControl, rpa::theme::kRadiusControl);
        if (it.is_primary && !it.disabled) {
            br->SetColor(prs ? rpa::theme::kAccentPressed.ToD2D()
                             : (hov ? rpa::theme::kAccentHover.ToD2D() : rpa::theme::kAccent.ToD2D()));
            rt_->FillRoundedRectangle(rr, br);
        } else if (it.is_danger && !it.disabled) {
            br->SetColor(rpa::theme::kStateError.ToD2D());
            rt_->FillRoundedRectangle(rr, br);
        } else if (prs) {
            br->SetColor(rpa::theme::kSurfaceActive.ToD2D());
            rt_->FillRoundedRectangle(rr, br);
        } else if (hov) {
            br->SetColor(rpa::theme::kSurfaceHover.ToD2D());
            rt_->FillRoundedRectangle(rr, br);
        }

        D2D1_COLOR_F fg = it.disabled
            ? rpa::theme::kTextDisabled.ToD2D()
            : ((it.is_primary || it.is_danger) ? D2D1::ColorF(1, 1, 1) : rpa::theme::kTextPrimary.ToD2D());
        br->SetColor(fg);

        if (it.glyph != 0 && it.label.empty()) {
            if (icon_fmt_) rt_->DrawTextW(&it.glyph, 1, icon_fmt_, it.rect, br);
        } else if (it.glyph != 0) {
            D2D1_RECT_F ir{ it.rect.left + 6.0f, it.rect.top, it.rect.left + 22.0f, it.rect.bottom };
            if (icon_fmt_) rt_->DrawTextW(&it.glyph, 1, icon_fmt_, ir, br);
            if (txt_fmt_) {
                txt_fmt_->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_LEADING);
                D2D1_RECT_F tr{ it.rect.left + 25.0f, it.rect.top, it.rect.right - 6.0f, it.rect.bottom };
                rt_->DrawTextW(it.label.c_str(), static_cast<UINT32>(it.label.size()), txt_fmt_, tr, br);
            }
        } else if (txt_fmt_) {
            txt_fmt_->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_CENTER);
            rt_->DrawTextW(it.label.c_str(), static_cast<UINT32>(it.label.size()), txt_fmt_, it.rect, br);
        }
    }

    /* 右側執行狀態膠囊 */
    if (w > 720.0f) {
        std::wstring ws = rpa::Utf8ToWide(status_text_);
        D2D1_RECT_F pill{ w - 150.0f, 8.0f, w - 12.0f, h - 8.0f };
        D2D1_COLOR_F pill_bg = is_running_
            ? rpa::theme::kStateRunning.WithAlpha(0x36).ToD2D()
            : rpa::theme::kSurfaceNode.ToD2D();
        D2D1_COLOR_F pill_fg = is_running_
            ? rpa::theme::kStateRunning.ToD2D()
            : rpa::theme::kTextSecondary.ToD2D();
        if (txt_fmt_) {
            txt_fmt_->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_CENTER);
            rpa::theme::DrawStatusBadge(rt_, br, txt_fmt_, pill, ws.c_str(), pill_bg, pill_fg);
        }
    }

    /* 底部分隔線 */
    br->SetColor(rpa::theme::kBorderSubtle.ToD2D());
    rt_->DrawLine(D2D1::Point2F(0, h - 0.5f), D2D1::Point2F(w, h - 0.5f), br, 1.0f);

    SafeRel(br);
    if (rt_->EndDraw() == D2DERR_RECREATE_TARGET) DiscardResources();
}

LRESULT CALLBACK CommandBar::WndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    auto* self = reinterpret_cast<CommandBar*>(::GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    if (msg == WM_CREATE) {
        auto* cs = reinterpret_cast<CREATESTRUCTW*>(lParam);
        self = static_cast<CommandBar*>(cs->lpCreateParams);
        ::SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
    }
    return self ? self->HandleMessage(msg, wParam, lParam) : ::DefWindowProcW(hwnd, msg, wParam, lParam);
}

LRESULT CommandBar::HandleMessage(UINT msg, WPARAM wParam, LPARAM lParam) {
    switch (msg) {
        case WM_PAINT: {
            PAINTSTRUCT ps{};
            ::BeginPaint(hwnd_, &ps);
            Render();
            ::EndPaint(hwnd_, &ps);
            return 0;
        }
        case WM_MOUSEMOVE: {
            if (!tracking_) {
                TRACKMOUSEEVENT tme{ sizeof(TRACKMOUSEEVENT), TME_LEAVE, hwnd_, 0 };
                ::TrackMouseEvent(&tme);
                tracking_ = true;
            }
            float dx = rpa::theme::UnscaleDipF(static_cast<float>(static_cast<short>(LOWORD(lParam))), dpi_);
            float dy = rpa::theme::UnscaleDipF(static_cast<float>(static_cast<short>(HIWORD(lParam))), dpi_);
            int idx = HitTest(dx, dy);
            if (idx != hover_idx_) {
                hover_idx_ = idx;
                Invalidate();
            }
            return 0;
        }
        case WM_MOUSELEAVE:
            tracking_ = false;
            hover_idx_ = -1;
            pressed_idx_ = -1;
            Invalidate();
            return 0;
        case WM_LBUTTONDOWN: {
            float dx = rpa::theme::UnscaleDipF(static_cast<float>(static_cast<short>(LOWORD(lParam))), dpi_);
            float dy = rpa::theme::UnscaleDipF(static_cast<float>(static_cast<short>(HIWORD(lParam))), dpi_);
            int idx = HitTest(dx, dy);
            if (idx >= 0 && !items_[static_cast<size_t>(idx)].disabled) {
                pressed_idx_ = idx;
                ::SetCapture(hwnd_);
                Invalidate();
            }
            return 0;
        }
        case WM_LBUTTONUP: {
            if (pressed_idx_ >= 0) {
                ::ReleaseCapture();
                float dx = rpa::theme::UnscaleDipF(static_cast<float>(static_cast<short>(LOWORD(lParam))), dpi_);
                float dy = rpa::theme::UnscaleDipF(static_cast<float>(static_cast<short>(HIWORD(lParam))), dpi_);
                int idx = HitTest(dx, dy);
                int act_idx = pressed_idx_;
                pressed_idx_ = -1;
                Invalidate();
                if (idx == act_idx && on_action_) {
                    const auto& it = items_[static_cast<size_t>(act_idx)];
                    if (!it.disabled) {
                        POINT pt{
                            rpa::theme::ScaleDip(static_cast<int>(it.rect.left), dpi_),
                            rpa::theme::ScaleDip(static_cast<int>(it.rect.bottom), dpi_)
                        };
                        ::ClientToScreen(hwnd_, &pt);
                        RECT sr{ pt.x, pt.y, pt.x + rpa::theme::ScaleDip(static_cast<int>(it.rect.right - it.rect.left), dpi_), pt.y };
                        on_action_(it.action, sr);
                    }
                }
            }
            return 0;
        }
    }
    return ::DefWindowProcW(hwnd_, msg, wParam, lParam);
}

} /* namespace rpa::studio */
