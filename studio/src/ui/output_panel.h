#ifndef RPA_STUDIO_OUTPUT_PANEL_H
#define RPA_STUDIO_OUTPUT_PANEL_H

/*
 * output_panel.h — Studio 底部可收合「輸出」與「問題」雙頁籤面板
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

enum class OutputSeverity {
    Info = 0,
    Success,
    Warning,
    Error
};

struct OutputEntry {
    std::string    timestamp;
    OutputSeverity severity = OutputSeverity::Info;
    std::string    node_id;
    std::string    message;
};

class OutputPanel {
public:
    using FocusNodeCallback = std::function<void(const std::string& node_id)>;
    using CollapseCallback  = std::function<void(bool collapsed)>;

    OutputPanel() = default;
    ~OutputPanel();

    bool Create(HWND parent, HINSTANCE hInst, int x, int y, int w, int h);
    void Resize(int x, int y, int w, int h);
    void Invalidate();
    HWND Handle() const noexcept { return hwnd_; }

    void SetFocusNodeCallback(FocusNodeCallback cb) { on_focus_node_ = std::move(cb); }
    void SetCollapseCallback(CollapseCallback cb)   { on_collapse_   = std::move(cb); }

    void AppendLog(OutputSeverity sev, const std::string& node_id, const std::string& msg);
    void ClearLogs();

    void SetProblems(std::vector<OutputEntry> problems);
    void ClearProblems();
    void SwitchToProblemsTab();
    void SwitchToOutputTab();

    bool IsCollapsed() const noexcept { return collapsed_; }
    void SetCollapsed(bool c);

private:
    static LRESULT CALLBACK WndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam);
    LRESULT HandleMessage(UINT msg, WPARAM wParam, LPARAM lParam);

    bool EnsureResources();
    void DiscardResources();
    void Render();

    HWND                   hwnd_ = nullptr;
    UINT                   dpi_  = 96;
    bool                   show_problems_ = false;
    bool                   collapsed_     = false;
    float                  scroll_y_      = 0.0f;

    std::vector<OutputEntry> logs_;
    std::vector<OutputEntry> problems_;

    ID2D1Factory*          d2d_       = nullptr;
    ID2D1HwndRenderTarget* rt_        = nullptr;
    IDWriteFactory*        dw_        = nullptr;
    IDWriteTextFormat*     fmt_hdr_   = nullptr;
    IDWriteTextFormat*     fmt_mono_  = nullptr;
    IDWriteTextFormat*     fmt_icon_  = nullptr;

    FocusNodeCallback      on_focus_node_;
    CollapseCallback       on_collapse_;
};

} /* namespace rpa::studio */

#endif /* RPA_STUDIO_OUTPUT_PANEL_H */
