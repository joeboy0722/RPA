#include "studio_canvas.h"
#include "rpa_module_ui_api.h"
#include "rpa_os_utils.h"

#include <algorithm>
#include <cmath>

namespace rpa::studio {
namespace {

constexpr float kNodeWidth    = 210.0f;
constexpr float kHeaderHeight = 28.0f;
constexpr float kRowHeight    = 22.0f;
constexpr float kBottomPad    = 8.0f;
constexpr float kPortHitRadius = 9.0f;

template <typename T>
void SafeRelease(T*& ptr) {
    if (ptr) {
        ptr->Release();
        ptr = nullptr;
    }
}

D2D1_COLOR_F ColorForDataType(uint32_t dt) {
    switch (dt) {
        case RPA_TYPE_BOOL:          return D2D1::ColorF(0.90f, 0.30f, 0.30f);
        case RPA_TYPE_INT64:         return D2D1::ColorF(0.25f, 0.80f, 0.65f);
        case RPA_TYPE_FLOAT64:       return D2D1::ColorF(0.40f, 0.85f, 0.30f);
        case RPA_TYPE_STRING:        return D2D1::ColorF(0.95f, 0.60f, 0.85f);
        case RPA_TYPE_POINT:
        case RPA_TYPE_RECT:          return D2D1::ColorF(0.95f, 0.75f, 0.25f);
        case RPA_TYPE_IMAGE:         return D2D1::ColorF(0.35f, 0.65f, 0.98f);
        case RPA_TYPE_WINDOW_HANDLE: return D2D1::ColorF(0.65f, 0.45f, 0.95f);
        default:                     return D2D1::ColorF(0.75f, 0.78f, 0.82f);
    }
}

struct UiResultBridge {
    bool        accepted = false;
    std::string config_json;
};

void RPA_CALL StudioUiResultCb(void* user_data, int32_t dialog_result, const char* cfg, size_t len) {
    auto* br = static_cast<UiResultBridge*>(user_data);
    if (!br) return;
    if (dialog_result == RPA_UI_CONFIRMED && cfg && len > 0) {
        br->accepted = true;
        br->config_json.assign(cfg, len);
    }
}

} /* namespace */

StudioCanvas::StudioCanvas(StudioDocument* doc, const NodeCatalog* catalog)
    : doc_(doc), catalog_(catalog) {}

StudioCanvas::~StudioCanvas() {
    DiscardD2DResources();
    SafeRelease(text_title_);
    SafeRelease(text_port_);
    SafeRelease(dwrite_factory_);
    SafeRelease(d2d_factory_);
}

bool StudioCanvas::Create(HWND parent, HINSTANCE hInst, int x, int y, int w, int h) {
    if (FAILED(::D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED, &d2d_factory_))) {
        return false;
    }
    if (FAILED(::DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED, __uuidof(IDWriteFactory),
        reinterpret_cast<IUnknown**>(&dwrite_factory_)))) {
        return false;
    }

    dwrite_factory_->CreateTextFormat(
        L"Microsoft JhengHei UI", nullptr, DWRITE_FONT_WEIGHT_SEMI_BOLD,
        DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL, 13.0f, L"zh-TW", &text_title_
    );
    dwrite_factory_->CreateTextFormat(
        L"Microsoft JhengHei UI", nullptr, DWRITE_FONT_WEIGHT_NORMAL,
        DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL, 11.5f, L"zh-TW", &text_port_
    );

    const wchar_t* cls_name = L"RpaStudioD2DCanvas";
    WNDCLASSEXW wc{};
    if (!::GetClassInfoExW(hInst, cls_name, &wc)) {
        wc.cbSize        = sizeof(WNDCLASSEXW);
        wc.style         = CS_DBLCLKS;
        wc.lpfnWndProc   = &StudioCanvas::WndProc;
        wc.hInstance     = hInst;
        wc.hCursor       = ::LoadCursorW(nullptr, IDC_ARROW);
        wc.lpszClassName = cls_name;
        if (!::RegisterClassExW(&wc)) return false;
    }

    hwnd_ = ::CreateWindowExW(
        0, cls_name, L"", WS_CHILD | WS_VISIBLE | WS_TABSTOP,
        x, y, w, h, parent, nullptr, hInst, this
    );
    return hwnd_ != nullptr;
}

