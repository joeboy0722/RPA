#include "status_bar.h"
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

StatusBar::~StatusBar() {
    DiscardResources();
    SafeRel(fmt_);
    SafeRel(dw_);
    SafeRel(d2d_);
}

bool StatusBar::Create(HWND parent, HINSTANCE hInst, int x, int y, int w, int h) {
    if (FAILED(::D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED, &d2d_))) return false;
    if (FAILED(::DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED, __uuidof(IDWriteFactory),
        reinterpret_cast<IUnknown**>(&dw_)))) return false;

    rpa::theme::CreateTextFormatD2D(dw_, 11.0f, DWRITE_FONT_WEIGHT_NORMAL, false, &fmt_);
    if (fmt_) fmt_->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);

    const wchar_t* cls = L"RpaStudioStatusBar";
    WNDCLASSEXW wc{};
    if (!::GetClassInfoExW(hInst, cls, &wc)) {
        wc.cbSize        = sizeof(WNDCLASSEXW);
        wc.lpfnWndProc   = &StatusBar::WndProc;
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

void StatusBar::Resize(int x, int y, int w, int h) {
    if (!hwnd_) return;
    dpi_ = rpa::theme::GetWindowDpi(hwnd_);
    ::MoveWindow(hwnd_, x, y, w, h, TRUE);
    if (rt_) {
        rt_->SetDpi(static_cast<float>(dpi_), static_cast<float>(dpi_));
        rt_->Resize(D2D1::SizeU(static_cast<UINT32>(w > 1 ? w : 1), static_cast<UINT32>(h > 1 ? h : 1)));
    }
    Invalidate();
}

void StatusBar::Invalidate() {
    if (hwnd_) ::InvalidateRect(hwnd_, nullptr, FALSE);
}

void StatusBar::UpdateMetrics(const StatusBarMetrics& m) {
    metrics_ = m;
    Invalidate();
}

bool StatusBar::EnsureResources() {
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
        D2D1::HwndRenderTargetProperties(hwnd_, sz, D2D1_PRESENT_OPTIONS_IMMEDIATELY),
        &rt_
    ));
}

void StatusBar::DiscardResources() {
    SafeRel(rt_);
}

void StatusBar::Render() {
    if (!EnsureResources()) return;
    RECT rc{};
    ::GetClientRect(hwnd_, &rc);
    float w = rpa::theme::UnscaleDipF(static_cast<float>(rc.right - rc.left), dpi_);
    float h = rpa::theme::UnscaleDipF(static_cast<float>(rc.bottom - rc.top), dpi_);

    rt_->BeginDraw();
    rt_->Clear(rpa::theme::kBgApp.ToD2D());

    ID2D1SolidColorBrush* br = nullptr;
    rt_->CreateSolidColorBrush(rpa::theme::kBorderSubtle.ToD2D(), &br);
    rt_->DrawLine(D2D1::Point2F(0, 0.5f), D2D1::Point2F(w, 0.5f), br, 1.0f);

    /* 左側狀態燈 */
    D2D1_COLOR_F dot_col = metrics_.is_running
        ? rpa::theme::kStateRunning.ToD2D()
        : (metrics_.is_error ? rpa::theme::kStateError.ToD2D() : rpa::theme::kStateSuccess.ToD2D());
    br->SetColor(dot_col);
    rt_->FillEllipse(D2D1::Ellipse(D2D1::Point2F(14.0f, h * 0.5f), 4.0f, 4.0f), br);

    if (fmt_) {
        fmt_->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_LEADING);
        br->SetColor(rpa::theme::kTextPrimary.ToD2D());
        std::wstring st_w = rpa::Utf8ToWide(metrics_.status_text);
        rt_->DrawTextW(st_w.c_str(), static_cast<UINT32>(st_w.size()), fmt_,
            D2D1::RectF(24.0f, 0, w * 0.52f, h), br);

        char rbuf[160];
        if (metrics_.elapsed_ms >= 0) {
            std::snprintf(rbuf, sizeof(rbuf),
                "節點 %zu · 連線 %zu  |  已選 %zu  |  X %d Y %d  |  %d%%  |  耗時 %lld ms",
                metrics_.node_count, metrics_.edge_count, metrics_.selected_count,
                static_cast<int>(metrics_.cursor_x), static_cast<int>(metrics_.cursor_y),
                static_cast<int>(metrics_.zoom * 100.0f + 0.5f),
                static_cast<long long>(metrics_.elapsed_ms));
        } else {
            std::snprintf(rbuf, sizeof(rbuf),
                "節點 %zu · 連線 %zu  |  已選 %zu  |  X %d Y %d  |  %d%%",
                metrics_.node_count, metrics_.edge_count, metrics_.selected_count,
                static_cast<int>(metrics_.cursor_x), static_cast<int>(metrics_.cursor_y),
                static_cast<int>(metrics_.zoom * 100.0f + 0.5f));
        }
        std::wstring rw = rpa::Utf8ToWide(rbuf);
        fmt_->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_TRAILING);
        br->SetColor(rpa::theme::kTextSecondary.ToD2D());
        rt_->DrawTextW(rw.c_str(), static_cast<UINT32>(rw.size()), fmt_,
            D2D1::RectF(w * 0.45f, 0, w - 12.0f, h), br);
    }

    SafeRel(br);
    if (rt_->EndDraw() == D2DERR_RECREATE_TARGET) DiscardResources();
}

LRESULT CALLBACK StatusBar::WndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    auto* self = reinterpret_cast<StatusBar*>(::GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    if (msg == WM_CREATE) {
        auto* cs = reinterpret_cast<CREATESTRUCTW*>(lParam);
        self = static_cast<StatusBar*>(cs->lpCreateParams);
        ::SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
    }
    if (self && msg == WM_PAINT) {
        PAINTSTRUCT ps{};
        ::BeginPaint(hwnd, &ps);
        self->Render();
        ::EndPaint(hwnd, &ps);
        return 0;
    }
    return ::DefWindowProcW(hwnd, msg, wParam, lParam);
}

} /* namespace rpa::studio */
