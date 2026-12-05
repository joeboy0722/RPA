#include "rpa_ui_pickers.h"
#include "rpa_os_utils.h"

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <thread>

namespace rpa::ui {
namespace {

struct PickerState {
    bool  rect_mode   = false;
    bool  dragging    = false;
    bool  done        = false;
    bool  confirmed   = false;
    POINT start_pt{};
    POINT cur_pt{};
    int   vx = 0;
    int   vy = 0;
    int   vw = 0;
    int   vh = 0;
};

RECT NormalizeRect(POINT a, POINT b) {
    RECT r{};
    r.left   = (a.x < b.x) ? a.x : b.x;
    r.top    = (a.y < b.y) ? a.y : b.y;
    r.right  = (a.x > b.x) ? a.x : b.x;
    r.bottom = (a.y > b.y) ? a.y : b.y;
    return r;
}

LRESULT CALLBACK OverlayPickerProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    auto* st = reinterpret_cast<PickerState*>(::GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    switch (msg) {
        case WM_CREATE: {
            auto* cs = reinterpret_cast<CREATESTRUCTW*>(lParam);
            st = static_cast<PickerState*>(cs->lpCreateParams);
            ::SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(st));
            return 0;
        }
        case WM_KEYDOWN:
            if (wParam == VK_ESCAPE && st) {
                st->confirmed = false;
                st->done      = true;
                ::DestroyWindow(hwnd);
                return 0;
            }
            break;
        case WM_RBUTTONUP:
            if (st) {
                st->confirmed = false;
                st->done      = true;
                ::DestroyWindow(hwnd);
                return 0;
            }
            break;
        case WM_LBUTTONDOWN:
            if (st) {
                ::GetCursorPos(&st->start_pt);
                st->cur_pt = st->start_pt;
                if (!st->rect_mode) {
                    st->confirmed = true;
                    st->done      = true;
                    ::DestroyWindow(hwnd);
                } else {
                    st->dragging = true;
                    ::SetCapture(hwnd);
                    ::InvalidateRect(hwnd, nullptr, FALSE);
                }
                return 0;
            }
            break;
        case WM_MOUSEMOVE:
            if (st) {
                ::GetCursorPos(&st->cur_pt);
                ::InvalidateRect(hwnd, nullptr, FALSE);
                return 0;
            }
            break;
        case WM_LBUTTONUP:
            if (st && st->rect_mode && st->dragging) {
                ::GetCursorPos(&st->cur_pt);
                st->dragging  = false;
                ::ReleaseCapture();
                st->confirmed = true;
                st->done      = true;
                ::DestroyWindow(hwnd);
                return 0;
            }
            break;
        case WM_PAINT: {
            PAINTSTRUCT ps{};
            HDC hdc = ::BeginPaint(hwnd, &ps);
            RECT cli{};
            ::GetClientRect(hwnd, &cli);
            HBRUSH bg = ::CreateSolidBrush(RGB(10, 20, 35));
            ::FillRect(hdc, &cli, bg);
            ::DeleteObject(bg);

            if (st) {
                int cx = st->cur_pt.x - st->vx;
                int cy = st->cur_pt.y - st->vy;
                HPEN cross_pen = ::CreatePen(PS_SOLID, 1, RGB(0, 255, 180));
                HGDIOBJ old_pen = ::SelectObject(hdc, cross_pen);
                ::MoveToEx(hdc, cx, 0, nullptr);
                ::LineTo(hdc, cx, cli.bottom);
                ::MoveToEx(hdc, 0, cy, nullptr);
                ::LineTo(hdc, cli.right, cy);
                ::SelectObject(hdc, old_pen);
                ::DeleteObject(cross_pen);

                wchar_t info[128]{};
                if (st->rect_mode && st->dragging) {
                    RECT nr = NormalizeRect(st->start_pt, st->cur_pt);
                    RECT local{ nr.left - st->vx, nr.top - st->vy, nr.right - st->vx, nr.bottom - st->vy };
                    HPEN rpen = ::CreatePen(PS_SOLID, 3, RGB(255, 50, 50));
                    HGDIOBJ op = ::SelectObject(hdc, rpen);
                    HGDIOBJ ob = ::SelectObject(hdc, ::GetStockObject(NULL_BRUSH));
                    ::Rectangle(hdc, local.left, local.top, local.right, local.bottom);
                    ::SelectObject(hdc, ob);
                    ::SelectObject(hdc, op);
                    ::DeleteObject(rpen);

                    std::swprintf(info, 128, L"框選: (%ld, %ld)  %ld x %ld   [放開確認 / ESC 取消]",
                        nr.left, nr.top, nr.right - nr.left, nr.bottom - nr.top);
                } else {
                    std::swprintf(info, 128, L"座標: (%ld, %ld)   [%s / 右鍵或 ESC 取消]",
                        st->cur_pt.x, st->cur_pt.y,
                        st->rect_mode ? L"左鍵拖曳框選區域" : L"左鍵點擊取點");
                }
                ::SetBkMode(hdc, OPAQUE);
                ::SetBkColor(hdc, RGB(20, 20, 20));
                ::SetTextColor(hdc, RGB(255, 255, 120));
                ::TextOutW(hdc, cx + 14, cy + 14, info, static_cast<int>(std::wcslen(info)));
            }
            ::EndPaint(hwnd, &ps);
            return 0;
        }
        case WM_DESTROY:
            if (st) st->done = true;
            ::PostMessageW(nullptr, WM_NULL, 0, 0);
            return 0;
    }
    return ::DefWindowProcW(hwnd, msg, wParam, lParam);
}

bool RunOverlayPicker(HWND owner, PickerState& st) {
    st.vx = ::GetSystemMetrics(SM_XVIRTUALSCREEN);
    st.vy = ::GetSystemMetrics(SM_YVIRTUALSCREEN);
    st.vw = ::GetSystemMetrics(SM_CXVIRTUALSCREEN);
    st.vh = ::GetSystemMetrics(SM_CYVIRTUALSCREEN);
    if (st.vw <= 0 || st.vh <= 0) return false;

    const wchar_t* cls = L"RpaUiScreenOverlayPicker";
    HINSTANCE hInst = ::GetModuleHandleW(nullptr);
    WNDCLASSEXW wc{};
    if (!::GetClassInfoExW(hInst, cls, &wc)) {
        wc.cbSize        = sizeof(WNDCLASSEXW);
        wc.lpfnWndProc   = &OverlayPickerProc;
        wc.hInstance     = hInst;
        wc.hCursor       = ::LoadCursorW(nullptr, IDC_CROSS);
        wc.lpszClassName = cls;
        ::RegisterClassExW(&wc);
    }

    if (owner && ::IsWindow(owner)) ::ShowWindow(owner, SW_HIDE);
    ::Sleep(80);

    ::GetCursorPos(&st.cur_pt);
    HWND hwnd = ::CreateWindowExW(
        WS_EX_TOPMOST | WS_EX_LAYERED | WS_EX_TOOLWINDOW,
        cls, L"", WS_POPUP | WS_VISIBLE,
        st.vx, st.vy, st.vw, st.vh,
        nullptr, nullptr, hInst, &st
    );
    if (hwnd) {
        ::SetLayeredWindowAttributes(hwnd, 0, 90, LWA_ALPHA);
        // 明確設定虛擬桌面全範圍位置與大小，確保覆蓋第二台以上螢幕（含負座標）
        ::SetWindowPos(hwnd, HWND_TOPMOST, st.vx, st.vy, st.vw, st.vh, SWP_SHOWWINDOW);
        ::SetForegroundWindow(hwnd);
        MSG msg{};
        while (!st.done && ::GetMessageW(&msg, nullptr, 0, 0) > 0) {
            ::TranslateMessage(&msg);
            ::DispatchMessageW(&msg);
        }
    }

    if (owner && ::IsWindow(owner)) {
        ::ShowWindow(owner, SW_SHOW);
        ::SetForegroundWindow(owner);
    }
    return st.confirmed;
}

LRESULT CALLBACK HighlightWndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    switch (msg) {
        case WM_PAINT: {
            PAINTSTRUCT ps{};
            HDC hdc = ::BeginPaint(hwnd, &ps);
            RECT cli{};
            ::GetClientRect(hwnd, &cli);
            HBRUSH key_br = ::CreateSolidBrush(RGB(255, 0, 255));
            ::FillRect(hdc, &cli, key_br);
            ::DeleteObject(key_br);

            HPEN pen = ::CreatePen(PS_SOLID, 5, RGB(255, 40, 40));
            HGDIOBJ op = ::SelectObject(hdc, pen);
            HGDIOBJ ob = ::SelectObject(hdc, ::GetStockObject(NULL_BRUSH));
            ::Rectangle(hdc, 2, 2, cli.right - 2, cli.bottom - 2);
            ::SelectObject(hdc, ob);
            ::SelectObject(hdc, op);
            ::DeleteObject(pen);
            ::EndPaint(hwnd, &ps);
            return 0;
        }
        case WM_TIMER:
            ::KillTimer(hwnd, 1);
            ::DestroyWindow(hwnd);
            return 0;
        case WM_DESTROY:
            ::PostQuitMessage(0);
            return 0;
    }
    return ::DefWindowProcW(hwnd, msg, wParam, lParam);
}

} /* namespace */

