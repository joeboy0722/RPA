#include "output_panel.h"
#include "rpa_d2d_primitives.h"
#include "rpa_dpi_utils.h"
#include "rpa_os_utils.h"
#include "rpa_theme_tokens.h"

#include <algorithm>
#include <cstdio>

namespace rpa::studio {
namespace {

constexpr float kTabBarH = 28.0f;
constexpr float kEntryH  = 22.0f;

template <typename T>
void SafeRel(T*& p) {
    if (p) { p->Release(); p = nullptr; }
}

std::string CurrentTimeStr() {
    SYSTEMTIME st{};
    ::GetLocalTime(&st);
    char buf[24];
    std::snprintf(buf, sizeof(buf), "%02u:%02u:%02u.%03u",
                  st.wHour, st.wMinute, st.wSecond, st.wMilliseconds);
    return buf;
}

} /* namespace */

OutputPanel::~OutputPanel() {
    DiscardResources();
    SafeRel(fmt_icon_);
    SafeRel(fmt_mono_);
    SafeRel(fmt_hdr_);
    SafeRel(dw_);
    SafeRel(d2d_);
}

bool OutputPanel::Create(HWND parent, HINSTANCE hInst, int x, int y, int w, int h) {
    if (FAILED(::D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED, &d2d_))) return false;
    if (FAILED(::DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED, __uuidof(IDWriteFactory),
        reinterpret_cast<IUnknown**>(&dw_)))) return false;

    rpa::theme::CreateTextFormatD2D(dw_, 12.0f, DWRITE_FONT_WEIGHT_SEMI_BOLD, false, &fmt_hdr_);
    if (fmt_hdr_) fmt_hdr_->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
    rpa::theme::CreateTextFormatD2D(dw_, 11.5f, DWRITE_FONT_WEIGHT_NORMAL, true, &fmt_mono_);
    if (fmt_mono_) fmt_mono_->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
    rpa::theme::CreateIconFormatD2D(dw_, 12.0f, &fmt_icon_);

    const wchar_t* cls = L"RpaStudioOutputPanel";
    WNDCLASSEXW wc{};
    if (!::GetClassInfoExW(hInst, cls, &wc)) {
        wc.cbSize        = sizeof(WNDCLASSEXW);
        wc.lpfnWndProc   = &OutputPanel::WndProc;
        wc.hInstance     = hInst;
        wc.hCursor       = ::LoadCursorW(nullptr, IDC_ARROW);
        wc.lpszClassName = cls;
        if (!::RegisterClassExW(&wc)) return false;
    }

    hwnd_ = ::CreateWindowExW(0, cls, L"", WS_CHILD | WS_VISIBLE, x, y, w, h, parent, nullptr, hInst, this);
    if (!hwnd_) return false;
    dpi_ = rpa::theme::GetWindowDpi(hwnd_);
    return true;
}

void OutputPanel::Resize(int x, int y, int w, int h) {
    if (!hwnd_) return;
    dpi_ = rpa::theme::GetWindowDpi(hwnd_);
    ::MoveWindow(hwnd_, x, y, w, h, TRUE);
    if (rt_) {
        rt_->SetDpi(static_cast<float>(dpi_), static_cast<float>(dpi_));
        rt_->Resize(D2D1::SizeU(static_cast<UINT32>(w > 1 ? w : 1), static_cast<UINT32>(h > 1 ? h : 1)));
    }
    Invalidate();
}

void OutputPanel::Invalidate() {
    if (hwnd_) ::InvalidateRect(hwnd_, nullptr, FALSE);
}

void OutputPanel::AppendLog(OutputSeverity sev, const std::string& node_id, const std::string& msg) {
    logs_.push_back({ CurrentTimeStr(), sev, node_id, msg });
    if (logs_.size() > 500) logs_.erase(logs_.begin());
    /* 自動捲動至最底 */
    RECT rc{};
    if (hwnd_ && ::GetClientRect(hwnd_, &rc)) {
        float h = rpa::theme::UnscaleDipF(static_cast<float>(rc.bottom - rc.top), dpi_);
        float list_h = std::max(0.0f, h - kTabBarH);
        float content_h = static_cast<float>(logs_.size()) * kEntryH;
        if (!show_problems_) {
            scroll_y_ = std::max(0.0f, content_h - list_h);
        }
    }
    Invalidate();
}

void OutputPanel::ClearLogs() {
    logs_.clear();
    if (!show_problems_) scroll_y_ = 0.0f;
    Invalidate();
}

void OutputPanel::SetProblems(std::vector<OutputEntry> problems) {
    problems_ = std::move(problems);
    if (show_problems_) scroll_y_ = 0.0f;
    Invalidate();
}

void OutputPanel::ClearProblems() {
    problems_.clear();
    if (show_problems_) scroll_y_ = 0.0f;
    Invalidate();
}

void OutputPanel::SwitchToProblemsTab() {
    show_problems_ = true;
    scroll_y_ = 0.0f;
    if (collapsed_) SetCollapsed(false);
    Invalidate();
}