void StudioCanvas::Resize(int x, int y, int w, int h) {
    if (!hwnd_) return;
    ::MoveWindow(hwnd_, x, y, w, h, TRUE);
    if (render_target_) {
        render_target_->Resize(D2D1::SizeU(static_cast<UINT32>(w > 1 ? w : 1),
                                           static_cast<UINT32>(h > 1 ? h : 1)));
    }
}

void StudioCanvas::Invalidate() {
    if (hwnd_) ::InvalidateRect(hwnd_, nullptr, FALSE);
}

void StudioCanvas::SetNodeExecState(const std::string& node_id, NodeExecVisualState st) {
    exec_states_[node_id] = st;
    Invalidate();
}

void StudioCanvas::ClearAllNodeExecStates() {
    exec_states_.clear();
    Invalidate();
}

void StudioCanvas::ResetViewport() {
    doc_->pan_x = 0.0f;
    doc_->pan_y = 0.0f;
    doc_->zoom  = 1.0f;
    Invalidate();
}

void StudioCanvas::ReportStatus(const std::string& msg) {
    if (status_cb_) status_cb_(msg);
}

bool StudioCanvas::EnsureD2DResources() {
    if (render_target_) return true;
    if (!hwnd_ || !d2d_factory_) return false;
    RECT rc{};
    ::GetClientRect(hwnd_, &rc);
    D2D1_SIZE_U sz = D2D1::SizeU(
        static_cast<UINT32>((rc.right - rc.left) > 1 ? (rc.right - rc.left) : 1),
        static_cast<UINT32>((rc.bottom - rc.top) > 1 ? (rc.bottom - rc.top) : 1)
    );
    HRESULT hr = d2d_factory_->CreateHwndRenderTarget(
        D2D1::RenderTargetProperties(),
        D2D1::HwndRenderTargetProperties(hwnd_, sz),
        &render_target_
    );
    return SUCCEEDED(hr);
}

void StudioCanvas::DiscardD2DResources() {
    SafeRelease(render_target_);
}

D2D1_POINT_2F StudioCanvas::ScreenToWorld(int sx, int sy) const {
    return D2D1::Point2F(
        (static_cast<float>(sx) - doc_->pan_x) / doc_->zoom,
        (static_cast<float>(sy) - doc_->pan_y) / doc_->zoom
    );
}

float StudioCanvas::ComputeNodeHeight(const DocNode& node, const NodeSpec& spec) const {
    auto vis_in  = doc_->GetVisibleInputPorts(node, spec);
    auto vis_out = doc_->GetVisibleOutputPorts(node, spec);
    size_t left_rows  = spec.exec_in.size() + vis_in.size();
    size_t right_rows = spec.exec_out.size() + vis_out.size();
    size_t rows = (left_rows > right_rows) ? left_rows : right_rows;
    if (rows == 0) rows = 1;
    return kHeaderHeight + static_cast<float>(rows) * kRowHeight + kBottomPad;
}

std::vector<StudioCanvas::PortHit> StudioCanvas::CollectNodePorts(const DocNode& node, const NodeSpec& spec) const {
    std::vector<PortHit> list;
    float y_left = node.y + kHeaderHeight + kRowHeight * 0.5f;
    for (const auto& ep : spec.exec_in) {
        list.push_back({ node.node_id, ep.exec_port_id, true, false, D2D1::Point2F(node.x, y_left) });
        y_left += kRowHeight;
    }
    for (const auto* p : doc_->GetVisibleInputPorts(node, spec)) {
        list.push_back({ node.node_id, p->port_id, false, false, D2D1::Point2F(node.x, y_left) });
        y_left += kRowHeight;
    }

    float y_right = node.y + kHeaderHeight + kRowHeight * 0.5f;
    for (const auto& ep : spec.exec_out) {
        list.push_back({ node.node_id, ep.exec_port_id, true, true, D2D1::Point2F(node.x + kNodeWidth, y_right) });
        y_right += kRowHeight;
    }
    for (const auto* p : doc_->GetVisibleOutputPorts(node, spec)) {
        list.push_back({ node.node_id, p->port_id, false, true, D2D1::Point2F(node.x + kNodeWidth, y_right) });
        y_right += kRowHeight;
    }
    return list;
}

