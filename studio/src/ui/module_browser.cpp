#include "module_browser.h"
#include "rpa_d2d_primitives.h"
#include "rpa_dpi_utils.h"
#include "rpa_os_utils.h"
#include "rpa_theme_tokens.h"

#include <algorithm>
#include <cctype>
#include <map>

namespace rpa::studio {
namespace {

constexpr UINT IDC_BROWSER_SEARCH = 4101;
constexpr float kHeaderH   = 28.0f;
constexpr float kSearchH   = 32.0f;
constexpr float kPreviewH  = 86.0f;
constexpr float kRowH      = 26.0f;

template <typename T>
void SafeRel(T*& p) {
    if (p) { p->Release(); p = nullptr; }
}

std::string ToLowerAscii(std::string s) {
    for (char& c : s) {
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    }
    return s;
}

bool ContainsCaseInsensitive(const std::string& hay, const std::string& needle_lower) {
    if (needle_lower.empty()) return true;
    return ToLowerAscii(hay).find(needle_lower) != std::string::npos;
}

std::string TopCategoryOf(const std::string& cat) {
    if (cat.empty()) return "其他";
    size_t p = cat.find('/');
    return (p == std::string::npos) ? cat : cat.substr(0, p);
}

} /* namespace */

ModuleBrowser::ModuleBrowser(const NodeCatalog* catalog) : catalog_(catalog) {}

ModuleBrowser::~ModuleBrowser() {
    if (edit_font_)  ::DeleteObject(edit_font_);
    if (edit_brush_) ::DeleteObject(edit_brush_);
    DiscardResources();
    SafeRel(fmt_icon_);
    SafeRel(fmt_small_);
    SafeRel(fmt_item_);
    SafeRel(fmt_hdr_);
    SafeRel(dw_);
    SafeRel(d2d_);
}

bool ModuleBrowser::Create(HWND parent, HINSTANCE hInst, int x, int y, int w, int h) {
    if (FAILED(::D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED, &d2d_))) return false;
    if (FAILED(::DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED, __uuidof(IDWriteFactory),
        reinterpret_cast<IUnknown**>(&dw_)))) return false;

    rpa::theme::CreateTextFormatD2D(dw_, 12.0f, DWRITE_FONT_WEIGHT_SEMI_BOLD, false, &fmt_hdr_);
    if (fmt_hdr_) fmt_hdr_->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
    rpa::theme::CreateTextFormatD2D(dw_, 12.0f, DWRITE_FONT_WEIGHT_NORMAL, false, &fmt_item_);
    if (fmt_item_) fmt_item_->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
    rpa::theme::CreateTextFormatD2D(dw_, 11.0f, DWRITE_FONT_WEIGHT_NORMAL, false, &fmt_small_);
    if (fmt_small_) fmt_small_->SetWordWrapping(DWRITE_WORD_WRAPPING_WRAP);
    rpa::theme::CreateIconFormatD2D(dw_, 11.0f, &fmt_icon_);

    const wchar_t* cls = L"RpaStudioModuleBrowser";
    WNDCLASSEXW wc{};
    if (!::GetClassInfoExW(hInst, cls, &wc)) {
        wc.cbSize        = sizeof(WNDCLASSEXW);
        wc.style         = CS_DBLCLKS;
        wc.lpfnWndProc   = &ModuleBrowser::WndProc;
        wc.hInstance     = hInst;
        wc.hCursor       = ::LoadCursorW(nullptr, IDC_ARROW);
        wc.lpszClassName = cls;
        if (!::RegisterClassExW(&wc)) return false;
    }

    hwnd_ = ::CreateWindowExW(0, cls, L"", WS_CHILD | WS_VISIBLE | WS_CLIPCHILDREN,
                              x, y, w, h, parent, nullptr, hInst, this);
    if (!hwnd_) return false;

    dpi_ = rpa::theme::GetWindowDpi(hwnd_);
    edit_brush_ = ::CreateSolidBrush(rpa::theme::kBgInput.ToColorRef());
    edit_font_  = rpa::theme::CreateScaledUiFont(dpi_, 12.0f);

    edit_search_ = ::CreateWindowExW(
        0, L"EDIT", L"",
        WS_CHILD | WS_VISIBLE | WS_TABSTOP | ES_AUTOHSCROLL,
        rpa::theme::ScaleDip(8, dpi_), rpa::theme::ScaleDip(32, dpi_),
        std::max(40, w - rpa::theme::ScaleDip(16, dpi_)), rpa::theme::ScaleDip(22, dpi_),
        hwnd_, reinterpret_cast<HMENU>(static_cast<UINT_PTR>(IDC_BROWSER_SEARCH)), hInst, nullptr
    );
    ::SendMessageW(edit_search_, WM_SETFONT, reinterpret_cast<WPARAM>(edit_font_), TRUE);
    ::SendMessageW(edit_search_, 0x1501 /* EM_SETCUEBANNER */, TRUE, reinterpret_cast<LPARAM>(L"搜尋模塊名稱、分類或 ID…"));

    RefreshCatalog();
    return true;
}

