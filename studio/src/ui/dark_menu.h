#ifndef RPA_STUDIO_DARK_MENU_H
#define RPA_STUDIO_DARK_MENU_H

/*
 * dark_menu.h — Win32 MF_OWNERDRAW 深色彈出選單繪製工具
 */

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

#include <string>
#include <vector>

namespace rpa::studio {

struct DarkMenuItemData {
    std::wstring text;
    std::wstring shortcut;
    bool         is_separator = false;
    bool         checked      = false;
    bool         disabled     = false;
};

/* 深色選單容器：自動管理項目資料與 GDI 字型生命週期 */
class DarkPopupMenu {
public:
    DarkPopupMenu();
    ~DarkPopupMenu();

    DarkPopupMenu(const DarkPopupMenu&) = delete;
    DarkPopupMenu& operator=(const DarkPopupMenu&) = delete;

    HMENU Handle() const noexcept { return hmenu_; }
    void  Reset(UINT dpi = 96);

    void AddItem(UINT id, const std::wstring& text, const std::wstring& shortcut = L"",
                 bool checked = false, bool disabled = false);
    void AddSubMenu(const std::wstring& text, DarkPopupMenu& sub);
    void AddSeparator();

    UINT Track(HWND owner, int screen_x, int screen_y);

    /* 在宿主 WndProc 轉送 WM_MEASUREITEM / WM_DRAWITEM */
    static bool HandleMeasureItem(HWND hwnd, MEASUREITEMSTRUCT* mis, UINT dpi);
    static bool HandleDrawItem(HWND hwnd, const DRAWITEMSTRUCT* dis, UINT dpi);

private:
    HMENU                          hmenu_ = nullptr;
    UINT                           dpi_   = 96;
    std::vector<DarkMenuItemData*> owned_items_;
};

} /* namespace rpa::studio */

#endif /* RPA_STUDIO_DARK_MENU_H */