bool PickScreenPoint(HWND owner, POINT& out_pt) {
    PickerState st{};
    st.rect_mode = false;
    if (!RunOverlayPicker(owner, st)) return false;
    out_pt = st.cur_pt;
    return true;
}

bool PickScreenRect(HWND owner, RECT& out_rect) {
    PickerState st{};
    st.rect_mode = true;
    if (!RunOverlayPicker(owner, st)) return false;
    out_rect = NormalizeRect(st.start_pt, st.cur_pt);
    return (out_rect.right - out_rect.left) > 0 && (out_rect.bottom - out_rect.top) > 0;
}

void HighlightWindowRect(const RECT& rc, int duration_ms) {
    int w = rc.right - rc.left;
    int h = rc.bottom - rc.top;
    if (w <= 0 || h <= 0) return;

    std::thread([rc, w, h, duration_ms]() {
        HINSTANCE hInst = ::GetModuleHandleW(nullptr);
        const wchar_t* cls = L"RpaUiHighlightFrame";
        WNDCLASSEXW wc{};
        if (!::GetClassInfoExW(hInst, cls, &wc)) {
            wc.cbSize        = sizeof(WNDCLASSEXW);
            wc.lpfnWndProc   = &HighlightWndProc;
            wc.hInstance     = hInst;
            wc.lpszClassName = cls;
            ::RegisterClassExW(&wc);
        }
        HWND hwnd = ::CreateWindowExW(
            WS_EX_TOPMOST | WS_EX_LAYERED | WS_EX_TRANSPARENT | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE,
            cls, L"", WS_POPUP | WS_VISIBLE,
            rc.left, rc.top, w, h,
            nullptr, nullptr, hInst, nullptr
        );
        if (!hwnd) return;
        ::SetLayeredWindowAttributes(hwnd, RGB(255, 0, 255), 0, LWA_COLORKEY);
        ::SetTimer(hwnd, 1, static_cast<UINT>(duration_ms > 100 ? duration_ms : 100), nullptr);
        MSG msg{};
        while (::GetMessageW(&msg, nullptr, 0, 0) > 0) {
            ::TranslateMessage(&msg);
            ::DispatchMessageW(&msg);
        }
    }).detach();
}