bool StudioCanvas::HitTestPort(D2D1_POINT_2F world_pt, PortHit& out_hit) const {
    for (auto it = doc_->nodes.rbegin(); it != doc_->nodes.rend(); ++it) {
        const NodeSpec* spec = catalog_->Find(it->module_id);
        if (!spec) continue;
        for (const auto& ph : CollectNodePorts(*it, *spec)) {
            float dx = world_pt.x - ph.world_pos.x;
            float dy = world_pt.y - ph.world_pos.y;
            if ((dx * dx + dy * dy) <= (kPortHitRadius * kPortHitRadius)) {
                out_hit = ph;
                return true;
            }
        }
    }
    return false;
}

std::string StudioCanvas::HitTestNode(D2D1_POINT_2F world_pt) const {
    for (auto it = doc_->nodes.rbegin(); it != doc_->nodes.rend(); ++it) {
        const NodeSpec* spec = catalog_->Find(it->module_id);
        float h = spec ? ComputeNodeHeight(*it, *spec) : 70.0f;
        if (world_pt.x >= it->x && world_pt.x <= it->x + kNodeWidth &&
            world_pt.y >= it->y && world_pt.y <= it->y + h) {
            return it->node_id;
        }
    }
    return {};
}

void StudioCanvas::OpenSelectedOrNodeConfig(const std::string& node_id) {
    DocNode* node = doc_->FindNode(node_id);
    if (!node) return;
    const NodeSpec* spec = catalog_->Find(node->module_id);
    if (!spec) return;

    if (spec->ui_dll_path.empty()) {
        ReportStatus("此節點 (" + spec->display_name + ") 未配置專屬 Module UI DLL");
        return;
    }

    rpa::SafeLibrary ui_lib;
    std::string err;
    if (!ui_lib.Load(spec->ui_dll_path, &err)) {
        ReportStatus("無法載入 UI DLL: " + err);
        return;
    }
    auto qfn = ui_lib.GetSymbol<PFN_RpaModuleUi_QueryInterface>(RPA_MODULE_UI_QUERY_INTERFACE_SYMBOL);
    if (!qfn) {
        ReportStatus("UI DLL 未匯出 RpaModuleUi_QueryInterface");
        return;
    }
    RpaModuleUiVTable vt{};
    vt.struct_size = sizeof(RpaModuleUiVTable);
    if (qfn(RPA_ABI_VERSION_CURRENT, &vt) != RPA_OK || !vt.open_config_dialog) {
        ReportStatus("UI DLL ABI 不相容");
        return;
    }

    RpaUiTestContext tctx{};
    tctx.struct_size     = sizeof(RpaUiTestContext);
    tctx.module_dll_path = spec->dll_path.empty() ? nullptr : spec->dll_path.c_str();

    UiResultBridge bridge;
    vt.open_config_dialog(
        ::GetParent(hwnd_),
        node->config_json.data(),
        node->config_json.size(),
        &tctx,
        &StudioUiResultCb,
        &bridge
    );

    if (bridge.accepted) {
        node->config_json = std::move(bridge.config_json);
        ReportStatus("已更新節點設定: " + node->node_id);
        Invalidate();
    }
}

