#ifndef RPA_STUDIO_CANVAS_H
#define RPA_STUDIO_CANVAS_H

/*
 * studio_canvas.h — Direct2D / DirectWrite 節點式工作流畫布
 *
 * 規範依據：docs/ARCHITECTURE.md (v1.1) 第 5、7、9 節
 *           docs/UI_UX_REFACTOR_PLAN.md 第 5 節（U3 視覺與互動 + U4 執行動畫回饋）
 */

#include "studio_document.h"
#include "studio_undo.h"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <d2d1.h>
#include <dwrite.h>

#include <functional>
#include <set>
#include <string>
#include <unordered_map>
#include <vector>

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
    void SetSelectionCallback(std::function<void(const std::string& node_id, const std::string& note_id, size_t total_sel)> cb) {
        sel_cb_ = std::move(cb);
    }
    void SetCursorCallback(std::function<void(float wx, float wy)> cb) { cursor_cb_ = std::move(cb); }
    void SetDocumentChangedCallback(std::function<void()> cb) { doc_changed_cb_ = std::move(cb); }
    void SetUndoStack(UndoStack* undo) { undo_ = undo; }

    /* U4：執行狀態、耗時與錯誤回饋 */
    void SetNodeExecState(const std::string& node_id, NodeExecVisualState st);
    void SetNodeDurationMs(const std::string& node_id, int64_t ms);
    void SetNodeErrorText(const std::string& node_id, const std::string& err);
    void ClearAllNodeExecStates();
    void SetReadOnly(bool ro);

    /* 視口與快捷操作 */
    void ResetViewport();
    void FitView();
    void FocusSelected();
    void FocusNode(const std::string& node_id);
    void SetZoom(float z);
    void ToggleMinimap();

    void AddNodeAtViewportCenter(const NodeSpec& spec);
    void AddNodeAtScreenPos(const NodeSpec& spec, POINT screen_pt);
    void AddNoteAtViewportCenter();

    void CopySelection();
    void PasteClipboard();
    void DuplicateSelection();
    void SelectAll();
    void DeleteSelection();
    size_t SelectedCount() const noexcept { return selected_nodes_.size() + (selected_note_id_.empty() ? 0 : 1); }

    void OpenSelectedOrNodeConfig(const std::string& node_id);

