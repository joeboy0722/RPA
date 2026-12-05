#ifndef RPA_STUDIO_COMMAND_BAR_H
#define RPA_STUDIO_COMMAND_BAR_H

/*
 * command_bar.h — Studio 頂部深色命令列（D2D 繪製，38 DIP）
 */

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <d2d1.h>
#include <dwrite.h>

#include <functional>
#include <string>
#include <vector>

namespace rpa::studio {

enum class CommandAction {
    MenuFile = 1,
    MenuEdit,
    MenuView,
    MenuRun,
    Undo,
    Redo,
    Run,
    Cancel,
    FitView,
    ZoomPreset,
    AddNote,
    ToggleVariables
};

class CommandBar {
public:
    using ActionCallback = std::function<void(CommandAction act, RECT item_screen_rect)>;

    CommandBar() = default;
    ~CommandBar();

    bool Create(HWND parent, HINSTANCE hInst, int x, int y, int w, int h);
    void Resize(int x, int y, int w, int h);
    void Invalidate();
    HWND Handle() const noexcept { return hwnd_; }

    void SetActionCallback(ActionCallback cb) { on_action_ = std::move(cb); }
    void SetState(bool is_running, bool can_undo, bool can_redo, float zoom, const std::string& status_text);

private:
    struct ItemRect {
        CommandAction action;
        D2D1_RECT_F   rect{};
        std::wstring  label;
        wchar_t       glyph = 0;
        bool          is_menu    = false;
        bool          is_primary = false;
        bool          is_danger  = false;
        bool          disabled   = false;
    };

    static LRESULT CALLBACK WndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam);
    LRESULT HandleMessage(UINT msg, WPARAM wParam, LPARAM lParam);

    bool EnsureResources();
    void DiscardResources();
    void RebuildLayout();
    void Render();
    int  HitTest(float dip_x, float dip_y) const;

    HWND                  hwnd_         = nullptr;
    UINT                  dpi_          = 96;
    ActionCallback        on_action_;

    ID2D1Factory*         d2d_          = nullptr;
    ID2D1HwndRenderTarget* rt_          = nullptr;
    IDWriteFactory*       dw_           = nullptr;
    IDWriteTextFormat*    txt_fmt_      = nullptr;
    IDWriteTextFormat*    icon_fmt_     = nullptr;

    std::vector<ItemRect> items_;
    int                   hover_idx_    = -1;
    int                   pressed_idx_  = -1;
    bool                  tracking_     = false;

    bool                  is_running_   = false;
    bool                  can_undo_     = false;
    bool                  can_redo_     = false;
    float                 zoom_         = 1.0f;
    std::string           status_text_  = "就緒";
};

} /* namespace rpa::studio */

#endif /* RPA_STUDIO_COMMAND_BAR_H */