void StudioCanvas::ShowNodeContextMenu(const std::string& node_id, int screen_x, int screen_y) {
    DocNode* node = doc_->FindNode(node_id);
    if (!node) return;
    const NodeSpec* spec = catalog_->Find(node->module_id);
    if (!spec) return;

    HMENU menu = ::CreatePopupMenu();
    constexpr UINT ID_CFG = 10001;
    constexpr UINT ID_DEL = 10002;
    constexpr UINT ID_OPT_IN_BASE  = 11000;
    constexpr UINT ID_OPT_OUT_BASE = 12000;

    if (!spec->ui_dll_path.empty()) {
        ::AppendMenuW(menu, MF_STRING, ID_CFG, L"設定節點參數 (開啟 Module UI)...");
    }

    std::vector<std::string> opt_in_ids;
    for (const auto& p : spec->inputs) {
        if (!p.is_required) {
            UINT idx = static_cast<UINT>(opt_in_ids.size());
            opt_in_ids.push_back(p.port_id);
            UINT flags = MF_STRING | (node->visible_optional_inputs.count(p.port_id) ? MF_CHECKED : MF_UNCHECKED);
            std::wstring label = rpa::Utf8ToWide("顯示輸入端口: " + p.display_name + " (" + p.port_id + ")");
            ::AppendMenuW(menu, flags, ID_OPT_IN_BASE + idx, label.c_str());
        }
    }

    std::vector<std::string> opt_out_ids;
    for (const auto& p : spec->outputs) {
        if (!p.default_visible) {
            UINT idx = static_cast<UINT>(opt_out_ids.size());
            opt_out_ids.push_back(p.port_id);
            UINT flags = MF_STRING | (node->visible_optional_outputs.count(p.port_id) ? MF_CHECKED : MF_UNCHECKED);
            std::wstring label = rpa::Utf8ToWide("顯示輸出端口: " + p.display_name + " (" + p.port_id + ")");
            ::AppendMenuW(menu, flags, ID_OPT_OUT_BASE + idx, label.c_str());
        }
    }

    ::AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    ::AppendMenuW(menu, MF_STRING, ID_DEL, L"刪除節點");

    UINT cmd = static_cast<UINT>(::TrackPopupMenu(
        menu, TPM_RETURNCMD | TPM_RIGHTBUTTON, screen_x, screen_y, 0, hwnd_, nullptr
    ));
    ::DestroyMenu(menu);

    if (cmd == ID_CFG) {
        OpenSelectedOrNodeConfig(node_id);
    } else if (cmd == ID_DEL) {
        doc_->RemoveNode(node_id);
        if (selected_node_id_ == node_id) selected_node_id_.clear();
        Invalidate();
    } else if (cmd >= ID_OPT_IN_BASE && cmd < ID_OPT_IN_BASE + opt_in_ids.size()) {
        std::string err;
        if (!doc_->ToggleOptionalInput(node_id, opt_in_ids[cmd - ID_OPT_IN_BASE], &err)) {
            ReportStatus(err);
        }
        Invalidate();
    } else if (cmd >= ID_OPT_OUT_BASE && cmd < ID_OPT_OUT_BASE + opt_out_ids.size()) {
        std::string err;
        if (!doc_->ToggleOptionalOutput(node_id, opt_out_ids[cmd - ID_OPT_OUT_BASE], &err)) {
            ReportStatus(err);
        }
        Invalidate();
    }
}

void StudioCanvas::ShowCanvasContextMenu(D2D1_POINT_2F world_pt, int screen_x, int screen_y) {
    HMENU menu = ::CreatePopupMenu();
    const auto& specs = catalog_->Specs();
    constexpr UINT ID_ADD_BASE = 20000;

    for (size_t i = 0; i < specs.size(); ++i) {
        std::wstring label = rpa::Utf8ToWide("新增節點: [" + specs[i].category + "] " + specs[i].display_name);
        ::AppendMenuW(menu, MF_STRING, ID_ADD_BASE + static_cast<UINT>(i), label.c_str());
    }

    UINT cmd = static_cast<UINT>(::TrackPopupMenu(
        menu, TPM_RETURNCMD | TPM_RIGHTBUTTON, screen_x, screen_y, 0, hwnd_, nullptr
    ));
    ::DestroyMenu(menu);

    if (cmd >= ID_ADD_BASE && cmd < ID_ADD_BASE + specs.size()) {
        const auto& sp = specs[cmd - ID_ADD_BASE];
        selected_node_id_ = doc_->AddNode(sp, world_pt.x, world_pt.y);
        ReportStatus("已新增節點: " + sp.display_name + " (" + selected_node_id_ + ")");
        Invalidate();
    }
}

