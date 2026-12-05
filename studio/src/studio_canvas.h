#ifndef RPA_STUDIO_CANVAS_H
#define RPA_STUDIO_CANVAS_H

/*
 * studio_canvas.h — Direct2D / DirectWrite 節點式工作流畫布
 *
 * 規範依據：docs/ARCHITECTURE.md (v1.1) 第 5、7、9 節
 */

#include "studio_document.h"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <d2d1.h>
#include <dwrite.h>

#include <functional>
#include <string>
#include <unordered_map>

namespace rpa::studio {

enum class NodeExecVisualState {
    Idle = 0,
    Running,
    Succeeded,
    Failed
};

class StudioCanvas {
public:
    using StatusCallback = std::function<void(const std::string& msg)>;

    StudioCanvas(StudioDocument* doc, const NodeCatalog* catalog);
    ~StudioCanvas();

    bool Create(HWND parent, HINSTANCE hInst, int x, int y, int w, int h);
    HWND Handle() const noexcept { return hwnd_; }
    void Resize(int x, int y, int w, int h);
    void Invalidate();

    void SetStatusCallback(StatusCallback cb) { status_cb_ = std::move(cb); }
    void SetNodeExecState(const std::string& node_id, NodeExecVisualState st);
    void ClearAllNodeExecStates();
    void ResetViewport();

    void OpenSelectedOrNodeConfig(const std::string& node_id);

private:
    struct PortHit {
        std::string node_id;
        std::string port_id;
        bool        is_exec   = false;
        bool        is_output = false;
        D2D1_POINT_2F world_pos{};
    };

    static LRESULT CALLBACK WndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam);
    LRESULT HandleMessage(UINT msg, WPARAM wParam, LPARAM lParam);

    bool EnsureD2DResources();
    void DiscardD2DResources();
    void Render();

    D2D1_POINT_2F ScreenToWorld(int sx, int sy) const;
    float         ComputeNodeHeight(const DocNode& node, const NodeSpec& spec) const;
    std::vector<PortHit> CollectNodePorts(const DocNode& node, const NodeSpec& spec) const;
    bool          HitTestPort(D2D1_POINT_2F world_pt, PortHit& out_hit) const;
    std::string   HitTestNode(D2D1_POINT_2F world_pt) const;

    void ShowNodeContextMenu(const std::string& node_id, int screen_x, int screen_y);
    void ShowCanvasContextMenu(D2D1_POINT_2F world_pt, int screen_x, int screen_y);
    void ReportStatus(const std::string& msg);

    StudioDocument*    doc_     = nullptr;
    const NodeCatalog* catalog_ = nullptr;
    HWND               hwnd_    = nullptr;
    StatusCallback     status_cb_;

    ID2D1Factory*          d2d_factory_   = nullptr;
    ID2D1HwndRenderTarget* render_target_ = nullptr;
    IDWriteFactory*        dwrite_factory_= nullptr;
    IDWriteTextFormat*     text_title_    = nullptr;
    IDWriteTextFormat*     text_port_     = nullptr;

    std::string selected_node_id_;
    bool        dragging_node_ = false;
    bool        panning_       = false;
    bool        wiring_        = false;
    PortHit     wire_start_{};
    D2D1_POINT_2F wire_cursor_world_{};
    D2D1_POINT_2F drag_offset_world_{};
    POINT       last_mouse_screen_{};

    std::unordered_map<std::string, NodeExecVisualState> exec_states_;
};

} /* namespace rpa::studio */

#endif /* RPA_STUDIO_CANVAS_H */