void OutputPanel::SwitchToOutputTab() {
    show_problems_ = false;
    scroll_y_ = 0.0f;
    Invalidate();
}

void OutputPanel::SetCollapsed(bool c) {
    collapsed_ = c;
    if (on_collapse_) on_collapse_(collapsed_);
    Invalidate();
}

bool OutputPanel::EnsureResources() {
    if (rt_) return true;
    if (!hwnd_ || !d2d_) return false;
    RECT rc{};
    ::GetClientRect(hwnd_, &rc);
    D2D1_SIZE_U sz = D2D1::SizeU(
        static_cast<UINT32>(rc.right - rc.left > 1 ? rc.right - rc.left : 1),
        static_cast<UINT32>(rc.bottom - rc.top > 1 ? rc.bottom - rc.top : 1)
    );
    return SUCCEEDED(d2d_->CreateHwndRenderTarget(
        D2D1::RenderTargetProperties(D2D1_RENDER_TARGET_TYPE_DEFAULT,
            D2D1::PixelFormat(), static_cast<float>(dpi_), static_cast<float>(dpi_)),
        D2D1::HwndRenderTargetProperties(hwnd_, sz),
        &rt_
    ));
}

void OutputPanel::DiscardResources() {
    SafeRel(rt_);
}

void OutputPanel::Render() {
    if (!EnsureResources()) return;
    RECT rc{};
    ::GetClientRect(hwnd_, &rc);
    float w = rpa::theme::UnscaleDipF(static_cast<float>(rc.right - rc.left), dpi_);
    float h = rpa::theme::UnscaleDipF(static_cast<float>(rc.bottom - rc.top), dpi_);

    rt_->BeginDraw();
    rt_->Clear(rpa::theme::kBgPanel.ToD2D());

    ID2D1SolidColorBrush* br = nullptr;
    rt_->CreateSolidColorBrush(rpa::theme::kBorderSubtle.ToD2D(), &br);

    /* 頂部分隔線 */
    rt_->DrawLine(D2D1::Point2F(0, 0.5f), D2D1::Point2F(w, 0.5f), br, 1.0f);

    /* 頁籤：「輸出」與「問題 (N)」 */
    if (fmt_hdr_) {
        fmt_hdr_->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_CENTER);

        br->SetColor(!show_problems_ ? rpa::theme::kTextPrimary.ToD2D() : rpa::theme::kTextSecondary.ToD2D());
        rt_->DrawTextW(L"輸出", 2, fmt_hdr_, D2D1::RectF(10.0f, 0, 62.0f, kTabBarH), br);
        if (!show_problems_) {
            br->SetColor(rpa::theme::kAccent.ToD2D());
            rt_->FillRectangle(D2D1::RectF(14.0f, kTabBarH - 2.0f, 58.0f, kTabBarH), br);
        }

        std::wstring prob_lbl = problems_.empty()
            ? L"問題"
            : rpa::Utf8ToWide("問題 (" + std::to_string(problems_.size()) + ")");
        br->SetColor(show_problems_ ? rpa::theme::kTextPrimary.ToD2D() : rpa::theme::kTextSecondary.ToD2D());
        rt_->DrawTextW(prob_lbl.c_str(), static_cast<UINT32>(prob_lbl.size()), fmt_hdr_,
                       D2D1::RectF(68.0f, 0, 148.0f, kTabBarH), br);
        if (show_problems_) {
            br->SetColor(rpa::theme::kAccent.ToD2D());
            rt_->FillRectangle(D2D1::RectF(72.0f, kTabBarH - 2.0f, 144.0f, kTabBarH), br);
        }
    }

    /* 右側工具按鈕：「清除」與「收合/展開」 */
    if (fmt_icon_) {
        br->SetColor(rpa::theme::kTextSecondary.ToD2D());
        wchar_t clr = rpa::theme::IconGlyph::Clear;
        rt_->DrawTextW(&clr, 1, fmt_icon_, D2D1::RectF(w - 56.0f, 0, w - 32.0f, kTabBarH), br);
        wchar_t tog = collapsed_ ? rpa::theme::IconGlyph::ChevronRight : rpa::theme::IconGlyph::ChevronDown;
        rt_->DrawTextW(&tog, 1, fmt_icon_, D2D1::RectF(w - 30.0f, 0, w - 6.0f, kTabBarH), br);
    }

    if (!collapsed_ && h > kTabBarH + 4.0f) {
        br->SetColor(rpa::theme::kBorderSubtle.ToD2D());
        rt_->DrawLine(D2D1::Point2F(0, kTabBarH + 0.5f), D2D1::Point2F(w, kTabBarH + 0.5f), br, 1.0f);

        const auto& list = show_problems_ ? problems_ : logs_;
        float list_h = h - kTabBarH;
        float max_scroll = std::max(0.0f, static_cast<float>(list.size()) * kEntryH - list_h);
        if (scroll_y_ > max_scroll) scroll_y_ = max_scroll;
        if (scroll_y_ < 0.0f) scroll_y_ = 0.0f;

        rt_->PushAxisAlignedClip(D2D1::RectF(0, kTabBarH + 1.0f, w, h), D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);
        for (size_t i = 0; i < list.size(); ++i) {
            float ry = kTabBarH + 2.0f + static_cast<float>(i) * kEntryH - scroll_y_;
            if (ry + kEntryH < kTabBarH || ry > h) continue;
            const auto& e = list[i];

            D2D1_COLOR_F col = rpa::theme::kTextPrimary.ToD2D();
            wchar_t glyph = rpa::theme::IconGlyph::Info;
            if (e.severity == OutputSeverity::Success) {
                col = rpa::theme::kStateSuccess.ToD2D();
                glyph = rpa::theme::IconGlyph::Check;
            } else if (e.severity == OutputSeverity::Warning) {
                col = rpa::theme::kStateWarning.ToD2D();
                glyph = rpa::theme::IconGlyph::Warning;
            } else if (e.severity == OutputSeverity::Error) {
                col = rpa::theme::kStateError.ToD2D();
                glyph = rpa::theme::IconGlyph::Error;
            }

            if (fmt_icon_) {
                br->SetColor(col);
                rt_->DrawTextW(&glyph, 1, fmt_icon_, D2D1::RectF(10.0f, ry, 28.0f, ry + kEntryH), br);
            }
            if (fmt_mono_) {
                std::string line = e.timestamp;
                if (!e.node_id.empty()) line += "  [" + e.node_id + "]";
                line += "  " + e.message;
                std::wstring wl = rpa::Utf8ToWide(line);
                br->SetColor(e.severity == OutputSeverity::Error ? col : rpa::theme::kTextPrimary.ToD2D());
                fmt_mono_->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_LEADING);
                rt_->DrawTextW(wl.c_str(), static_cast<UINT32>(wl.size()), fmt_mono_,
                               D2D1::RectF(32.0f, ry, w - 12.0f, ry + kEntryH), br);
            }
        }
        rt_->PopAxisAlignedClip();
    }

    SafeRel(br);
    if (rt_->EndDraw() == D2DERR_RECREATE_TARGET) DiscardResources();
}

