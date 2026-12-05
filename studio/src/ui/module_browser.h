#ifndef RPA_STUDIO_MODULE_BROWSER_H
#define RPA_STUDIO_MODULE_BROWSER_H

/*
 * module_browser.h — 左側深色模塊瀏覽器（分類樹 + 即時搜尋 + 拖放新增 + 說明卡）
 */

#include "studio_catalog.h"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <d2d1.h>
#include <dwrite.h>

#include <functional>
#include <set>
#include <string>
#include <vector>

namespace rpa::studio {

class ModuleBrowser {
public:
    using AddNodeCallback   = std::function<void(const NodeSpec& spec)>;
    using DropNodeCallback  = std::function<void(const NodeSpec& spec, POINT screen_pt)>;

    ModuleBrowser(const NodeCatalog* catalog);
    ~ModuleBrowser();

    bool Create(HWND parent, HINSTANCE hInst, int x, int y, int w, int h);
    void Resize(int x, int y, int w, int h);
    void Invalidate();
    void RefreshCatalog();
    HWND Handle() const noexcept { return hwnd_; }

    void SetAddNodeCallback(AddNodeCallback cb)   { on_add_  = std::move(cb); }
    void SetDropNodeCallback(DropNodeCallback cb) { on_drop_ = std::move(cb); }

private:
    struct FlatRow {
        bool            is_category = false;
        std::string     category_name;
        int             item_count  = 0;
        const NodeSpec* spec        = nullptr;
    };

    static LRESULT CALLBACK WndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam);
    LRESULT HandleMessage(UINT msg, WPARAM wParam, LPARAM lParam);

    bool EnsureResources();
    void DiscardResources();
    void RebuildRows();
    void Render();
    int  HitTestRow(float dip_y) const;

    const NodeCatalog*    catalog_ = nullptr;
    HWND                  hwnd_    = nullptr;
    HWND                  edit_search_ = nullptr;
    HFONT                 edit_font_   = nullptr;
    HBRUSH                edit_brush_  = nullptr;
    UINT                  dpi_         = 96;

    ID2D1Factory*         d2d_         = nullptr;
    ID2D1HwndRenderTarget* rt_         = nullptr;
    IDWriteFactory*       dw_          = nullptr;
    IDWriteTextFormat*    fmt_hdr_     = nullptr;
    IDWriteTextFormat*    fmt_item_    = nullptr;
    IDWriteTextFormat*    fmt_small_   = nullptr;
    IDWriteTextFormat*    fmt_icon_    = nullptr;

    std::string           search_utf8_;
    std::set<std::string> collapsed_cats_;
    std::vector<FlatRow>  rows_;
    int                   selected_row_ = -1;
    int                   hover_row_    = -1;
    float                 scroll_y_     = 0.0f;

    bool                  maybe_drag_   = false;
    bool                  dragging_     = false;
    POINT                 drag_start_   {};
    const NodeSpec*       drag_spec_    = nullptr;

    AddNodeCallback       on_add_;
    DropNodeCallback      on_drop_;
};

} /* namespace rpa::studio */

#endif /* RPA_STUDIO_MODULE_BROWSER_H */