void ModuleBrowser::Resize(int x, int y, int w, int h) {
    if (!hwnd_) return;
    UINT new_dpi = rpa::theme::GetWindowDpi(hwnd_);
    if (new_dpi != dpi_) {
        dpi_ = new_dpi;
        if (edit_font_) ::DeleteObject(edit_font_);
        edit_font_ = rpa::theme::CreateScaledUiFont(dpi_, 12.0f);
        if (edit_search_) ::SendMessageW(edit_search_, WM_SETFONT, reinterpret_cast<WPARAM>(edit_font_), TRUE);
    }
    ::MoveWindow(hwnd_, x, y, w, h, TRUE);
    if (edit_search_) {
        ::MoveWindow(edit_search_,
            rpa::theme::ScaleDip(10, dpi_), rpa::theme::ScaleDip(33, dpi_),
            std::max(40, w - rpa::theme::ScaleDip(20, dpi_)), rpa::theme::ScaleDip(22, dpi_), TRUE);
    }
    if (rt_) {
        rt_->SetDpi(static_cast<float>(dpi_), static_cast<float>(dpi_));
        rt_->Resize(D2D1::SizeU(static_cast<UINT32>(w > 1 ? w : 1), static_cast<UINT32>(h > 1 ? h : 1)));
    }
    Invalidate();
}

void ModuleBrowser::Invalidate() {
    if (hwnd_) ::InvalidateRect(hwnd_, nullptr, FALSE);
}

void ModuleBrowser::RefreshCatalog() {
    RebuildRows();
    Invalidate();
}

void ModuleBrowser::RebuildRows() {
    rows_.clear();
    if (!catalog_) return;

    std::string q = ToLowerAscii(search_utf8_);
    std::map<std::string, std::vector<const NodeSpec*>> grouped;
    for (const auto& sp : catalog_->Specs()) {
        if (!q.empty()) {
            bool hit = ContainsCaseInsensitive(sp.display_name, q) ||
                       ContainsCaseInsensitive(sp.category, q) ||
                       ContainsCaseInsensitive(sp.module_id, q) ||
                       ContainsCaseInsensitive(sp.description, q);
            if (!hit) continue;
        }
        grouped[TopCategoryOf(sp.category)].push_back(&sp);
    }

    for (auto& kv : grouped) {
        FlatRow hdr;
        hdr.is_category   = true;
        hdr.category_name = kv.first;
        hdr.item_count    = static_cast<int>(kv.second.size());
        rows_.push_back(hdr);

        bool collapsed = q.empty() && (collapsed_cats_.count(kv.first) > 0);
        if (!collapsed) {
            for (const NodeSpec* sp : kv.second) {
                FlatRow item;
                item.is_category = false;
                item.spec        = sp;
                rows_.push_back(item);
            }
        }
    }

    if (selected_row_ >= static_cast<int>(rows_.size())) {
        selected_row_ = -1;
    }
}

