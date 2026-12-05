#include "rpa_ui_pickers.h"
#include "rpa_dpi_utils.h"
#include "rpa_os_utils.h"
#include "rpa_theme_tokens.h"

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <thread>

namespace rpa::ui {
namespace {

struct PickerState {
    bool    rect_mode    = false;
    bool    dragging     = false;
    bool    done         = false;
    bool    confirmed    = false;
    POINT   start_pt{};
    POINT   cur_pt{};
    int     vx           = 0;
    int     vy           = 0;
    int     vw           = 0;
    int     vh           = 0;
    HDC     snap_dc      = nullptr;
    HBITMAP snap_bmp     = nullptr;
    HGDIOBJ snap_old     = nullptr;
};

RECT NormalizeRect(POINT a, POINT b, bool lock_square = false) {
    if (lock_square) {
        int dx = b.x - a.x;
        int dy = b.y - a.y;
        int side = std::max(std::abs(dx), std::abs(dy));
        b.x = a.x + (dx >= 0 ? side : -side);
        b.y = a.y + (dy >= 0 ? side : -side);
    }
    RECT r{};
    r.left   = (a.x < b.x) ? a.x : b.x;
    r.top    = (a.y < b.y) ? a.y : b.y;
    r.right  = (a.x > b.x) ? a.x : b.x;
    r.bottom = (a.y > b.y) ? a.y : b.y;
    return r;
}

void DrawMagnifierHud(HDC hdc, const PickerState& st) {
    int cx = st.cur_pt.x - st.vx;
    int cy = st.cur_pt.y - st.vy;

    const int zoom = 8;
    const int src_r = 9; /* 19x19 pixels */
    const int mag_sz = (src_r * 2 + 1) * zoom; /* 152x152 */
    const int hud_h = mag_sz + 40;

    int hx = cx + 22;
    int hy = cy + 22;
    if (hx + mag_sz + 8 > st.vw) hx = cx - mag_sz - 22;
    if (hy + hud_h + 8 > st.vh) hy = cy - hud_h - 22;

    RECT card{ hx, hy, hx + mag_sz + 4, hy + hud_h };
    HBRUSH bg = ::CreateSolidBrush(rpa::theme::kBgPanel.ToColorRef());
    HPEN   bd = ::CreatePen(PS_SOLID, 1, rpa::theme::kBorderStrong.ToColorRef());
    HGDIOBJ ob = ::SelectObject(hdc, bg);
    HGDIOBJ op = ::SelectObject(hdc, bd);
    ::Rectangle(hdc, card.left, card.top, card.right, card.bottom);
    ::SelectObject(hdc, ob);
    ::SelectObject(hdc, op);
    ::DeleteObject(bd);
    ::DeleteObject(bg);

    if (st.snap_dc) {
        ::SetStretchBltMode(hdc, COLORONCOLOR);
        ::StretchBlt(
            hdc, hx + 2, hy + 2, mag_sz, mag_sz,
            st.snap_dc, cx - src_r, cy - src_r, src_r * 2 + 1, src_r * 2 + 1,
            SRCCOPY
        );
    }

    /* 中心十字線 */
    int mid_x = hx + 2 + src_r * zoom + zoom / 2;
    int mid_y = hy + 2 + src_r * zoom + zoom / 2;
    HPEN cross_pen = ::CreatePen(PS_SOLID, 1, rpa::theme::kAccent.ToColorRef());
    HGDIOBJ ocp = ::SelectObject(hdc, cross_pen);
    ::MoveToEx(hdc, hx + 2, mid_y, nullptr);
    ::LineTo(hdc, hx + 2 + mag_sz, mid_y);
    ::MoveToEx(hdc, mid_x, hy + 2, nullptr);
    ::LineTo(hdc, mid_x, hy + 2 + mag_sz);
    ::SelectObject(hdc, ocp);
    ::DeleteObject(cross_pen);

    /* 讀數（座標 + #RRGGBB） */
    COLORREF px_col = st.snap_dc ? ::GetPixel(st.snap_dc, cx, cy) : RGB(0, 0, 0);
    wchar_t info[96];
    std::swprintf(info, 96, L"X:%ld Y:%ld  #%02X%02X%02X",
                  st.cur_pt.x, st.cur_pt.y,
                  GetRValue(px_col), GetGValue(px_col), GetBValue(px_col));

    HFONT f = rpa::theme::CreateScaledUiFont(96, 11.0f, FW_NORMAL, true);
    HGDIOBJ of = ::SelectObject(hdc, f);
    ::SetBkMode(hdc, TRANSPARENT);
    ::SetTextColor(hdc, rpa::theme::kTextPrimary.ToColorRef());
    RECT tr{ hx + 4, hy + mag_sz + 4, hx + mag_sz, hy + mag_sz + 24 };
    ::DrawTextW(hdc, info, -1, &tr, DT_CENTER | DT_VCENTER | DT_SINGLELINE);

    ::SetTextColor(hdc, rpa::theme::kTextSecondary.ToColorRef());
    RECT tip{ hx + 4, hy + mag_sz + 22, hx + mag_sz, hy + hud_h - 2 };
    ::DrawTextW(hdc, L"左鍵確認 · 方向鍵微調 · ESC取消", -1, &tip, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    ::SelectObject(hdc, of);
    ::DeleteObject(f);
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
            if (!st) break;
            if (wParam == VK_ESCAPE) {
                st->confirmed = false;
                st->done      = true;
                ::DestroyWindow(hwnd);
                return 0;
            }
            if (!st->rect_mode) {
                if (wParam == VK_RETURN) {
                    st->confirmed = true;
                    st->done      = true;
                    ::DestroyWindow(hwnd);
                    return 0;
                }
                int dx = 0, dy = 0;
                if (wParam == VK_LEFT)  dx = -1;
                if (wParam == VK_RIGHT) dx = 1;
                if (wParam == VK_UP)    dy = -1;
                if (wParam == VK_DOWN)  dy = 1;
                if (dx != 0 || dy != 0) {
                    st->cur_pt.x += dx;
                    st->cur_pt.y += dy;
                    ::SetCursorPos(st->cur_pt.x, st->cur_pt.y);
                    ::InvalidateRect(hwnd, nullptr, FALSE);
                    return 0;
                }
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
        case WM_ERASEBKGND:
            return 1;
        case WM_PAINT: {
            PAINTSTRUCT ps{};
            HDC hdc = ::BeginPaint(hwnd, &ps);
            if (st) {
                HDC mem = ::CreateCompatibleDC(hdc);
                HBITMAP bmp = ::CreateCompatibleBitmap(hdc, st->vw, st->vh);
                HGDIOBJ obmp = ::SelectObject(mem, bmp);

                if (st->snap_dc) {
                    ::BitBlt(mem, 0, 0, st->vw, st->vh, st->snap_dc, 0, 0, SRCCOPY);
                } else {
                    HBRUSH bg = ::CreateSolidBrush(RGB(20, 22, 26));
                    RECT full{ 0, 0, st->vw, st->vh };
                    ::FillRect(mem, &full, bg);
                    ::DeleteObject(bg);
                }

                if (st->rect_mode && st->dragging) {
                    bool sq = (::GetKeyState(VK_SHIFT) & 0x8000) != 0;
                    RECT r = NormalizeRect(st->start_pt, st->cur_pt, sq);
                    int rx = r.left - st->vx;
                    int ry = r.top  - st->vy;
                    int rw = r.right - r.left;
                    int rh = r.bottom - r.top;
                    HPEN pen = ::CreatePen(PS_SOLID, 2, rpa::theme::kAccent.ToColorRef());
                    HGDIOBJ op = ::SelectObject(mem, pen);
                    HGDIOBJ ob = ::SelectObject(mem, ::GetStockObject(NULL_BRUSH));
                    ::Rectangle(mem, rx, ry, rx + rw, ry + rh);
                    ::SelectObject(mem, ob);
                    ::SelectObject(mem, op);
                    ::DeleteObject(pen);

                    /* 尺寸氣泡 */
                    wchar_t dim[96];
                    std::swprintf(dim, 96, L"%ld, %ld   %d × %d", r.left, r.top, rw, rh);
                    RECT tag{ rx, std::max(4, ry - 26), rx + 210, std::max(26, ry - 4) };
                    HBRUSH tbg = ::CreateSolidBrush(rpa::theme::kBgPanel.ToColorRef());
                    ::FillRect(mem, &tag, tbg);
                    ::DeleteObject(tbg);
                    HFONT f = rpa::theme::CreateScaledUiFont(96, 11.5f, FW_SEMIBOLD, true);
                    HGDIOBJ of = ::SelectObject(mem, f);
                    ::SetBkMode(mem, TRANSPARENT);
                    ::SetTextColor(mem, rpa::theme::kTextPrimary.ToColorRef());
                    ::DrawTextW(mem, dim, -1, &tag, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
                    ::SelectObject(mem, of);
                    ::DeleteObject(f);
                } else if (!st->rect_mode) {
                    DrawMagnifierHud(mem, *st);
                }

                ::BitBlt(hdc, 0, 0, st->vw, st->vh, mem, 0, 0, SRCCOPY);
                ::SelectObject(mem, obmp);
                ::DeleteObject(bmp);
                ::DeleteDC(mem);
            }
            ::EndPaint(hwnd, &ps);
            return 0;
        }
        case WM_DESTROY:
            if (st) st->done = true;
            return 0;
    }
    return ::DefWindowProcW(hwnd, msg, wParam, lParam);
}

bool RunOverlayPicker(HWND owner, PickerState& st) {
    bool was_visible = owner && ::IsWindowVisible(owner);
    if (was_visible) {
        ::ShowWindow(owner, SW_HIDE);
        ::Sleep(80);
    }

    st.vx = ::GetSystemMetrics(SM_XVIRTUALSCREEN);
    st.vy = ::GetSystemMetrics(SM_YVIRTUALSCREEN);
    st.vw = ::GetSystemMetrics(SM_CXVIRTUALSCREEN);
    st.vh = ::GetSystemMetrics(SM_CYVIRTUALSCREEN);
    if (st.vw <= 0 || st.vh <= 0) {
        st.vx = 0; st.vy = 0;
        st.vw = ::GetSystemMetrics(SM_CXSCREEN);
        st.vh = ::GetSystemMetrics(SM_CYSCREEN);
    }
    ::GetCursorPos(&st.cur_pt);

    /* 先擷取全虛擬桌面畫面供放大鏡與流暢繪製 */
    HDC scr = ::GetDC(nullptr);
    if (scr) {
        st.snap_dc  = ::CreateCompatibleDC(scr);
        st.snap_bmp = ::CreateCompatibleBitmap(scr, st.vw, st.vh);
        if (st.snap_dc && st.snap_bmp) {
            st.snap_old = ::SelectObject(st.snap_dc, st.snap_bmp);
            ::BitBlt(st.snap_dc, 0, 0, st.vw, st.vh, scr, st.vx, st.vy, SRCCOPY);
        }
        ::ReleaseDC(nullptr, scr);
    }

    HINSTANCE hInst = ::GetModuleHandleW(nullptr);
    const wchar_t* cls_name = L"RpaUiScreenOverlayPickerV2";
    WNDCLASSEXW wc{};
    if (!::GetClassInfoExW(hInst, cls_name, &wc)) {
        wc.cbSize        = sizeof(WNDCLASSEXW);
        wc.lpfnWndProc   = &OverlayPickerProc;
        wc.hInstance     = hInst;
        wc.hCursor       = ::LoadCursorW(nullptr, IDC_CROSS);
        wc.lpszClassName = cls_name;
        ::RegisterClassExW(&wc);
    }

    HWND hwnd = ::CreateWindowExW(
        WS_EX_TOPMOST | WS_EX_TOOLWINDOW,
        cls_name, L"",
        WS_POPUP | WS_VISIBLE,
        st.vx, st.vy, st.vw, st.vh,
        nullptr, nullptr, hInst, &st
    );
    if (hwnd) {
        ::SetWindowPos(hwnd, HWND_TOPMOST, st.vx, st.vy, st.vw, st.vh, SWP_SHOWWINDOW);
        ::SetForegroundWindow(hwnd);
        ::SetFocus(hwnd);

        MSG msg{};
        while (!st.done && ::GetMessageW(&msg, nullptr, 0, 0) > 0) {
            ::TranslateMessage(&msg);
            ::DispatchMessageW(&msg);
        }
    }

    if (st.snap_dc) {
        if (st.snap_old) ::SelectObject(st.snap_dc, st.snap_old);
        ::DeleteObject(st.snap_bmp);
        ::DeleteDC(st.snap_dc);
        st.snap_dc = nullptr;
    }

    if (was_visible) {
        ::ShowWindow(owner, SW_SHOW);
        ::SetForegroundWindow(owner);
    }
    return st.confirmed;
}

LRESULT CALLBACK HighlightWndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    switch (msg) {
        case WM_ERASEBKGND:
            return 1;
        case WM_PAINT: {
            PAINTSTRUCT ps{};
            HDC hdc = ::BeginPaint(hwnd, &ps);
            RECT rc{};
            ::GetClientRect(hwnd, &rc);
            HBRUSH key_br = ::CreateSolidBrush(RGB(255, 0, 255));
            ::FillRect(hdc, &rc, key_br);
            ::DeleteObject(key_br);

            HPEN pen = ::CreatePen(PS_SOLID, 4, rpa::theme::kStateError.ToColorRef());
            HGDIOBJ op = ::SelectObject(hdc, pen);
            HGDIOBJ ob = ::SelectObject(hdc, ::GetStockObject(NULL_BRUSH));
            ::Rectangle(hdc, rc.left + 2, rc.top + 2, rc.right - 2, rc.bottom - 2);
            ::SelectObject(hdc, ob);
            ::SelectObject(hdc, op);
            ::DeleteObject(pen);
            ::EndPaint(hwnd, &ps);
            return 0;
        }
        case WM_TIMER:
            ::KillTimer(hwnd, wParam);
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
    bool sq = (::GetKeyState(VK_SHIFT) & 0x8000) != 0;
    out_rect = NormalizeRect(st.start_pt, st.cur_pt, sq);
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
    ih.biHeight      = -static_cast<int32_t>(h);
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
    HBRUSH bg = ::CreateSolidBrush(rpa::theme::kBgInput.ToColorRef());
    ::FillRect(hdc, &dst_rect, bg);
    ::DeleteObject(bg);

    HPEN bd = ::CreatePen(PS_SOLID, 1, rpa::theme::kBorderDefault.ToColorRef());
    HGDIOBJ op_bd = ::SelectObject(hdc, bd);
    HGDIOBJ ob_bd = ::SelectObject(hdc, ::GetStockObject(NULL_BRUSH));
    ::Rectangle(hdc, dst_rect.left, dst_rect.top, dst_rect.right, dst_rect.bottom);
    ::SelectObject(hdc, ob_bd);
    ::SelectObject(hdc, op_bd);
    ::DeleteObject(bd);

    if (!bgra || w == 0 || h == 0) {
        HFONT f = rpa::theme::CreateScaledUiFont(96, 11.5f);
        HGDIOBJ of = ::SelectObject(hdc, f);
        ::SetBkMode(hdc, TRANSPARENT);
        ::SetTextColor(hdc, rpa::theme::kTextDisabled.ToColorRef());
        RECT tr = dst_rect;
        ::DrawTextW(hdc, L"尚無預覽影像", -1, &tr, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
        ::SelectObject(hdc, of);
        ::DeleteObject(f);
        return;
    }

    int dw = (dst_rect.right - dst_rect.left) - 4;
    int dh = (dst_rect.bottom - dst_rect.top) - 4;
    if (dw <= 0 || dh <= 0) return;

    double sx = static_cast<double>(dw) / static_cast<double>(w);
    double sy = static_cast<double>(dh) / static_cast<double>(h);
    double scale = (sx < sy) ? sx : sy;

    int draw_w = static_cast<int>(w * scale);
    int draw_h = static_cast<int>(h * scale);
    int off_x  = dst_rect.left + 2 + (dw - draw_w) / 2;
    int off_y  = dst_rect.top  + 2 + (dh - draw_h) / 2;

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
        HPEN pen = ::CreatePen(PS_SOLID, 2, rpa::theme::kStateError.ToColorRef());
        HGDIOBJ op = ::SelectObject(hdc, pen);
        HGDIOBJ ob = ::SelectObject(hdc, ::GetStockObject(NULL_BRUSH));
        ::Rectangle(hdc, mx1, my1, mx2, my2);
        ::SelectObject(hdc, ob);
        ::SelectObject(hdc, op);
        ::DeleteObject(pen);
    }
}

} /* namespace rpa::ui */