#pragma pack(push, 1)
struct BmpFileHeader {
    uint16_t bfType;
    uint32_t bfSize;
    uint16_t bfReserved1;
    uint16_t bfReserved2;
    uint32_t bfOffBits;
};
struct BmpInfoHeader {
    uint32_t biSize;
    int32_t  biWidth;
    int32_t  biHeight;
    uint16_t biPlanes;
    uint16_t biBitCount;
    uint32_t biCompression;
    uint32_t biSizeImage;
    int32_t  biXPelsPerMeter;
    int32_t  biYPelsPerMeter;
    uint32_t biClrUsed;
    uint32_t biClrImportant;
};
#pragma pack(pop)

bool SaveBgraToBmpFile(const std::string& path_utf8, const uint8_t* bgra, uint32_t w, uint32_t h, uint32_t stride) {
    if (!bgra || w == 0 || h == 0 || stride < w * 4) return false;
    const uint32_t row_bytes = w * 4;
    const uint32_t img_size  = row_bytes * h;

    BmpFileHeader fh{};
    fh.bfType    = 0x4D42;
    fh.bfOffBits = sizeof(BmpFileHeader) + sizeof(BmpInfoHeader);
    fh.bfSize    = fh.bfOffBits + img_size;

    BmpInfoHeader ih{};
    ih.biSize        = sizeof(BmpInfoHeader);
    ih.biWidth       = static_cast<int32_t>(w);
    ih.biHeight      = -static_cast<int32_t>(h); /* Top-Down */
    ih.biPlanes      = 1;
    ih.biBitCount    = 32;
    ih.biCompression = BI_RGB;
    ih.biSizeImage   = img_size;

    std::string out(sizeof(fh) + sizeof(ih) + img_size, '\0');
    std::memcpy(out.data(), &fh, sizeof(fh));
    std::memcpy(out.data() + sizeof(fh), &ih, sizeof(ih));
    uint8_t* dst = reinterpret_cast<uint8_t*>(out.data() + sizeof(fh) + sizeof(ih));
    for (uint32_t y = 0; y < h; ++y) {
        std::memcpy(dst + static_cast<size_t>(y) * row_bytes, bgra + static_cast<size_t>(y) * stride, row_bytes);
    }
    return rpa::WriteFileUtf8(path_utf8, out);
}