bool ModuleBrowser::EnsureResources() {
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

void ModuleBrowser::DiscardResources() {
    SafeRel(rt_);
}

int ModuleBrowser::HitTestRow(float dip_y) const {
    RECT rc{};
    ::GetClientRect(hwnd_, &rc);
    float h = rpa::theme::UnscaleDipF(static_cast<float>(rc.bottom - rc.top), dpi_);
    float list_top = kHeaderH + kSearchH;
    float list_bot = std::max(list_top, h - kPreviewH);
    if (dip_y < list_top || dip_y >= list_bot) return -1;
    int idx = static_cast<int>((dip_y - list_top + scroll_y_) / kRowH);
    if (idx < 0 || idx >= static_cast<int>(rows_.size())) return -1;
    return idx;
}

void ModuleBrowser::Render() {
    if (!EnsureResources()) return;
    RECT rc{};
    ::GetClientRect(hwnd_, &rc);
    float w = rpa::theme::UnscaleDipF(static_cast<float>(rc.right - rc.left), dpi_);
    float h = rpa::theme::UnscaleDipF(static_cast<float>(rc.bottom - rc.top), dpi_);

    rt_->BeginDraw();
    rt_->Clear(rpa::theme::kBgPanel.ToD2D());

    ID2D1SolidColorBrush* br = nullptr;
    rt_->CreateSolidColorBrush(rpa::theme::kTextPrimary.ToD2D(), &br);

    /* 1. 標題列 */
    if (fmt_hdr_) {
        br->SetColor(rpa::theme::kTextSecondary.ToD2D());
        rt_->DrawTextW(L"模塊庫", 3, fmt_hdr_, D2D1::RectF(12.0f, 0, w - 12.0f, kHeaderH), br);
    }

    /* 2. 搜尋框外框 */
    D2D1_ROUNDED_RECT sr = D2D1::RoundedRect(
        D2D1::RectF(8.0f, kHeaderH + 2.0f, w - 8.0f, kHeaderH + kSearchH - 4.0f),
        rpa::theme::kRadiusControl, rpa::theme::kRadiusControl
    );
    br->SetColor(rpa::theme::kBgInput.ToD2D());
    rt_->FillRoundedRectangle(sr, br);
    br->SetColor(rpa::theme::kBorderDefault.ToD2D());
    rt_->DrawRoundedRectangle(sr, br, 1.0f);

    /* 3. 分類樹清單區（裁切） */
    float list_top = kHeaderH + kSearchH;
    float list_bot = std::max(list_top, h - kPreviewH);
    float content_h = static_cast<float>(rows_.size()) * kRowH;
    float max_scroll = std::max(0.0f, content_h - (list_bot - list_top));
    if (scroll_y_ > max_scroll) scroll_y_ = max_scroll;
    if (scroll_y_ < 0.0f) scroll_y_ = 0.0f;

    rt_->PushAxisAlignedClip(D2D1::RectF(0, list_top, w, list_bot), D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);
    for (size_t i = 0; i < rows_.size(); ++i) {
        float ry = list_top + static_cast<float>(i) * kRowH - scroll_y_;
        if (ry + kRowH < list_top || ry > list_bot) continue;

        const auto& row = rows_[i];
        bool sel = (static_cast<int>(i) == selected_row_);
        bool hov = (static_cast<int>(i) == hover_row_);

        if (sel) {
            br->SetColor(rpa::theme::kAccentMuted.ToD2D());
            rt_->FillRectangle(D2D1::RectF(4.0f, ry + 1.0f, w - 4.0f, ry + kRowH - 1.0f), br);
        } else if (hov) {
            br->SetColor(rpa::theme::kSurfaceHover.ToD2D());
            rt_->FillRectangle(D2D1::RectF(4.0f, ry + 1.0f, w - 4.0f, ry + kRowH - 1.0f), br);
        }

        if (row.is_category) {
            bool collapsed = search_utf8_.empty() && (collapsed_cats_.count(row.category_name) > 0);
            wchar_t chev = collapsed ? rpa::theme::IconGlyph::ChevronRight : rpa::theme::IconGlyph::ChevronDown;
            br->SetColor(rpa::theme::kTextSecondary.ToD2D());
            if (fmt_icon_) {
                rt_->DrawTextW(&chev, 1, fmt_icon_, D2D1::RectF(8.0f, ry, 24.0f, ry + kRowH), br);
            }
            std::wstring cname = rpa::Utf8ToWide(row.category_name + " (" + std::to_string(row.item_count) + ")");
            if (fmt_hdr_) {
                rt_->DrawTextW(cname.c_str(), static_cast<UINT32>(cname.size()), fmt_hdr_,
                               D2D1::RectF(26.0f, ry, w - 8.0f, ry + kRowH), br);
            }
        } else if (row.spec) {
            auto cat_col = rpa::theme::ColorForNodeCategory(row.spec->node_kind, row.spec->category);
            br->SetColor(cat_col.ToD2D());
            rt_->FillEllipse(D2D1::Ellipse(D2D1::Point2F(22.0f, ry + kRowH * 0.5f), 3.5f, 3.5f), br);

            br->SetColor(rpa::theme::kTextPrimary.ToD2D());
            std::wstring nm = rpa::Utf8ToWide(row.spec->display_name);
            if (fmt_item_) {
                rt_->DrawTextW(nm.c_str(), static_cast<UINT32>(nm.size()), fmt_item_,
                               D2D1::RectF(32.0f, ry, w - 10.0f, ry + kRowH), br);
            }
        }
    }
    rt_->PopAxisAlignedClip();

    /* 4. 底部說明預覽區 */
    br->SetColor(rpa::theme::kBorderSubtle.ToD2D());
    rt_->DrawLine(D2D1::Point2F(0, list_bot + 0.5f), D2D1::Point2F(w, list_bot + 0.5f), br, 1.0f);

    const NodeSpec* preview_spec = nullptr;
    if (selected_row_ >= 0 && selected_row_ < static_cast<int>(rows_.size())) {
        preview_spec = rows_[static_cast<size_t>(selected_row_)].spec;
    }
    if (fmt_small_) {
        if (preview_spec) {
            br->SetColor(rpa::theme::kTextPrimary.ToD2D());
            std::wstring title = rpa::Utf8ToWide(preview_spec->display_name + "  [" + preview_spec->module_id + "]");
            rt_->DrawTextW(title.c_str(), static_cast<UINT32>(title.size()), fmt_small_,
                           D2D1::RectF(10.0f, list_bot + 8.0f, w - 10.0f, list_bot + 26.0f), br);

            std::string desc = preview_spec->description.empty()
                ? "雙擊或拖曳至畫布即可新增節點"
                : preview_spec->description;
            std::wstring wdesc = rpa::Utf8ToWide(desc);
            br->SetColor(rpa::theme::kTextSecondary.ToD2D());
            rt_->DrawTextW(wdesc.c_str(), static_cast<UINT32>(wdesc.size()), fmt_small_,
                           D2D1::RectF(10.0f, list_bot + 28.0f, w - 10.0f, h - 6.0f), br);
        } else {
            br->SetColor(rpa::theme::kTextDisabled.ToD2D());
            std::wstring tip = L"雙擊項目或拖曳至畫布新增節點";
            rt_->DrawTextW(tip.c_str(), static_cast<UINT32>(tip.size()), fmt_small_,
                           D2D1::RectF(10.0f, list_bot + 12.0f, w - 10.0f, h - 8.0f), br);
        }
    }

    /* 右側面板分隔線 */
    br->SetColor(rpa::theme::kBorderSubtle.ToD2D());
    rt_->DrawLine(D2D1::Point2F(w - 0.5f, 0), D2D1::Point2F(w - 0.5f, h), br, 1.0f);

    SafeRel(br);
    if (rt_->EndDraw() == D2DERR_RECREATE_TARGET) DiscardResources();
}

LRESULT CALLBACK ModuleBrowser::WndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    auto* self = reinterpret_cast<ModuleBrowser*>(::GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    if (msg == WM_CREATE) {
        auto* cs = reinterpret_cast<CREATESTRUCTW*>(lParam);
        self = static_cast<ModuleBrowser*>(cs->lpCreateParams);
        ::SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
    }
    return self ? self->HandleMessage(msg, wParam, lParam) : ::DefWindowProcW(hwnd, msg, wParam, lParam);
}

LRESULT ModuleBrowser::HandleMessage(UINT msg, WPARAM wParam, LPARAM lParam) {
    switch (msg) {
        case WM_PAINT: {
            PAINTSTRUCT ps{};
            ::BeginPaint(hwnd_, &ps);
            Render();
            ::EndPaint(hwnd_, &ps);
            return 0;
        }
        case WM_CTLCOLOREDIT: {
            HDC hdc = reinterpret_cast<HDC>(wParam);
            ::SetTextColor(hdc, rpa::theme::kTextPrimary.ToColorRef());
            ::SetBkColor(hdc, rpa::theme::kBgInput.ToColorRef());
            return reinterpret_cast<LRESULT>(edit_brush_);
        }
        case WM_COMMAND: {
            if (LOWORD(wParam) == IDC_BROWSER_SEARCH && HIWORD(wParam) == EN_CHANGE) {
                int len = ::GetWindowTextLengthW(edit_search_);
                std::wstring wbuf(static_cast<size_t>(len + 1), L'\0');
                int got = ::GetWindowTextW(edit_search_, wbuf.data(), len + 1);
                wbuf.resize(static_cast<size_t>(got > 0 ? got : 0));
                search_utf8_ = rpa::WideToUtf8(wbuf);
                scroll_y_ = 0.0f;
                RebuildRows();
                Invalidate();
                return 0;
            }
            break;
        }
        case WM_MOUSEWHEEL: {
            short delta = GET_WHEEL_DELTA_WPARAM(wParam);
            scroll_y_ -= (delta > 0 ? 32.0f : -32.0f);
            Invalidate();
            return 0;
        }
        case WM_MOUSEMOVE: {
            int sx = static_cast<int>(static_cast<short>(LOWORD(lParam)));
            int sy = static_cast<int>(static_cast<short>(HIWORD(lParam)));
            if (maybe_drag_ && drag_spec_) {
                if (std::abs(sx - drag_start_.x) > 6 || std::abs(sy - drag_start_.y) > 6) {
                    dragging_ = true;
                    ::SetCursor(::LoadCursorW(nullptr, IDC_HAND));
                }
                return 0;
            }
            float dy = rpa::theme::UnscaleDipF(static_cast<float>(sy), dpi_);
            int idx = HitTestRow(dy);
            if (idx != hover_row_) {
                hover_row_ = idx;
                Invalidate();
            }
            return 0;
        }
        case WM_LBUTTONDOWN: {
            ::SetFocus(hwnd_);
            int sx = static_cast<int>(static_cast<short>(LOWORD(lParam)));
            int sy = static_cast<int>(static_cast<short>(HIWORD(lParam)));
            float dy = rpa::theme::UnscaleDipF(static_cast<float>(sy), dpi_);
            int idx = HitTestRow(dy);
            selected_row_ = idx;
            if (idx >= 0) {
                const auto& row = rows_[static_cast<size_t>(idx)];
                if (row.is_category) {
                    if (search_utf8_.empty()) {
                        if (collapsed_cats_.count(row.category_name)) {
                            collapsed_cats_.erase(row.category_name);
                        } else {
                            collapsed_cats_.insert(row.category_name);
                        }
                        RebuildRows();
                    }
                } else if (row.spec) {
                    maybe_drag_ = true;
                    dragging_   = false;
                    drag_start_ = { sx, sy };
                    drag_spec_  = row.spec;
                    ::SetCapture(hwnd_);
                }
            }
            Invalidate();
            return 0;
        }
        case WM_LBUTTONUP: {
            if (maybe_drag_) {
                ::ReleaseCapture();
                if (dragging_ && drag_spec_ && on_drop_) {
                    POINT pt{
                        static_cast<int>(static_cast<short>(LOWORD(lParam))),
                        static_cast<int>(static_cast<short>(HIWORD(lParam)))
                    };
                    ::ClientToScreen(hwnd_, &pt);
                    on_drop_(*drag_spec_, pt);
                }
                maybe_drag_ = false;
                dragging_   = false;
                drag_spec_  = nullptr;
                ::SetCursor(::LoadCursorW(nullptr, IDC_ARROW));
            }
            return 0;
        }
        case WM_LBUTTONDBLCLK: {
            int sy = static_cast<int>(static_cast<short>(HIWORD(lParam)));
            float dy = rpa::theme::UnscaleDipF(static_cast<float>(sy), dpi_);
            int idx = HitTestRow(dy);
            if (idx >= 0 && !rows_[static_cast<size_t>(idx)].is_category && rows_[static_cast<size_t>(idx)].spec) {
                if (on_add_) on_add_(*rows_[static_cast<size_t>(idx)].spec);
            }
            return 0;
        }
    }
    return ::DefWindowProcW(hwnd_, msg, wParam, lParam);
}

} /* namespace rpa::studio */
