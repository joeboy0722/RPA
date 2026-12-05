#ifndef RPA_STUDIO_STATUS_BAR_H
#define RPA_STUDIO_STATUS_BAR_H

/*
 * status_bar.h — Studio 底部深色狀態列（D2D 繪製，24 DIP）
 */

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <d2d1.h>
#include <dwrite.h>

#include <string>

namespace rpa::studio {

struct StatusBarMetrics {
    std::string status_text   = "就緒";
    bool        is_running    = false;
    bool        is_error      = false;
    size_t      node_count    = 0;
    size_t      edge_count    = 0;
    size_t      selected_count = 0;
    float       cursor_x      = 0.0f;
    float       cursor_y      = 0.0f;
    float       zoom          = 1.0f;
    int64_t     elapsed_ms    = -1;
};

class StatusBar {
public:
    StatusBar() = default;
    ~StatusBar();

    bool Create(HWND parent, HINSTANCE hInst, int x, int y, int w, int h);
    void Resize(int x, int y, int w, int h);
    void Invalidate();
    void UpdateMetrics(const StatusBarMetrics& m);

private:
    static LRESULT CALLBACK WndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam);
    bool EnsureResources();
    void DiscardResources();
    void Render();

    HWND                   hwnd_ = nullptr;
    UINT                   dpi_  = 96;
    StatusBarMetrics       metrics_{};

    ID2D1Factory*          d2d_  = nullptr;
    ID2D1HwndRenderTarget* rt_   = nullptr;
    IDWriteFactory*        dw_   = nullptr;
    IDWriteTextFormat*     fmt_  = nullptr;
};

} /* namespace rpa::studio */

#endif /* RPA_STUDIO_STATUS_BAR_H */