void StudioCanvas::Render() {
    if (!EnsureD2DResources()) return;
    render_target_->BeginDraw();
    render_target_->Clear(D2D1::ColorF(0.11f, 0.12f, 0.14f));

    render_target_->SetTransform(
        D2D1::Matrix3x2F::Scale(doc_->zoom, doc_->zoom) *
        D2D1::Matrix3x2F::Translation(doc_->pan_x, doc_->pan_y)
    );

    ID2D1SolidColorBrush* brush = nullptr;
    render_target_->CreateSolidColorBrush(D2D1::ColorF(1, 1, 1), &brush);

    auto draw_bezier = [&](D2D1_POINT_2F p0, D2D1_POINT_2F p1, D2D1_COLOR_F col, float width) {
        ID2D1PathGeometry* geom = nullptr;
        ID2D1GeometrySink* sink = nullptr;
        if (SUCCEEDED(d2d_factory_->CreatePathGeometry(&geom)) && SUCCEEDED(geom->Open(&sink))) {
            float dx = std::fabs(p1.x - p0.x) * 0.5f;
            if (dx < 45.0f) dx = 45.0f;
            sink->BeginFigure(p0, D2D1_FIGURE_BEGIN_HOLLOW);
            sink->AddBezier(D2D1::BezierSegment(
                D2D1::Point2F(p0.x + dx, p0.y),
                D2D1::Point2F(p1.x - dx, p1.y),
                p1
            ));
            sink->EndFigure(D2D1_FIGURE_END_OPEN);
            sink->Close();
            brush->SetColor(col);
            render_target_->DrawGeometry(geom, brush, width);
        }
        SafeRelease(sink);
        SafeRelease(geom);
    };

    auto find_port_pos = [&](const std::string& nid, const std::string& pid, bool is_exec, bool is_out, D2D1_POINT_2F& out_pt) -> bool {
        const DocNode* n = doc_->FindNode(nid);
        if (!n) return false;
        const NodeSpec* s = catalog_->Find(n->module_id);
        if (!s) return false;
        for (const auto& ph : CollectNodePorts(*n, *s)) {
            if (ph.is_exec == is_exec && ph.is_output == is_out && ph.port_id == pid) {
                out_pt = ph.world_pos;
                return true;
            }
        }
        return false;
    };

    /* 1. 繪製控制流連線（粗白線） */
    for (const auto& e : doc_->flow_edges) {
        D2D1_POINT_2F p0{}, p1{};
        if (find_port_pos(e.from_node, e.from_exec_port, true, true, p0) &&
            find_port_pos(e.to_node, e.to_exec_port, true, false, p1)) {
            draw_bezier(p0, p1, D2D1::ColorF(0.95f, 0.95f, 0.98f), 2.8f);
        }
    }

    /* 2. 繪製資料流連線（彩色細線） */
    for (const auto& e : doc_->data_edges) {
        D2D1_POINT_2F p0{}, p1{};
        if (find_port_pos(e.from_node, e.from_port, false, true, p0) &&
            find_port_pos(e.to_node, e.to_port, false, false, p1)) {
            uint32_t dt = RPA_TYPE_ANY;
            if (const DocNode* fn = doc_->FindNode(e.from_node)) {
                if (const NodeSpec* fs = catalog_->Find(fn->module_id)) {
                    for (const auto& p : fs->outputs) {
                        if (p.port_id == e.from_port) { dt = p.data_type; break; }
                    }
                }
            }
            draw_bezier(p0, p1, ColorForDataType(dt), 1.8f);
        }
    }

    /* 3. 拖曳連線預覽 */
    if (wiring_) {
        D2D1_POINT_2F a = wire_start_.world_pos;
        D2D1_POINT_2F b = wire_cursor_world_;
        if (!wire_start_.is_output) std::swap(a, b);
        draw_bezier(a, b, D2D1::ColorF(0.9f, 0.9f, 0.4f), 2.0f);
    }

    /* 4. 繪製所有節點卡片與端口 */
    for (const auto& node : doc_->nodes) {
        const NodeSpec* spec = catalog_->Find(node.module_id);
        if (!spec) continue;
        float h = ComputeNodeHeight(node, *spec);
        D2D1_ROUNDED_RECT rrect = D2D1::RoundedRect(
            D2D1::RectF(node.x, node.y, node.x + kNodeWidth, node.y + h), 6.0f, 6.0f
        );

        brush->SetColor(D2D1::ColorF(0.18f, 0.20f, 0.24f));
        render_target_->FillRoundedRectangle(rrect, brush);

        /* 標題欄底色：內建節點為深藍、外部模塊為深青綠 */
        D2D1_RECT_F hdr = D2D1::RectF(node.x, node.y, node.x + kNodeWidth, node.y + kHeaderHeight);
        brush->SetColor(spec->is_builtin ? D2D1::ColorF(0.16f, 0.30f, 0.52f) : D2D1::ColorF(0.14f, 0.38f, 0.36f));
        render_target_->FillRectangle(hdr, brush);

        D2D1_COLOR_F border_col = D2D1::ColorF(0.35f, 0.38f, 0.44f);
        float border_w = 1.5f;
        if (auto it = exec_states_.find(node.node_id); it != exec_states_.end()) {
            if (it->second == NodeExecVisualState::Running)   { border_col = D2D1::ColorF(1.0f, 0.8f, 0.2f); border_w = 2.8f; }
            if (it->second == NodeExecVisualState::Succeeded) { border_col = D2D1::ColorF(0.2f, 0.85f, 0.4f); border_w = 2.4f; }
            if (it->second == NodeExecVisualState::Failed)    { border_col = D2D1::ColorF(0.95f, 0.25f, 0.25f); border_w = 2.8f; }
        } else if (selected_node_id_ == node.node_id) {
            border_col = D2D1::ColorF(0.95f, 0.65f, 0.20f);
            border_w = 2.4f;
        }
        brush->SetColor(border_col);
        render_target_->DrawRoundedRectangle(rrect, brush, border_w);

        std::wstring title = rpa::Utf8ToWide(spec->display_name + " (" + node.node_id + ")");
        brush->SetColor(D2D1::ColorF(0.95f, 0.96f, 0.98f));
        if (text_title_) {
            render_target_->DrawTextW(
                title.c_str(), static_cast<UINT32>(title.size()), text_title_,
                D2D1::RectF(node.x + 8.0f, node.y + 4.0f, node.x + kNodeWidth - 8.0f, node.y + kHeaderHeight),
                brush
            );
        }

        for (const auto& ph : CollectNodePorts(node, *spec)) {
            if (ph.is_exec) {
                brush->SetColor(D2D1::ColorF(0.95f, 0.95f, 0.95f));
                render_target_->FillRectangle(
                    D2D1::RectF(ph.world_pos.x - 4.5f, ph.world_pos.y - 4.5f, ph.world_pos.x + 4.5f, ph.world_pos.y + 4.5f),
                    brush
                );
            } else {
                uint32_t dt = RPA_TYPE_ANY;
                if (ph.is_output) {
                    for (const auto& p : spec->outputs) if (p.port_id == ph.port_id) { dt = p.data_type; break; }
                } else {
                    for (const auto& p : spec->inputs)  if (p.port_id == ph.port_id) { dt = p.data_type; break; }
                }
                brush->SetColor(ColorForDataType(dt));
                render_target_->FillEllipse(D2D1::Ellipse(ph.world_pos, 4.8f, 4.8f), brush);
            }

            if (text_port_) {
                std::wstring plbl = rpa::Utf8ToWide(ph.port_id);
                brush->SetColor(D2D1::ColorF(0.84f, 0.86f, 0.90f));
                D2D1_RECT_F tr = ph.is_output
                    ? D2D1::RectF(node.x + kNodeWidth * 0.45f, ph.world_pos.y - 8.0f, node.x + kNodeWidth - 10.0f, ph.world_pos.y + 10.0f)
                    : D2D1::RectF(node.x + 10.0f, ph.world_pos.y - 8.0f, node.x + kNodeWidth * 0.65f, ph.world_pos.y + 10.0f);
                text_port_->SetTextAlignment(ph.is_output ? DWRITE_TEXT_ALIGNMENT_TRAILING : DWRITE_TEXT_ALIGNMENT_LEADING);
                render_target_->DrawTextW(plbl.c_str(), static_cast<UINT32>(plbl.size()), text_port_, tr, brush);
            }
        }
    }

    SafeRelease(brush);
    HRESULT hr = render_target_->EndDraw();
    if (hr == D2DERR_RECREATE_TARGET) {
        DiscardD2DResources();
    }
}