bool LoadBgraFromBmpFile(const std::string& path_utf8, std::vector<uint8_t>& out_bgra, uint32_t& out_w, uint32_t& out_h) {
    std::string raw;
    if (!rpa::ReadFileUtf8(path_utf8, raw)) return false;
    if (raw.size() < sizeof(BmpFileHeader) + sizeof(BmpInfoHeader)) return false;

    BmpFileHeader fh{};
    BmpInfoHeader ih{};
    std::memcpy(&fh, raw.data(), sizeof(fh));
    std::memcpy(&ih, raw.data() + sizeof(fh), sizeof(ih));
    if (fh.bfType != 0x4D42 || ih.biWidth <= 0 || ih.biHeight == 0 ||
        (ih.biBitCount != 24 && ih.biBitCount != 32) || ih.biCompression != BI_RGB) {
        return false;
    }

    const bool top_down = (ih.biHeight < 0);
    out_w = static_cast<uint32_t>(ih.biWidth);
    out_h = static_cast<uint32_t>(top_down ? -ih.biHeight : ih.biHeight);

    const uint32_t src_bpp    = ih.biBitCount / 8;
    const uint32_t src_stride = ((out_w * src_bpp + 3u) & ~3u);
    if (raw.size() < static_cast<size_t>(fh.bfOffBits) + static_cast<size_t>(src_stride) * out_h) {
        return false;
    }

    out_bgra.resize(static_cast<size_t>(out_w) * out_h * 4);
    const uint8_t* pixels = reinterpret_cast<const uint8_t*>(raw.data() + fh.bfOffBits);
    for (uint32_t y = 0; y < out_h; ++y) {
        uint32_t sy = top_down ? y : (out_h - 1 - y);
        const uint8_t* srow = pixels + static_cast<size_t>(sy) * src_stride;
        uint8_t* drow = out_bgra.data() + static_cast<size_t>(y) * out_w * 4;
        if (src_bpp == 4) {
            std::memcpy(drow, srow, static_cast<size_t>(out_w) * 4);
        } else {
            for (uint32_t x = 0; x < out_w; ++x) {
                drow[x * 4 + 0] = srow[x * 3 + 0];
                drow[x * 4 + 1] = srow[x * 3 + 1];
                drow[x * 4 + 2] = srow[x * 3 + 2];
                drow[x * 4 + 3] = 255;
            }
        }
    }
    return true;
}

void DrawBgraPreview(
    HDC            hdc,
    const RECT&    dst_rect,
    const uint8_t* bgra,
    uint32_t       w,
    uint32_t       h,
    const RECT*    match_overlay_rect
) {
    HBRUSH bg = ::CreateSolidBrush(RGB(32, 34, 38));
    ::FillRect(hdc, &dst_rect, bg);
    ::DeleteObject(bg);

    if (!bgra || w == 0 || h == 0) return;

    int dw = dst_rect.right - dst_rect.left;
    int dh = dst_rect.bottom - dst_rect.top;
    if (dw <= 0 || dh <= 0) return;

    double sx = static_cast<double>(dw) / static_cast<double>(w);
    double sy = static_cast<double>(dh) / static_cast<double>(h);
    double scale = (sx < sy) ? sx : sy;

    int draw_w = static_cast<int>(w * scale);
    int draw_h = static_cast<int>(h * scale);
    int off_x  = dst_rect.left + (dw - draw_w) / 2;
    int off_y  = dst_rect.top  + (dh - draw_h) / 2;

    BITMAPINFO bmi{};
    bmi.bmiHeader.biSize        = sizeof(BITMAPINFOHEADER);
    bmi.bmiHeader.biWidth       = static_cast<LONG>(w);
    bmi.bmiHeader.biHeight      = -static_cast<LONG>(h);
    bmi.bmiHeader.biPlanes      = 1;
    bmi.bmiHeader.biBitCount    = 32;
    bmi.bmiHeader.biCompression = BI_RGB;

    ::SetStretchBltMode(hdc, HALFTONE);
    ::StretchDIBits(
        hdc, off_x, off_y, draw_w, draw_h,
        0, 0, static_cast<int>(w), static_cast<int>(h),
        bgra, &bmi, DIB_RGB_COLORS, SRCCOPY
    );

    if (match_overlay_rect) {
        int mx1 = off_x + static_cast<int>(match_overlay_rect->left   * scale);
        int my1 = off_y + static_cast<int>(match_overlay_rect->top    * scale);
        int mx2 = off_x + static_cast<int>(match_overlay_rect->right  * scale);
        int my2 = off_y + static_cast<int>(match_overlay_rect->bottom * scale);
        HPEN pen = ::CreatePen(PS_SOLID, 2, RGB(255, 50, 50));
        HGDIOBJ op = ::SelectObject(hdc, pen);
        HGDIOBJ ob = ::SelectObject(hdc, ::GetStockObject(NULL_BRUSH));
        ::Rectangle(hdc, mx1, my1, mx2, my2);
        ::SelectObject(hdc, ob);
        ::SelectObject(hdc, op);
        ::DeleteObject(pen);
    }
}

} /* namespace rpa::ui */
