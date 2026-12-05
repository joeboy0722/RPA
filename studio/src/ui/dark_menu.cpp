#include "dark_menu.h"
#include "rpa_dpi_utils.h"
#include "rpa_theme_tokens.h"

namespace rpa::studio {
namespace {

constexpr ULONG_PTR kDarkMenuMagic = 0x5250414D; /* "RPAM" */

struct DarkMenuTag {
    ULONG_PTR        magic = kDarkMenuMagic;
    DarkMenuItemData data;
};

} /* namespace */

DarkPopupMenu::DarkPopupMenu() {
    hmenu_ = ::CreatePopupMenu();
}

DarkPopupMenu::~DarkPopupMenu() {
    for (auto* p : owned_items_) {
        delete reinterpret_cast<DarkMenuTag*>(p);
    }
    owned_items_.clear();
    if (hmenu_) {
        ::DestroyMenu(hmenu_);
        hmenu_ = nullptr;
    }
}

void DarkPopupMenu::Reset(UINT dpi) {
    dpi_ = dpi;
    for (auto* p : owned_items_) {
        delete reinterpret_cast<DarkMenuTag*>(p);
    }
    owned_items_.clear();
    if (hmenu_) ::DestroyMenu(hmenu_);
    hmenu_ = ::CreatePopupMenu();
}

void DarkPopupMenu::AddItem(UINT id, const std::wstring& text, const std::wstring& shortcut,
                            bool checked, bool disabled) {
    auto* tag = new DarkMenuTag();
    tag->data.text         = text;
    tag->data.shortcut     = shortcut;
    tag->data.checked      = checked;
    tag->data.disabled     = disabled;
    owned_items_.push_back(reinterpret_cast<DarkMenuItemData*>(tag));

    UINT flags = MF_OWNERDRAW | (disabled ? MF_GRAYED : MF_ENABLED) | (checked ? MF_CHECKED : 0);
    ::AppendMenuW(hmenu_, flags, id, reinterpret_cast<LPCWSTR>(tag));
}

void DarkPopupMenu::AddSubMenu(const std::wstring& text, DarkPopupMenu& sub) {
    auto* tag = new DarkMenuTag();
    tag->data.text = text;
    owned_items_.push_back(reinterpret_cast<DarkMenuItemData*>(tag));
    ::AppendMenuW(hmenu_, MF_OWNERDRAW | MF_POPUP,
                  reinterpret_cast<UINT_PTR>(sub.Handle()),
                  reinterpret_cast<LPCWSTR>(tag));
}

void DarkPopupMenu::AddSeparator() {
    auto* tag = new DarkMenuTag();
    tag->data.is_separator = true;
    owned_items_.push_back(reinterpret_cast<DarkMenuItemData*>(tag));
    ::AppendMenuW(hmenu_, MF_OWNERDRAW | MF_SEPARATOR, 0, reinterpret_cast<LPCWSTR>(tag));
}

UINT DarkPopupMenu::Track(HWND owner, int screen_x, int screen_y) {
    return static_cast<UINT>(::TrackPopupMenu(
        hmenu_, TPM_RETURNCMD | TPM_RIGHTBUTTON, screen_x, screen_y, 0, owner, nullptr
    ));
}

bool DarkPopupMenu::HandleMeasureItem(HWND hwnd, MEASUREITEMSTRUCT* mis, UINT dpi) {
    if (!mis || mis->CtlType != ODT_MENU || !mis->itemData) return false;
    auto* tag = reinterpret_cast<const DarkMenuTag*>(mis->itemData);
    if (tag->magic != kDarkMenuMagic) return false;

    if (tag->data.is_separator) {
        mis->itemWidth  = static_cast<UINT>(rpa::theme::ScaleDip(140, dpi));
        mis->itemHeight = static_cast<UINT>(rpa::theme::ScaleDip(9, dpi));
        return true;
    }

    HDC hdc = ::GetDC(hwnd);
    HFONT font = rpa::theme::CreateScaledUiFont(dpi, 12.0f);
    HGDIOBJ old = ::SelectObject(hdc, font);

    SIZE sz_txt{};
    ::GetTextExtentPoint32W(hdc, tag->data.text.c_str(), static_cast<int>(tag->data.text.size()), &sz_txt);
    int sc_w = 0;
    if (!tag->data.shortcut.empty()) {
        SIZE sz_sc{};
        ::GetTextExtentPoint32W(hdc, tag->data.shortcut.c_str(), static_cast<int>(tag->data.shortcut.size()), &sz_sc);
        sc_w = sz_sc.cx + rpa::theme::ScaleDip(24, dpi);
    }

    ::SelectObject(hdc, old);
    ::DeleteObject(font);
    ::ReleaseDC(hwnd, hdc);

    mis->itemWidth  = static_cast<UINT>(sz_txt.cx + sc_w + rpa::theme::ScaleDip(52, dpi));
    mis->itemHeight = static_cast<UINT>(rpa::theme::ScaleDip(26, dpi));
    return true;
}

bool DarkPopupMenu::HandleDrawItem(HWND /*hwnd*/, const DRAWITEMSTRUCT* dis, UINT dpi) {
    if (!dis || dis->CtlType != ODT_MENU || !dis->itemData) return false;
    auto* tag = reinterpret_cast<const DarkMenuTag*>(dis->itemData);
    if (tag->magic != kDarkMenuMagic) return false;

    HDC hdc = dis->hDC;
    RECT rc = dis->rcItem;

    HBRUSH bg_br = ::CreateSolidBrush(
        (dis->itemState & ODS_SELECTED) && !tag->data.is_separator && !tag->data.disabled
            ? rpa::theme::kSurfaceHover.ToColorRef()
            : rpa::theme::kBgElevated.ToColorRef()
    );
    ::FillRect(hdc, &rc, bg_br);
    ::DeleteObject(bg_br);

    if (tag->data.is_separator) {
        int cy = (rc.top + rc.bottom) / 2;
        HPEN pen = ::CreatePen(PS_SOLID, 1, rpa::theme::kBorderSubtle.ToColorRef());
        HGDIOBJ old = ::SelectObject(hdc, pen);
        ::MoveToEx(hdc, rc.left + rpa::theme::ScaleDip(8, dpi), cy, nullptr);
        ::LineTo(hdc, rc.right - rpa::theme::ScaleDip(8, dpi), cy);
        ::SelectObject(hdc, old);
        ::DeleteObject(pen);
        return true;
    }

    ::SetBkMode(hdc, TRANSPARENT);
    COLORREF txt_col = tag->data.disabled
        ? rpa::theme::kTextDisabled.ToColorRef()
        : rpa::theme::kTextPrimary.ToColorRef();
    ::SetTextColor(hdc, txt_col);

    if (tag->data.checked) {
        HFONT ifont = rpa::theme::CreateScaledIconFont(dpi, 11.0f);
        HGDIOBJ old_i = ::SelectObject(hdc, ifont);
        ::SetTextColor(hdc, rpa::theme::kAccent.ToColorRef());
        RECT chk_rc{ rc.left + rpa::theme::ScaleDip(6, dpi), rc.top, rc.left + rpa::theme::ScaleDip(24, dpi), rc.bottom };
        wchar_t ch = rpa::theme::IconGlyph::Check;
        ::DrawTextW(hdc, &ch, 1, &chk_rc, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
        ::SelectObject(hdc, old_i);
        ::DeleteObject(ifont);
        ::SetTextColor(hdc, txt_col);
    }

    HFONT font = rpa::theme::CreateScaledUiFont(dpi, 12.0f);
    HGDIOBJ old_f = ::SelectObject(hdc, font);

    RECT txt_rc{ rc.left + rpa::theme::ScaleDip(26, dpi), rc.top, rc.right - rpa::theme::ScaleDip(16, dpi), rc.bottom };
    ::DrawTextW(hdc, tag->data.text.c_str(), -1, &txt_rc, DT_LEFT | DT_VCENTER | DT_SINGLELINE);

    if (!tag->data.shortcut.empty()) {
        ::SetTextColor(hdc, rpa::theme::kTextSecondary.ToColorRef());
        ::DrawTextW(hdc, tag->data.shortcut.c_str(), -1, &txt_rc, DT_RIGHT | DT_VCENTER | DT_SINGLELINE);
    }

    ::SelectObject(hdc, old_f);
    ::DeleteObject(font);
    return true;
}

} /* namespace rpa::studio */