private:
    struct PortHit {
        std::string   node_id;
        std::string   port_id;
        std::string   display_name;
        uint32_t      data_type = RPA_TYPE_ANY;
        std::string   custom_type_name;
        uint32_t      custom_type_version = 0;
        bool          is_exec   = false;
        bool          is_output = false;
        D2D1_POINT_2F world_pos{};
    };

    struct EdgeHit {
        bool        valid   = false;
        bool        is_flow = false;
        std::string from_node;
        std::string from_port;
        std::string to_node;
        std::string to_port;
    };

    static LRESULT CALLBACK WndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam);
    static LRESULT CALLBACK QuickSearchEditProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam,
                                                  UINT_PTR uIdSubclass, DWORD_PTR dwRefData);
    LRESULT HandleMessage(UINT msg, WPARAM wParam, LPARAM lParam);

    bool EnsureD2DResources();
    void DiscardD2DResources();
    void Render();
    void RenderMinimap(float view_w_dip, float view_h_dip);
    void RenderQuickAddPopup(float view_w_dip, float view_h_dip);

    D2D1_POINT_2F ScreenPxToDip(int sx, int sy) const;
    D2D1_POINT_2F DipToWorld(float dx, float dy) const;
    D2D1_POINT_2F ScreenPxToWorld(int sx, int sy) const;

    float         ComputeNodeWidth(const DocNode& node, const NodeSpec& spec) const;
    float         ComputeNodeHeight(const DocNode& node, const NodeSpec& spec) const;
    std::vector<PortHit> CollectNodePorts(const DocNode& node, const NodeSpec& spec) const;
    bool          IsPortCompatibleWithWireStart(const PortHit& cand) const;
    bool          HitTestPort(D2D1_POINT_2F world_pt, PortHit& out_hit) const;
    std::string   HitTestNode(D2D1_POINT_2F world_pt) const;
    std::string   HitTestNote(D2D1_POINT_2F world_pt, bool* out_on_resize_handle = nullptr) const;
    EdgeHit       HitTestEdge(D2D1_POINT_2F world_pt) const;

    void          OpenQuickAdd(D2D1_POINT_2F world_pt, float dip_x, float dip_y, bool from_wire);
    void          CloseQuickAdd();
    void          RebuildQuickAddMatches();
    void          ConfirmQuickAdd(size_t idx);

    void ShowNodeContextMenu(const std::string& node_id, int screen_x, int screen_y);
    void ShowEdgeContextMenu(const EdgeHit& eh, int screen_x, int screen_y);
    void NotifySelectionChanged();
    void ReportStatus(const std::string& msg);
    void UpdateAnimTimerState();

    StudioDocument*    doc_     = nullptr;
    const NodeCatalog* catalog_ = nullptr;
    UndoStack*         undo_    = nullptr;
    HWND               hwnd_    = nullptr;
    HINSTANCE          hinst_   = nullptr;
    UINT               dpi_     = 96;

    StatusCallback status_cb_;
    std::function<void(const std::string&, const std::string&, size_t)> sel_cb_;
    std::function<void(float, float)> cursor_cb_;
    std::function<void()> doc_changed_cb_;

    ID2D1Factory*          d2d_factory_   = nullptr;
    ID2D1HwndRenderTarget* render_target_ = nullptr;
    ID2D1SolidColorBrush*  brush_         = nullptr;
    ID2D1BitmapBrush*      grid_brush_    = nullptr;
    ID2D1StrokeStyle*      dash_style_    = nullptr;
    IDWriteFactory*        dwrite_factory_= nullptr;
    IDWriteTextFormat*     text_title_    = nullptr;
    IDWriteTextFormat*     text_port_     = nullptr;
    IDWriteTextFormat*     text_small_    = nullptr;
    IDWriteTextFormat*     text_mono_     = nullptr;
    IDWriteTextFormat*     text_icon_     = nullptr;

    /* 選取與互動狀態 */
    std::set<std::string>  selected_nodes_;
    std::string            primary_selected_node_;
    std::string            selected_note_id_;
    EdgeHit                selected_edge_{};
    EdgeHit                hover_edge_{};
    std::string            hover_node_id_;

    bool                   dragging_nodes_   = false;
    bool                   dragging_note_    = false;
    bool                   resizing_note_    = false;
    bool                   panning_          = false;
    bool                   space_held_       = false;
    bool                   wiring_           = false;
    bool                   marquee_          = false;
    bool                   minimap_dragging_ = false;
    bool                   show_minimap_     = true;
    bool                   read_only_        = false;

    PortHit                wire_start_{};
    D2D1_POINT_2F          wire_cursor_world_{};
    D2D1_POINT_2F          marquee_start_world_{};
    D2D1_POINT_2F          marquee_end_world_{};
    D2D1_POINT_2F          drag_last_world_{};
    std::unordered_map<std::string, D2D1_POINT_2F> drag_orig_positions_;
    bool                   drag_pushed_undo_ = false;
    POINT                  last_mouse_px_{};

    /* 快速新增浮動面板 */
    bool                   quick_add_open_      = false;
    bool                   quick_add_from_wire_ = false;
    D2D1_POINT_2F          quick_add_world_{};
    float                  quick_add_dip_x_     = 0.0f;
    float                  quick_add_dip_y_     = 0.0f;
    HWND                   quick_edit_          = nullptr;
    HFONT                  quick_edit_font_     = nullptr;
    HBRUSH                 quick_edit_brush_    = nullptr;
    std::string            quick_query_;
    std::vector<const NodeSpec*> quick_matches_;
    int                    quick_sel_idx_       = 0;

    /* 執行視覺回饋（U4） */
    std::unordered_map<std::string, NodeExecVisualState> exec_states_;
    std::unordered_map<std::string, int64_t>             node_durations_;
    std::unordered_map<std::string, std::string>         node_errors_;
    bool                   anim_timer_on_ = false;
    float                  anim_phase_    = 0.0f;
};

} /* namespace rpa::studio */

#endif /* RPA_STUDIO_CANVAS_H */