LRESULT CALLBACK StudioCanvas::WndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    auto* self = reinterpret_cast<StudioCanvas*>(::GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    if (msg == WM_CREATE) {
        auto* cs = reinterpret_cast<CREATESTRUCTW*>(lParam);
        self = static_cast<StudioCanvas*>(cs->lpCreateParams);
        ::SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
    }
    if (self) {
        return self->HandleMessage(msg, wParam, lParam);
    }
    return ::DefWindowProcW(hwnd, msg, wParam, lParam);
}

LRESULT StudioCanvas::HandleMessage(UINT msg, WPARAM wParam, LPARAM lParam) {
    switch (msg) {
        case WM_PAINT: {
            PAINTSTRUCT ps{};
            ::BeginPaint(hwnd_, &ps);
            Render();
            ::EndPaint(hwnd_, &ps);
            return 0;
        }
        case WM_LBUTTONDOWN: {
            ::SetFocus(hwnd_);
            int sx = static_cast<int>(static_cast<short>(LOWORD(lParam)));
            int sy = static_cast<int>(static_cast<short>(HIWORD(lParam)));
            D2D1_POINT_2F wpt = ScreenToWorld(sx, sy);

            PortHit ph;
            if (HitTestPort(wpt, ph)) {
                wiring_ = true;
                wire_start_ = ph;
                wire_cursor_world_ = wpt;
                ::SetCapture(hwnd_);
                Invalidate();
                return 0;
            }
            std::string hit_id = HitTestNode(wpt);
            selected_node_id_ = hit_id;
            if (!hit_id.empty()) {
                if (DocNode* n = doc_->FindNode(hit_id)) {
                    dragging_node_ = true;
                    drag_offset_world_ = D2D1::Point2F(wpt.x - n->x, wpt.y - n->y);
                    ::SetCapture(hwnd_);
                }
            }
            Invalidate();
            return 0;
        }
        case WM_LBUTTONDBLCLK: {
            int sx = static_cast<int>(static_cast<short>(LOWORD(lParam)));
            int sy = static_cast<int>(static_cast<short>(HIWORD(lParam)));
            std::string hit_id = HitTestNode(ScreenToWorld(sx, sy));
            if (!hit_id.empty()) {
                OpenSelectedOrNodeConfig(hit_id);
            }
            return 0;
        }
        case WM_MBUTTONDOWN: {
            panning_ = true;
            last_mouse_screen_.x = static_cast<int>(static_cast<short>(LOWORD(lParam)));
            last_mouse_screen_.y = static_cast<int>(static_cast<short>(HIWORD(lParam)));
            ::SetCapture(hwnd_);
            return 0;
        }
        case WM_MOUSEMOVE: {
            int sx = static_cast<int>(static_cast<short>(LOWORD(lParam)));
            int sy = static_cast<int>(static_cast<short>(HIWORD(lParam)));
            if (panning_) {
                doc_->pan_x += static_cast<float>(sx - last_mouse_screen_.x);
                doc_->pan_y += static_cast<float>(sy - last_mouse_screen_.y);
                last_mouse_screen_.x = sx;
                last_mouse_screen_.y = sy;
                Invalidate();
            } else if (dragging_node_ && !selected_node_id_.empty()) {
                D2D1_POINT_2F wpt = ScreenToWorld(sx, sy);
                if (DocNode* n = doc_->FindNode(selected_node_id_)) {
                    n->x = wpt.x - drag_offset_world_.x;
                    n->y = wpt.y - drag_offset_world_.y;
                    Invalidate();
                }
            } else if (wiring_) {
                wire_cursor_world_ = ScreenToWorld(sx, sy);
                Invalidate();
            }
            return 0;
        }
        case WM_LBUTTONUP: {
            if (wiring_) {
                int sx = static_cast<int>(static_cast<short>(LOWORD(lParam)));
                int sy = static_cast<int>(static_cast<short>(HIWORD(lParam)));
                PortHit end_hit;
                if (HitTestPort(ScreenToWorld(sx, sy), end_hit) &&
                    end_hit.is_exec == wire_start_.is_exec &&
                    end_hit.is_output != wire_start_.is_output) {
                    const PortHit& src = wire_start_.is_output ? wire_start_ : end_hit;
                    const PortHit& dst = wire_start_.is_output ? end_hit : wire_start_;
                    std::string err;
                    bool ok = src.is_exec
                        ? doc_->TryAddFlowEdge(*catalog_, src.node_id, src.port_id, dst.node_id, dst.port_id, &err)
                        : doc_->TryAddDataEdge(*catalog_, src.node_id, src.port_id, dst.node_id, dst.port_id, &err);
                    ReportStatus(ok ? "連線成功" : ("連線失敗: " + err));
                }
                wiring_ = false;
                ::ReleaseCapture();
                Invalidate();
            }
            if (dragging_node_) {
                dragging_node_ = false;
                ::ReleaseCapture();
            }
            return 0;
        }
        case WM_MBUTTONUP: {
            if (panning_) {
                panning_ = false;
                ::ReleaseCapture();
            }
            return 0;
        }
        case WM_RBUTTONUP: {
            int sx = static_cast<int>(static_cast<short>(LOWORD(lParam)));
            int sy = static_cast<int>(static_cast<short>(HIWORD(lParam)));
            POINT pt{ sx, sy };
            ::ClientToScreen(hwnd_, &pt);
            D2D1_POINT_2F wpt = ScreenToWorld(sx, sy);
            std::string hit_id = HitTestNode(wpt);
            if (!hit_id.empty()) {
                selected_node_id_ = hit_id;
                Invalidate();
                ShowNodeContextMenu(hit_id, pt.x, pt.y);
            } else {
                ShowCanvasContextMenu(wpt, pt.x, pt.y);
            }
            return 0;
        }
        case WM_MOUSEWHEEL: {
            short delta = GET_WHEEL_DELTA_WPARAM(wParam);
            float factor = (delta > 0) ? 1.1f : 0.9f;
            doc_->zoom = std::clamp(doc_->zoom * factor, 0.35f, 2.5f);
            Invalidate();
            return 0;
        }
        case WM_KEYDOWN: {
            if (wParam == VK_DELETE && !selected_node_id_.empty()) {
                doc_->RemoveNode(selected_node_id_);
                selected_node_id_.clear();
                Invalidate();
                return 0;
            }
            break;
        }
    }
    return ::DefWindowProcW(hwnd_, msg, wParam, lParam);
}

} /* namespace rpa::studio */