LRESULT CALLBACK OutputPanel::WndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    auto* self = reinterpret_cast<OutputPanel*>(::GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    if (msg == WM_CREATE) {
        auto* cs = reinterpret_cast<CREATESTRUCTW*>(lParam);
        self = static_cast<OutputPanel*>(cs->lpCreateParams);
        ::SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
    }
    return self ? self->HandleMessage(msg, wParam, lParam) : ::DefWindowProcW(hwnd, msg, wParam, lParam);
}

LRESULT OutputPanel::HandleMessage(UINT msg, WPARAM wParam, LPARAM lParam) {
    switch (msg) {
        case WM_PAINT: {
            PAINTSTRUCT ps{};
            ::BeginPaint(hwnd_, &ps);
            Render();
            ::EndPaint(hwnd_, &ps);
            return 0;
        }
        case WM_MOUSEWHEEL: {
            short delta = GET_WHEEL_DELTA_WPARAM(wParam);
            scroll_y_ -= (delta > 0 ? 32.0f : -32.0f);
            Invalidate();
            return 0;
        }
        case WM_LBUTTONDOWN: {
            RECT rc{};
            ::GetClientRect(hwnd_, &rc);
            float w = rpa::theme::UnscaleDipF(static_cast<float>(rc.right - rc.left), dpi_);
            float dx = rpa::theme::UnscaleDipF(static_cast<float>(static_cast<short>(LOWORD(lParam))), dpi_);
            float dy = rpa::theme::UnscaleDipF(static_cast<float>(static_cast<short>(HIWORD(lParam))), dpi_);
            if (dy <= kTabBarH) {
                if (dx >= 8.0f && dx <= 64.0f) {
                    SwitchToOutputTab();
                } else if (dx >= 68.0f && dx <= 152.0f) {
                    SwitchToProblemsTab();
                } else if (dx >= w - 58.0f && dx <= w - 32.0f) {
                    if (show_problems_) ClearProblems(); else ClearLogs();
                } else if (dx >= w - 32.0f) {
                    SetCollapsed(!collapsed_);
                }
                return 0;
            }
            const auto& list = show_problems_ ? problems_ : logs_;
            int idx = static_cast<int>((dy - kTabBarH - 2.0f + scroll_y_) / kEntryH);
            if (idx >= 0 && idx < static_cast<int>(list.size())) {
                const auto& nid = list[static_cast<size_t>(idx)].node_id;
                if (!nid.empty() && on_focus_node_) {
                    on_focus_node_(nid);
                }
            }
            return 0;
        }
    }
    return ::DefWindowProcW(hwnd_, msg, wParam, lParam);
}

} /* namespace rpa::studio */
