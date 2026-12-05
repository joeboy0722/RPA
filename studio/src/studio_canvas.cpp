#include "studio_canvas.h"
#include "ui/dark_menu.h"
#include "rpa_d2d_primitives.h"
#include "rpa_dpi_utils.h"
#include "rpa_json.h"
#include "rpa_module_ui_api.h"
#include "rpa_os_utils.h"
#include "rpa_theme_tokens.h"

#include <commctrl.h>
#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstring>

#pragma comment(lib, "comctl32.lib")

namespace rpa::studio {
namespace {

constexpr UINT     IDC_QUICK_SEARCH_EDIT = 4501;
constexpr UINT_PTR IDT_CANVAS_ANIM       = 902;
constexpr float    kPortHitRadius        = 9.5f;

template <typename T>
void SafeRelease(T*& ptr) {
    if (ptr) {
        ptr->Release();
        ptr = nullptr;
    }
}

std::string ToLowerAscii(std::string s) {
    for (char& c : s) {
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    }
    return s;
}

std::string BuildNodeConfigSummary(const DocNode& node, const NodeSpec& spec) {
    if (node.config_json.empty() || node.config_json == "{}") return {};
    rpa::JsonValue cfg;
    rpa::JsonError jerr;
    if (!rpa::ParseJson(node.config_json, cfg, jerr) || !cfg.IsObject() || cfg.AsObject().empty()) {
        return {};
    }
    std::string out;
    int shown = 0;
    for (const auto& kv : cfg.AsObject()) {
        if (shown >= 2) break;
        std::string val_str;
        if (kv.second.IsString()) val_str = kv.second.AsString();
        else if (kv.second.IsBool()) val_str = kv.second.AsBool() ? "true" : "false";
        else if (kv.second.IsInt64()) val_str = std::to_string(kv.second.AsInt64());
        else if (kv.second.IsDouble()) val_str = rpa::SerializeJson(kv.second, false);
        else continue;
        if (val_str.empty()) continue;

        std::string label = kv.first;
        for (const auto& cp : spec.config_params) {
            if (cp.param_id == kv.first && !cp.display_name.empty()) {
                label = cp.display_name;
                break;
            }
        }
        if (val_str.size() > 16) val_str = val_str.substr(0, 14) + "…";
        if (!out.empty()) out += " · ";
        out += label + ": " + val_str;
        ++shown;
    }
    return out;
}

float DistPointToBezier(D2D1_POINT_2F pt, D2D1_POINT_2F p0, D2D1_POINT_2F p1) {
    float dx = std::fabs(p1.x - p0.x) * 0.5f;
    if (dx < 45.0f) dx = 45.0f;
    D2D1_POINT_2F c1{ p0.x + dx, p0.y };
    D2D1_POINT_2F c2{ p1.x - dx, p1.y };
    float min_d2 = 1e9f;
    constexpr int kSteps = 20;
    for (int i = 0; i <= kSteps; ++i) {
        float t = static_cast<float>(i) / static_cast<float>(kSteps);
        float u = 1.0f - t;
        float bx = u*u*u*p0.x + 3*u*u*t*c1.x + 3*u*t*t*c2.x + t*t*t*p1.x;
        float by = u*u*u*p0.y + 3*u*u*t*c1.y + 3*u*t*t*c2.y + t*t*t*p1.y;
        float d2 = (pt.x - bx)*(pt.x - bx) + (pt.y - by)*(pt.y - by);
        if (d2 < min_d2) min_d2 = d2;
    }
    return std::sqrt(min_d2);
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
    CloseQuickAdd();
    DiscardD2DResources();
    SafeRelease(text_icon_);
    SafeRelease(text_mono_);
    SafeRelease(text_small_);
    SafeRelease(text_port_);
    SafeRelease(text_title_);
    SafeRelease(dwrite_factory_);
    SafeRelease(d2d_factory_);
}

bool StudioCanvas::Create(HWND parent, HINSTANCE hInst, int x, int y, int w, int h) {
    hinst_ = hInst;
    if (FAILED(::D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED, &d2d_factory_))) return false;
    if (FAILED(::DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED, __uuidof(IDWriteFactory),
        reinterpret_cast<IUnknown**>(&dwrite_factory_)))) return false;

    rpa::theme::CreateTextFormatD2D(dwrite_factory_, 12.5f, DWRITE_FONT_WEIGHT_SEMI_BOLD, false, &text_title_);
    if (text_title_) text_title_->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
    rpa::theme::CreateTextFormatD2D(dwrite_factory_, 11.5f, DWRITE_FONT_WEIGHT_NORMAL, false, &text_port_);
    if (text_port_) text_port_->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
    rpa::theme::CreateTextFormatD2D(dwrite_factory_, 10.5f, DWRITE_FONT_WEIGHT_NORMAL, false, &text_small_);
    if (text_small_) text_small_->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
    rpa::theme::CreateTextFormatD2D(dwrite_factory_, 10.5f, DWRITE_FONT_WEIGHT_NORMAL, true, &text_mono_);
    if (text_mono_) text_mono_->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
    rpa::theme::CreateIconFormatD2D(dwrite_factory_, 11.5f, &text_icon_);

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
        0, cls_name, L"", WS_CHILD | WS_VISIBLE | WS_TABSTOP | WS_CLIPCHILDREN,
        x, y, w, h, parent, nullptr, hInst, this
    );
    if (!hwnd_) return false;
    dpi_ = rpa::theme::GetWindowDpi(hwnd_);
    return true;
}

void StudioCanvas::Resize(int x, int y, int w, int h) {
    if (!hwnd_) return;
    dpi_ = rpa::theme::GetWindowDpi(hwnd_);
    ::MoveWindow(hwnd_, x, y, w, h, TRUE);
    if (render_target_) {
        render_target_->SetDpi(static_cast<float>(dpi_), static_cast<float>(dpi_));
        render_target_->Resize(D2D1::SizeU(static_cast<UINT32>(w > 1 ? w : 1),
                                           static_cast<UINT32>(h > 1 ? h : 1)));
    }
    Invalidate();
}

void StudioCanvas::Invalidate() {
    if (hwnd_) ::InvalidateRect(hwnd_, nullptr, FALSE);
}

void StudioCanvas::UpdateAnimTimerState() {
    if (!hwnd_) return;
    bool any_running = false;
    for (const auto& kv : exec_states_) {
        if (kv.second == NodeExecVisualState::Running) {
            any_running = true;
            break;
        }
    }
    if (any_running && !anim_timer_on_) {
        ::SetTimer(hwnd_, IDT_CANVAS_ANIM, 16, nullptr);
        anim_timer_on_ = true;
    } else if (!any_running && anim_timer_on_) {
        ::KillTimer(hwnd_, IDT_CANVAS_ANIM);
        anim_timer_on_ = false;
    }
}

void StudioCanvas::SetNodeExecState(const std::string& node_id, NodeExecVisualState st) {
    exec_states_[node_id] = st;
    UpdateAnimTimerState();
    Invalidate();
}

void StudioCanvas::SetNodeDurationMs(const std::string& node_id, int64_t ms) {
    node_durations_[node_id] = ms;
    Invalidate();
}

void StudioCanvas::SetNodeErrorText(const std::string& node_id, const std::string& err) {
    node_errors_[node_id] = err;
    Invalidate();
}

void StudioCanvas::ClearAllNodeExecStates() {
    exec_states_.clear();
    node_durations_.clear();
    node_errors_.clear();
    UpdateAnimTimerState();
    Invalidate();
}

void StudioCanvas::SetReadOnly(bool ro) {
    read_only_ = ro;
    if (ro) CloseQuickAdd();
    Invalidate();
}

void StudioCanvas::ResetViewport() {
    doc_->pan_x = 0.0f;
    doc_->pan_y = 0.0f;
    doc_->zoom  = 1.0f;
    Invalidate();
    if (doc_changed_cb_) doc_changed_cb_();
}

void StudioCanvas::FitView() {
    if (!hwnd_ || doc_->nodes.empty()) {
        ResetViewport();
        return;
    }
    RECT rc{};
    ::GetClientRect(hwnd_, &rc);
    float vw = rpa::theme::UnscaleDipF(static_cast<float>(rc.right - rc.left), dpi_);
    float vh = rpa::theme::UnscaleDipF(static_cast<float>(rc.bottom - rc.top), dpi_);
    float min_x = 1e9f, min_y = 1e9f, max_x = -1e9f, max_y = -1e9f;
    for (const auto& n : doc_->nodes) {
        const NodeSpec* sp = catalog_->Find(n.module_id);
        float nw = sp ? ComputeNodeWidth(n, *sp) : 200.0f;
        float nh = sp ? ComputeNodeHeight(n, *sp) : 80.0f;
        min_x = std::min(min_x, n.x);
        min_y = std::min(min_y, n.y);
        max_x = std::max(max_x, n.x + nw);
        max_y = std::max(max_y, n.y + nh);
    }
    float bw = std::max(120.0f, max_x - min_x + 80.0f);
    float bh = std::max(120.0f, max_y - min_y + 80.0f);
    doc_->zoom  = std::clamp(std::min(vw / bw, vh / bh), 0.15f, 1.5f);
    doc_->pan_x = vw * 0.5f - (min_x + max_x) * 0.5f * doc_->zoom;
    doc_->pan_y = vh * 0.5f - (min_y + max_y) * 0.5f * doc_->zoom;
    Invalidate();
    if (doc_changed_cb_) doc_changed_cb_();
}

void StudioCanvas::FocusSelected() {
    if (selected_nodes_.empty() || !hwnd_) return;
    RECT rc{};
    ::GetClientRect(hwnd_, &rc);
    float vw = rpa::theme::UnscaleDipF(static_cast<float>(rc.right - rc.left), dpi_);
    float vh = rpa::theme::UnscaleDipF(static_cast<float>(rc.bottom - rc.top), dpi_);
    float min_x = 1e9f, min_y = 1e9f, max_x = -1e9f, max_y = -1e9f;
    for (const auto& nid : selected_nodes_) {
        const DocNode* n = doc_->FindNode(nid);
        if (!n) continue;
        const NodeSpec* sp = catalog_->Find(n->module_id);
        float nw = sp ? ComputeNodeWidth(*n, *sp) : 200.0f;
        float nh = sp ? ComputeNodeHeight(*n, *sp) : 80.0f;
        min_x = std::min(min_x, n->x);
        min_y = std::min(min_y, n->y);
        max_x = std::max(max_x, n->x + nw);
        max_y = std::max(max_y, n->y + nh);
    }
    doc_->pan_x = vw * 0.5f - (min_x + max_x) * 0.5f * doc_->zoom;
    doc_->pan_y = vh * 0.5f - (min_y + max_y) * 0.5f * doc_->zoom;
    Invalidate();
}

void StudioCanvas::FocusNode(const std::string& node_id) {
    const DocNode* n = doc_->FindNode(node_id);
    if (!n || !hwnd_) return;
    selected_nodes_.clear();
    selected_nodes_.insert(node_id);
    primary_selected_node_ = node_id;
    selected_note_id_.clear();
    selected_edge_ = {};
    FocusSelected();
    NotifySelectionChanged();
}

void StudioCanvas::SetZoom(float z) {
    if (!hwnd_) return;
    RECT rc{};
    ::GetClientRect(hwnd_, &rc);
    float cx = rpa::theme::UnscaleDipF(static_cast<float>(rc.right - rc.left), dpi_) * 0.5f;
    float cy = rpa::theme::UnscaleDipF(static_cast<float>(rc.bottom - rc.top), dpi_) * 0.5f;
    D2D1_POINT_2F anchor = DipToWorld(cx, cy);
    doc_->zoom  = std::clamp(z, 0.1f, 3.0f);
    doc_->pan_x = cx - anchor.x * doc_->zoom;
    doc_->pan_y = cy - anchor.y * doc_->zoom;
    Invalidate();
    if (doc_changed_cb_) doc_changed_cb_();
}

void StudioCanvas::ToggleMinimap() {
    show_minimap_ = !show_minimap_;
    Invalidate();
}

void StudioCanvas::AddNodeAtViewportCenter(const NodeSpec& spec) {
    if (read_only_ || !hwnd_) return;
    RECT rc{};
    ::GetClientRect(hwnd_, &rc);
    float cx = rpa::theme::UnscaleDipF(static_cast<float>(rc.right - rc.left), dpi_) * 0.5f;
    float cy = rpa::theme::UnscaleDipF(static_cast<float>(rc.bottom - rc.top), dpi_) * 0.5f;
    D2D1_POINT_2F wpt = DipToWorld(cx, cy);
    if (undo_) undo_->PushSnapshot(*doc_);
    std::string nid = doc_->AddNode(spec, wpt.x - 100.0f, wpt.y - 30.0f);
    selected_nodes_.clear();
    selected_nodes_.insert(nid);
    primary_selected_node_ = nid;
    selected_note_id_.clear();
    NotifySelectionChanged();
    if (doc_changed_cb_) doc_changed_cb_();
    Invalidate();
}

void StudioCanvas::AddNodeAtScreenPos(const NodeSpec& spec, POINT screen_pt) {
    if (read_only_ || !hwnd_) return;
    RECT wr{};
    ::GetWindowRect(hwnd_, &wr);
    if (!::PtInRect(&wr, screen_pt)) return;
    ::ScreenToClient(hwnd_, &screen_pt);
    D2D1_POINT_2F wpt = ScreenPxToWorld(screen_pt.x, screen_pt.y);
    if (undo_) undo_->PushSnapshot(*doc_);
    std::string nid = doc_->AddNode(spec, wpt.x - 100.0f, wpt.y - 16.0f);
    selected_nodes_.clear();
    selected_nodes_.insert(nid);
    primary_selected_node_ = nid;
    selected_note_id_.clear();
    NotifySelectionChanged();
    if (doc_changed_cb_) doc_changed_cb_();
    Invalidate();
}

void StudioCanvas::AddNoteAtViewportCenter() {
    if (read_only_ || !hwnd_) return;
    RECT rc{};
    ::GetClientRect(hwnd_, &rc);
    float cx = rpa::theme::UnscaleDipF(static_cast<float>(rc.right - rc.left), dpi_) * 0.5f;
    float cy = rpa::theme::UnscaleDipF(static_cast<float>(rc.bottom - rc.top), dpi_) * 0.5f;
    D2D1_POINT_2F wpt = DipToWorld(cx, cy);
    if (undo_) undo_->PushSnapshot(*doc_);
    std::string nid = doc_->AddNote("備註", wpt.x - 130.0f, wpt.y - 70.0f);
    selected_nodes_.clear();
    primary_selected_node_.clear();
    selected_note_id_ = nid;
    NotifySelectionChanged();
    if (doc_changed_cb_) doc_changed_cb_();
    Invalidate();
}

void StudioCanvas::CopySelection() {
    if (selected_nodes_.empty() && selected_note_id_.empty()) return;
    std::set<std::string> ntids;
    if (!selected_note_id_.empty()) ntids.insert(selected_note_id_);
    std::string frag = doc_->SerializeSelectionFragment(selected_nodes_, ntids);
    if (::OpenClipboard(hwnd_)) {
        ::EmptyClipboard();
        std::wstring w = rpa::Utf8ToWide(frag);
        HGLOBAL hmem = ::GlobalAlloc(GMEM_MOVEABLE, (w.size() + 1) * sizeof(wchar_t));
        if (hmem) {
            void* p = ::GlobalLock(hmem);
            std::memcpy(p, w.data(), (w.size() + 1) * sizeof(wchar_t));
            ::GlobalUnlock(hmem);
            ::SetClipboardData(CF_UNICODETEXT, hmem);
        }
        ::CloseClipboard();
    }
    ReportStatus("已複製選取項目");
}

void StudioCanvas::PasteClipboard() {
    if (read_only_ || !::OpenClipboard(hwnd_)) return;
    HANDLE hdata = ::GetClipboardData(CF_UNICODETEXT);
    std::string frag;
    if (hdata) {
        const wchar_t* wp = static_cast<const wchar_t*>(::GlobalLock(hdata));
        if (wp) {
            frag = rpa::WideToUtf8(wp);
            ::GlobalUnlock(hdata);
        }
    }
    ::CloseClipboard();
    if (!frag.empty()) {
        if (undo_) undo_->PushSnapshot(*doc_);
        std::set<std::string> new_nodes, new_notes;
        if (doc_->PasteFragment(frag, *catalog_, 32.0f, 32.0f, &new_nodes, &new_notes)) {
            selected_nodes_ = std::move(new_nodes);
            primary_selected_node_ = selected_nodes_.empty() ? "" : *selected_nodes_.begin();
            selected_note_id_ = new_notes.empty() ? "" : *new_notes.begin();
            NotifySelectionChanged();
            if (doc_changed_cb_) doc_changed_cb_();
            Invalidate();
            ReportStatus("已貼上片段");
        }
    }
}

void StudioCanvas::DuplicateSelection() {
    if (read_only_ || (selected_nodes_.empty() && selected_note_id_.empty())) return;
    std::set<std::string> ntids;
    if (!selected_note_id_.empty()) ntids.insert(selected_note_id_);
    std::string frag = doc_->SerializeSelectionFragment(selected_nodes_, ntids);
    if (undo_) undo_->PushSnapshot(*doc_);
    std::set<std::string> new_nodes, new_notes;
    if (doc_->PasteFragment(frag, *catalog_, 32.0f, 32.0f, &new_nodes, &new_notes)) {
        selected_nodes_ = std::move(new_nodes);
        primary_selected_node_ = selected_nodes_.empty() ? "" : *selected_nodes_.begin();
        selected_note_id_ = new_notes.empty() ? "" : *new_notes.begin();
        NotifySelectionChanged();
        if (doc_changed_cb_) doc_changed_cb_();
        Invalidate();
    }
}

void StudioCanvas::SelectAll() {
    selected_nodes_.clear();
    for (const auto& n : doc_->nodes) {
        selected_nodes_.insert(n.node_id);
    }
    primary_selected_node_ = doc_->nodes.empty() ? "" : doc_->nodes.front().node_id;
    selected_note_id_.clear();
    selected_edge_ = {};
    NotifySelectionChanged();
    Invalidate();
}

void StudioCanvas::DeleteSelection() {
    if (read_only_) return;
    if (selected_edge_.valid) {
        if (undo_) undo_->PushSnapshot(*doc_);
        if (selected_edge_.is_flow) {
            doc_->RemoveFlowEdge(selected_edge_.from_node, selected_edge_.from_port,
                                 selected_edge_.to_node, selected_edge_.to_port);
        } else {
            doc_->RemoveDataEdge(selected_edge_.from_node, selected_edge_.from_port,
                                 selected_edge_.to_node, selected_edge_.to_port);
        }
        selected_edge_ = {};
        if (doc_changed_cb_) doc_changed_cb_();
        Invalidate();
        return;
    }
    if (!selected_note_id_.empty()) {
        if (undo_) undo_->PushSnapshot(*doc_);
        doc_->RemoveNote(selected_note_id_);
        selected_note_id_.clear();
        NotifySelectionChanged();
        if (doc_changed_cb_) doc_changed_cb_();
        Invalidate();
        return;
    }
    if (!selected_nodes_.empty()) {
        if (undo_) undo_->PushSnapshot(*doc_);
        for (const auto& nid : selected_nodes_) {
            doc_->RemoveNode(nid);
        }
        selected_nodes_.clear();
        primary_selected_node_.clear();
        NotifySelectionChanged();
        if (doc_changed_cb_) doc_changed_cb_();
        Invalidate();
    }
}

void StudioCanvas::NotifySelectionChanged() {
    if (sel_cb_) {
        sel_cb_(primary_selected_node_, selected_note_id_, SelectedCount());
    }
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
        D2D1::RenderTargetProperties(D2D1_RENDER_TARGET_TYPE_DEFAULT,
            D2D1::PixelFormat(), static_cast<float>(dpi_), static_cast<float>(dpi_)),
        D2D1::HwndRenderTargetProperties(hwnd_, sz, D2D1_PRESENT_OPTIONS_IMMEDIATELY),
        &render_target_
    );
    if (FAILED(hr)) return false;

    render_target_->CreateSolidColorBrush(D2D1::ColorF(1, 1, 1), &brush_);
    if (!grid_brush_) {
        ID2D1BitmapRenderTarget* brt = nullptr;
        if (SUCCEEDED(render_target_->CreateCompatibleRenderTarget(
                D2D1::SizeF(rpa::theme::kCanvasGridMajor, rpa::theme::kCanvasGridMajor), &brt))) {
            ID2D1SolidColorBrush* gb = nullptr;
            if (SUCCEEDED(brt->CreateSolidColorBrush(rpa::theme::kBorderSubtle.WithAlpha(0x70).ToD2D(), &gb))) {
                brt->BeginDraw();
                brt->Clear(rpa::theme::kBgCanvas.ToD2D());
                const float minor = rpa::theme::kCanvasGridMinor;
                const float major = rpa::theme::kCanvasGridMajor;
                for (float gx = 0.0f; gx < major; gx += minor) {
                    for (float gy = 0.0f; gy < major; gy += minor) {
                        brt->FillRectangle(D2D1::RectF(gx, gy, gx + 1.5f, gy + 1.5f), gb);
                    }
                }
                gb->SetColor(rpa::theme::kBorderSubtle.WithAlpha(0x90).ToD2D());
                brt->DrawLine(D2D1::Point2F(0, 0), D2D1::Point2F(major, 0), gb, 1.0f);
                brt->DrawLine(D2D1::Point2F(0, 0), D2D1::Point2F(0, major), gb, 1.0f);
                brt->EndDraw();
                gb->Release();

                ID2D1Bitmap* bmp = nullptr;
                if (SUCCEEDED(brt->GetBitmap(&bmp))) {
                    D2D1_BITMAP_BRUSH_PROPERTIES bbp = D2D1::BitmapBrushProperties(
                        D2D1_EXTEND_MODE_WRAP, D2D1_EXTEND_MODE_WRAP, D2D1_BITMAP_INTERPOLATION_MODE_NEAREST_NEIGHBOR);
                    render_target_->CreateBitmapBrush(bmp, bbp, &grid_brush_);
                    bmp->Release();
                }
            }
            brt->Release();
        }
    }
    if (!dash_style_) {
        float dashes[] = { 6.0f, 4.0f };
        D2D1_STROKE_STYLE_PROPERTIES props = D2D1::StrokeStyleProperties(
            D2D1_CAP_STYLE_ROUND, D2D1_CAP_STYLE_ROUND, D2D1_CAP_STYLE_ROUND,
            D2D1_LINE_JOIN_MITER, 10.0f, D2D1_DASH_STYLE_CUSTOM, 0.0f
        );
        d2d_factory_->CreateStrokeStyle(props, dashes, 2, &dash_style_);
    }
    return true;
}

void StudioCanvas::DiscardD2DResources() {
    SafeRelease(dash_style_);
    SafeRelease(grid_brush_);
    SafeRelease(brush_);
    SafeRelease(render_target_);
}

D2D1_POINT_2F StudioCanvas::ScreenPxToDip(int sx, int sy) const {
    return D2D1::Point2F(
        rpa::theme::UnscaleDipF(static_cast<float>(sx), dpi_),
        rpa::theme::UnscaleDipF(static_cast<float>(sy), dpi_)
    );
}

D2D1_POINT_2F StudioCanvas::DipToWorld(float dx, float dy) const {
    return D2D1::Point2F(
        (dx - doc_->pan_x) / doc_->zoom,
        (dy - doc_->pan_y) / doc_->zoom
    );
}

D2D1_POINT_2F StudioCanvas::ScreenPxToWorld(int sx, int sy) const {
    D2D1_POINT_2F dip = ScreenPxToDip(sx, sy);
    return DipToWorld(dip.x, dip.y);
}

float StudioCanvas::ComputeNodeWidth(const DocNode& node, const NodeSpec& spec) const {
    size_t max_chars = spec.display_name.size() + 4;
    auto vis_in  = doc_->GetVisibleInputPorts(node, spec);
    auto vis_out = doc_->GetVisibleOutputPorts(node, spec);
    size_t left_max = 0, right_max = 0;
    for (const auto& ep : spec.exec_in) left_max = std::max(left_max, ep.display_name.size());
    for (const auto* p : vis_in) {
        size_t len = p->display_name.size();
        if (!doc_->IsInputPortConnected(node.node_id, p->port_id)) {
            std::string dv = doc_->GetInputDefaultDisplayValue(node.node_id, p->port_id);
            if (!dv.empty()) len += std::min<size_t>(dv.size(), 10) + 2;
        }
        left_max = std::max(left_max, len);
    }
    for (const auto& ep : spec.exec_out) right_max = std::max(right_max, ep.display_name.size());
    for (const auto* p : vis_out)        right_max = std::max(right_max, p->display_name.size());

    float est = std::max(static_cast<float>(max_chars) * 9.5f + 40.0f,
                         static_cast<float>(left_max + right_max) * 7.2f + 46.0f);
    return std::clamp(est, rpa::theme::kNodeMinWidth, rpa::theme::kNodeMaxWidth);
}

float StudioCanvas::ComputeNodeHeight(const DocNode& node, const NodeSpec& spec) const {
    auto vis_in  = doc_->GetVisibleInputPorts(node, spec);
    auto vis_out = doc_->GetVisibleOutputPorts(node, spec);
    size_t left_rows  = spec.exec_in.size() + vis_in.size();
    size_t right_rows = spec.exec_out.size() + vis_out.size();
    size_t rows = std::max<size_t>(1, std::max(left_rows, right_rows));
    std::string summary = BuildNodeConfigSummary(node, spec);
    float footer_h = summary.empty() ? 8.0f : 22.0f;
    return rpa::theme::kNodeHeaderHeight + static_cast<float>(rows) * rpa::theme::kNodePortRowHeight + footer_h;
}

std::vector<StudioCanvas::PortHit> StudioCanvas::CollectNodePorts(const DocNode& node, const NodeSpec& spec) const {
    float nw = ComputeNodeWidth(node, spec);
    std::vector<PortHit> list;
    float y_left = node.y + rpa::theme::kNodeHeaderHeight + rpa::theme::kNodePortRowHeight * 0.5f + 2.0f;
    for (const auto& ep : spec.exec_in) {
        list.push_back({ node.node_id, ep.exec_port_id, ep.display_name, RPA_TYPE_NULL, "", 0, true, false, D2D1::Point2F(node.x, y_left) });
        y_left += rpa::theme::kNodePortRowHeight;
    }
    for (const auto* p : doc_->GetVisibleInputPorts(node, spec)) {
        list.push_back({ node.node_id, p->port_id, p->display_name, p->data_type, p->custom_type_name, p->custom_type_version, false, false, D2D1::Point2F(node.x, y_left) });
        y_left += rpa::theme::kNodePortRowHeight;
    }

    float y_right = node.y + rpa::theme::kNodeHeaderHeight + rpa::theme::kNodePortRowHeight * 0.5f + 2.0f;
    for (const auto& ep : spec.exec_out) {
        list.push_back({ node.node_id, ep.exec_port_id, ep.display_name, RPA_TYPE_NULL, "", 0, true, true, D2D1::Point2F(node.x + nw, y_right) });
        y_right += rpa::theme::kNodePortRowHeight;
    }
    for (const auto* p : doc_->GetVisibleOutputPorts(node, spec)) {
        list.push_back({ node.node_id, p->port_id, p->display_name, p->data_type, p->custom_type_name, p->custom_type_version, false, true, D2D1::Point2F(node.x + nw, y_right) });
        y_right += rpa::theme::kNodePortRowHeight;
    }
    return list;
}

bool StudioCanvas::IsPortCompatibleWithWireStart(const PortHit& cand) const {
    if (cand.node_id == wire_start_.node_id) return false;
    if (cand.is_exec != wire_start_.is_exec) return false;
    if (cand.is_output == wire_start_.is_output) return false;
    if (cand.is_exec) return true;

    PortSpec out_p{}, in_p{};
    const PortHit& src = wire_start_.is_output ? wire_start_ : cand;
    const PortHit& dst = wire_start_.is_output ? cand : wire_start_;
    out_p.data_type = src.data_type;
    out_p.custom_type_name = src.custom_type_name;
    out_p.custom_type_version = src.custom_type_version;
    in_p.data_type = dst.data_type;
    in_p.custom_type_name = dst.custom_type_name;
    in_p.custom_type_version = dst.custom_type_version;
    return StudioDocument::ArePortsTypeCompatible(out_p, in_p);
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
        float w = spec ? ComputeNodeWidth(*it, *spec) : 200.0f;
        float h = spec ? ComputeNodeHeight(*it, *spec) : 80.0f;
        if (world_pt.x >= it->x && world_pt.x <= it->x + w &&
            world_pt.y >= it->y && world_pt.y <= it->y + h) {
            return it->node_id;
        }
    }
    return {};
}

std::string StudioCanvas::HitTestNote(D2D1_POINT_2F world_pt, bool* out_on_resize_handle) const {
    if (out_on_resize_handle) *out_on_resize_handle = false;
    for (auto it = doc_->notes.rbegin(); it != doc_->notes.rend(); ++it) {
        if (world_pt.x >= it->x && world_pt.x <= it->x + it->width &&
            world_pt.y >= it->y && world_pt.y <= it->y + it->height) {
            if (out_on_resize_handle &&
                world_pt.x >= it->x + it->width - 16.0f &&
                world_pt.y >= it->y + it->height - 16.0f) {
                *out_on_resize_handle = true;
            }
            return it->note_id;
        }
    }
    return {};
}

StudioCanvas::EdgeHit StudioCanvas::HitTestEdge(D2D1_POINT_2F world_pt) const {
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

    const float max_dist = 7.0f / doc_->zoom;
    for (const auto& e : doc_->flow_edges) {
        D2D1_POINT_2F p0{}, p1{};
        if (find_port_pos(e.from_node, e.from_exec_port, true, true, p0) &&
            find_port_pos(e.to_node, e.to_exec_port, true, false, p1)) {
            if (DistPointToBezier(world_pt, p0, p1) <= max_dist) {
                return { true, true, e.from_node, e.from_exec_port, e.to_node, e.to_exec_port };
            }
        }
    }
    for (const auto& e : doc_->data_edges) {
        D2D1_POINT_2F p0{}, p1{};
        if (find_port_pos(e.from_node, e.from_port, false, true, p0) &&
            find_port_pos(e.to_node, e.to_port, false, false, p1)) {
            if (DistPointToBezier(world_pt, p0, p1) <= max_dist) {
                return { true, false, e.from_node, e.from_port, e.to_node, e.to_port };
            }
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
        ReportStatus(spec->is_builtin
            ? ("內建節點請於右側屬性面板編輯參數: " + spec->display_name)
            : ("此模塊 (" + spec->display_name + ") 未配置 Module UI DLL"));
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
        if (undo_) undo_->PushSnapshot(*doc_);
        node->config_json = std::move(bridge.config_json);
        ReportStatus("已更新節點設定: " + spec->display_name);
        if (doc_changed_cb_) doc_changed_cb_();
        Invalidate();
    }
}

LRESULT CALLBACK StudioCanvas::QuickSearchEditProc(
    HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam, UINT_PTR /*uIdSubclass*/, DWORD_PTR dwRefData
) {
    auto* self = reinterpret_cast<StudioCanvas*>(dwRefData);
    if (self && msg == WM_KEYDOWN) {
        if (wParam == VK_ESCAPE) {
            self->CloseQuickAdd();
            return 0;
        }
        if (wParam == VK_RETURN) {
            self->ConfirmQuickAdd(static_cast<size_t>(std::max(0, self->quick_sel_idx_)));
            return 0;
        }
        if (wParam == VK_DOWN && !self->quick_matches_.empty()) {
            self->quick_sel_idx_ = (self->quick_sel_idx_ + 1) % static_cast<int>(self->quick_matches_.size());
            self->Invalidate();
            return 0;
        }
        if (wParam == VK_UP && !self->quick_matches_.empty()) {
            self->quick_sel_idx_ = (self->quick_sel_idx_ + static_cast<int>(self->quick_matches_.size()) - 1)
                                   % static_cast<int>(self->quick_matches_.size());
            self->Invalidate();
            return 0;
        }
    }
    return ::DefSubclassProc(hwnd, msg, wParam, lParam);
}

void StudioCanvas::OpenQuickAdd(D2D1_POINT_2F world_pt, float dip_x, float dip_y, bool from_wire) {
    if (read_only_) return;
    CloseQuickAdd();

    RECT rc{};
    ::GetClientRect(hwnd_, &rc);
    float vw = rpa::theme::UnscaleDipF(static_cast<float>(rc.right - rc.left), dpi_);
    float vh = rpa::theme::UnscaleDipF(static_cast<float>(rc.bottom - rc.top), dpi_);

    quick_add_open_      = true;
    quick_add_from_wire_ = from_wire;
    quick_add_world_     = world_pt;
    quick_add_dip_x_     = std::clamp(dip_x, 8.0f, std::max(8.0f, vw - 268.0f));
    quick_add_dip_y_     = std::clamp(dip_y, 8.0f, std::max(8.0f, vh - 260.0f));
    quick_query_.clear();
    quick_sel_idx_ = 0;

    if (!quick_edit_brush_) quick_edit_brush_ = ::CreateSolidBrush(rpa::theme::kBgInput.ToColorRef());
    if (quick_edit_font_) ::DeleteObject(quick_edit_font_);
    quick_edit_font_ = rpa::theme::CreateScaledUiFont(dpi_, 12.0f);

    quick_edit_ = ::CreateWindowExW(
        0, L"EDIT", L"", WS_CHILD | WS_VISIBLE | WS_TABSTOP | ES_AUTOHSCROLL,
        rpa::theme::ScaleDip(static_cast<int>(quick_add_dip_x_ + 10.0f), dpi_),
        rpa::theme::ScaleDip(static_cast<int>(quick_add_dip_y_ + 10.0f), dpi_),
        rpa::theme::ScaleDip(240, dpi_), rpa::theme::ScaleDip(24, dpi_),
        hwnd_, reinterpret_cast<HMENU>(static_cast<UINT_PTR>(IDC_QUICK_SEARCH_EDIT)), hinst_, nullptr
    );
    ::SendMessageW(quick_edit_, WM_SETFONT, reinterpret_cast<WPARAM>(quick_edit_font_), TRUE);
    ::SendMessageW(quick_edit_, 0x1501 /* EM_SETCUEBANNER */, TRUE,
                   reinterpret_cast<LPARAM>(from_wire ? L"搜尋相容模塊…" : L"輸入節點名稱或分類…"));
    ::SetWindowSubclass(quick_edit_, &StudioCanvas::QuickSearchEditProc, 1, reinterpret_cast<DWORD_PTR>(this));
    ::SetFocus(quick_edit_);

    RebuildQuickAddMatches();
    Invalidate();
}

void StudioCanvas::CloseQuickAdd() {
    if (!quick_add_open_) return;
    quick_add_open_      = false;
    quick_add_from_wire_ = false;
    if (quick_edit_) {
        ::RemoveWindowSubclass(quick_edit_, &StudioCanvas::QuickSearchEditProc, 1);
        ::DestroyWindow(quick_edit_);
        quick_edit_ = nullptr;
    }
    if (quick_edit_font_)  { ::DeleteObject(quick_edit_font_);  quick_edit_font_ = nullptr; }
    if (quick_edit_brush_) { ::DeleteObject(quick_edit_brush_); quick_edit_brush_ = nullptr; }
    ::SetFocus(hwnd_);
    Invalidate();
}

void StudioCanvas::RebuildQuickAddMatches() {
    quick_matches_.clear();
    if (!catalog_) return;
    std::string q = ToLowerAscii(quick_query_);
    for (const auto& sp : catalog_->Specs()) {
        if (quick_add_from_wire_) {
            bool compat = false;
            if (wire_start_.is_exec) {
                compat = wire_start_.is_output ? !sp.exec_in.empty() : !sp.exec_out.empty();
            } else {
                PortSpec ws_p{};
                ws_p.data_type = wire_start_.data_type;
                ws_p.custom_type_name = wire_start_.custom_type_name;
                ws_p.custom_type_version = wire_start_.custom_type_version;
                if (wire_start_.is_output) {
                    for (const auto& inp : sp.inputs) {
                        if (StudioDocument::ArePortsTypeCompatible(ws_p, inp)) { compat = true; break; }
                    }
                } else {
                    for (const auto& outp : sp.outputs) {
                        if (StudioDocument::ArePortsTypeCompatible(outp, ws_p)) { compat = true; break; }
                    }
                }
            }
            if (!compat) continue;
        }
        if (!q.empty()) {
            bool hit = ToLowerAscii(sp.display_name).find(q) != std::string::npos ||
                       ToLowerAscii(sp.category).find(q) != std::string::npos ||
                       ToLowerAscii(sp.module_id).find(q) != std::string::npos;
            if (!hit) continue;
        }
        quick_matches_.push_back(&sp);
        if (quick_matches_.size() >= 8) break;
    }
    if (quick_sel_idx_ >= static_cast<int>(quick_matches_.size())) quick_sel_idx_ = 0;
}

void StudioCanvas::ConfirmQuickAdd(size_t idx) {
    if (idx >= quick_matches_.size()) {
        CloseQuickAdd();
        return;
    }
    const NodeSpec* sp = quick_matches_[idx];
    bool link_wire = quick_add_from_wire_;
    D2D1_POINT_2F wpt = quick_add_world_;
    CloseQuickAdd();

    if (undo_) undo_->PushSnapshot(*doc_);
    std::string nid = doc_->AddNode(*sp, wpt.x, wpt.y);

    if (link_wire) {
        if (wire_start_.is_exec) {
            if (wire_start_.is_output && !sp->exec_in.empty()) {
                doc_->TryAddFlowEdge(*catalog_, wire_start_.node_id, wire_start_.port_id, nid, sp->exec_in[0].exec_port_id);
            } else if (!wire_start_.is_output && !sp->exec_out.empty()) {
                doc_->TryAddFlowEdge(*catalog_, nid, sp->exec_out[0].exec_port_id, wire_start_.node_id, wire_start_.port_id);
            }
        } else {
            PortSpec ws_p{};
            ws_p.data_type = wire_start_.data_type;
            ws_p.custom_type_name = wire_start_.custom_type_name;
            ws_p.custom_type_version = wire_start_.custom_type_version;
            if (wire_start_.is_output) {
                for (const auto& inp : sp->inputs) {
                    if (StudioDocument::ArePortsTypeCompatible(ws_p, inp)) {
                        if (!inp.is_required) doc_->FindNode(nid)->visible_optional_inputs.insert(inp.port_id);
                        doc_->TryAddDataEdge(*catalog_, wire_start_.node_id, wire_start_.port_id, nid, inp.port_id);
                        break;
                    }
                }
            } else {
                for (const auto& outp : sp->outputs) {
                    if (StudioDocument::ArePortsTypeCompatible(outp, ws_p)) {
                        if (!outp.default_visible) doc_->FindNode(nid)->visible_optional_outputs.insert(outp.port_id);
                        doc_->TryAddDataEdge(*catalog_, nid, outp.port_id, wire_start_.node_id, wire_start_.port_id);
                        break;
                    }
                }
            }
        }
    }

    selected_nodes_.clear();
    selected_nodes_.insert(nid);
    primary_selected_node_ = nid;
    selected_note_id_.clear();
    NotifySelectionChanged();
    if (doc_changed_cb_) doc_changed_cb_();
    ReportStatus("已新增節點: " + sp->display_name);
    Invalidate();
}

void StudioCanvas::ShowNodeContextMenu(const std::string& node_id, int screen_x, int screen_y) {
    DocNode* node = doc_->FindNode(node_id);
    if (!node) return;
    const NodeSpec* spec = catalog_->Find(node->module_id);
    if (!spec) return;

    DarkPopupMenu menu, ports_sub;
    menu.Reset(dpi_);
    ports_sub.Reset(dpi_);

    constexpr UINT ID_CFG    = 10001;
    constexpr UINT ID_COPY   = 10002;
    constexpr UINT ID_DUP    = 10003;
    constexpr UINT ID_DISCON = 10004;
    constexpr UINT ID_DEL    = 10005;
    constexpr UINT ID_OPT_IN_BASE  = 11000;
    constexpr UINT ID_OPT_OUT_BASE = 12000;

    if (!spec->ui_dll_path.empty()) {
        menu.AddItem(ID_CFG, L"開啟模塊設定…");
        menu.AddSeparator();
    }

    std::vector<std::string> opt_in_ids, opt_out_ids;
    for (const auto& p : spec->inputs) {
        if (!p.is_required) {
            UINT idx = static_cast<UINT>(opt_in_ids.size());
            opt_in_ids.push_back(p.port_id);
            ports_sub.AddItem(ID_OPT_IN_BASE + idx,
                rpa::Utf8ToWide("輸入: " + p.display_name), L"",
                node->visible_optional_inputs.count(p.port_id) > 0, read_only_);
        }
    }
    for (const auto& p : spec->outputs) {
        if (!p.default_visible) {
            UINT idx = static_cast<UINT>(opt_out_ids.size());
            opt_out_ids.push_back(p.port_id);
            ports_sub.AddItem(ID_OPT_OUT_BASE + idx,
                rpa::Utf8ToWide("輸出: " + p.display_name), L"",
                node->visible_optional_outputs.count(p.port_id) > 0, read_only_);
        }
    }
    if (!opt_in_ids.empty() || !opt_out_ids.empty()) {
        menu.AddSubMenu(L"顯示選填端口", ports_sub);
    }

    menu.AddItem(ID_COPY,   L"複製",         L"Ctrl+C");
    menu.AddItem(ID_DUP,    L"複製一份",     L"Ctrl+D", false, read_only_);
    menu.AddItem(ID_DISCON, L"斷開所有連線", L"",       false, read_only_);
    menu.AddSeparator();
    menu.AddItem(ID_DEL,    L"刪除節點",     L"Del",    false, read_only_);

    UINT cmd = menu.Track(hwnd_, screen_x, screen_y);
    if (cmd == ID_CFG) {
        OpenSelectedOrNodeConfig(node_id);
    } else if (cmd == ID_COPY) {
        CopySelection();
    } else if (cmd == ID_DUP) {
        DuplicateSelection();
    } else if (cmd == ID_DISCON && !read_only_) {
        if (undo_) undo_->PushSnapshot(*doc_);
        size_t removed = doc_->DisconnectNode(node_id);
        ReportStatus("已斷開 " + std::to_string(removed) + " 條連線");
        if (doc_changed_cb_) doc_changed_cb_();
        Invalidate();
    } else if (cmd == ID_DEL && !read_only_) {
        DeleteSelection();
    } else if (cmd >= ID_OPT_IN_BASE && cmd < ID_OPT_IN_BASE + opt_in_ids.size()) {
        if (undo_) undo_->PushSnapshot(*doc_);
        std::string err;
        if (!doc_->ToggleOptionalInput(node_id, opt_in_ids[cmd - ID_OPT_IN_BASE], &err)) ReportStatus(err);
        if (doc_changed_cb_) doc_changed_cb_();
        Invalidate();
    } else if (cmd >= ID_OPT_OUT_BASE && cmd < ID_OPT_OUT_BASE + opt_out_ids.size()) {
        if (undo_) undo_->PushSnapshot(*doc_);
        std::string err;
        if (!doc_->ToggleOptionalOutput(node_id, opt_out_ids[cmd - ID_OPT_OUT_BASE], &err)) ReportStatus(err);
        if (doc_changed_cb_) doc_changed_cb_();
        Invalidate();
    }
}

void StudioCanvas::ShowEdgeContextMenu(const EdgeHit& eh, int screen_x, int screen_y) {
    if (!eh.valid || read_only_) return;
    DarkPopupMenu menu;
    menu.Reset(dpi_);
    menu.AddItem(10101, L"刪除此連線", L"Del");
    if (menu.Track(hwnd_, screen_x, screen_y) == 10101) {
        selected_edge_ = eh;
        DeleteSelection();
    }
}

void StudioCanvas::Render() {
    if (!EnsureD2DResources()) return;
    RECT rc{};
    ::GetClientRect(hwnd_, &rc);
    float vw = rpa::theme::UnscaleDipF(static_cast<float>(rc.right - rc.left), dpi_);
    float vh = rpa::theme::UnscaleDipF(static_cast<float>(rc.bottom - rc.top), dpi_);

    render_target_->BeginDraw();
    render_target_->Clear(rpa::theme::kBgCanvas.ToD2D());

    /* 世界視口邊界（視口剔除用） */
    D2D1_POINT_2F w_tl = DipToWorld(0.0f, 0.0f);
    D2D1_POINT_2F w_br = DipToWorld(vw, vh);

    render_target_->SetTransform(
        D2D1::Matrix3x2F::Scale(doc_->zoom, doc_->zoom) *
        D2D1::Matrix3x2F::Translation(doc_->pan_x, doc_->pan_y)
    );

    /* 1. 點陣與主格線（快取 BitmapBrush 單次填充） */
    if (doc_->zoom >= 0.35f && grid_brush_) {
        render_target_->FillRectangle(D2D1::RectF(w_tl.x, w_tl.y, w_br.x, w_br.y), grid_brush_);
    }

    /* 2. 畫布備註框（底層） */
    for (const auto& nt : doc_->notes) {
        if (nt.x + nt.width < w_tl.x || nt.x > w_br.x || nt.y + nt.height < w_tl.y || nt.y > w_br.y) continue;
        auto base_col = rpa::theme::kNotePalette[static_cast<size_t>(std::abs(nt.color_index)) % 5];
        D2D1_ROUNDED_RECT nr = D2D1::RoundedRect(
            D2D1::RectF(nt.x, nt.y, nt.x + nt.width, nt.y + nt.height),
            rpa::theme::kRadiusNode, rpa::theme::kRadiusNode
        );
        brush_->SetColor(base_col.WithAlpha(0x1C).ToD2D());
        render_target_->FillRoundedRectangle(nr, brush_);
        brush_->SetColor(base_col.WithAlpha(0x38).ToD2D());
        render_target_->FillRectangle(D2D1::RectF(nt.x, nt.y, nt.x + nt.width, nt.y + 24.0f), brush_);

        bool sel = (selected_note_id_ == nt.note_id);
        brush_->SetColor(sel ? rpa::theme::kAccent.ToD2D() : base_col.WithAlpha(0x88).ToD2D());
        render_target_->DrawRoundedRectangle(nr, brush_, sel ? 2.0f : 1.0f);

        if (doc_->zoom >= 0.35f) {
            if (text_title_) {
                brush_->SetColor(rpa::theme::kTextPrimary.ToD2D());
                std::wstring wt = rpa::Utf8ToWide(nt.title);
                render_target_->DrawTextW(wt.c_str(), static_cast<UINT32>(wt.size()), text_title_,
                    D2D1::RectF(nt.x + 8.0f, nt.y, nt.x + nt.width - 8.0f, nt.y + 24.0f), brush_);
            }
            if (text_small_ && !nt.text.empty()) {
                brush_->SetColor(rpa::theme::kTextSecondary.ToD2D());
                text_small_->SetWordWrapping(DWRITE_WORD_WRAPPING_WRAP);
                text_small_->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_NEAR);
                std::wstring wbody = rpa::Utf8ToWide(nt.text);
                render_target_->DrawTextW(wbody.c_str(), static_cast<UINT32>(wbody.size()), text_small_,
                    D2D1::RectF(nt.x + 8.0f, nt.y + 28.0f, nt.x + nt.width - 8.0f, nt.y + nt.height - 8.0f), brush_);
                text_small_->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
                text_small_->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
            }
        }
        /* 右下角縮放手把 */
        brush_->SetColor(base_col.WithAlpha(0x90).ToD2D());
        render_target_->DrawLine(D2D1::Point2F(nt.x + nt.width - 10.0f, nt.y + nt.height - 3.0f),
                                 D2D1::Point2F(nt.x + nt.width - 3.0f, nt.y + nt.height - 10.0f), brush_, 1.5f);
    }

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

    /* 3. 控制流連線 */
    for (const auto& e : doc_->flow_edges) {
        D2D1_POINT_2F p0{}, p1{};
        if (find_port_pos(e.from_node, e.from_exec_port, true, true, p0) &&
            find_port_pos(e.to_node, e.to_exec_port, true, false, p1)) {
            bool is_sel = selected_edge_.valid && selected_edge_.is_flow &&
                          selected_edge_.from_node == e.from_node && selected_edge_.from_port == e.from_exec_port &&
                          selected_edge_.to_node == e.to_node && selected_edge_.to_port == e.to_exec_port;
            bool is_hov = hover_edge_.valid && hover_edge_.is_flow &&
                          hover_edge_.from_node == e.from_node && hover_edge_.from_port == e.from_exec_port &&
                          hover_edge_.to_node == e.to_node && hover_edge_.to_port == e.to_exec_port;

            if (is_sel) {
                rpa::theme::DrawBezierWire(d2d_factory_, render_target_, brush_, p0, p1,
                                           rpa::theme::kAccent.WithAlpha(0x70).ToD2D(), 6.0f);
            }
            bool from_running = false;
            if (auto it = exec_states_.find(e.from_node); it != exec_states_.end()) {
                from_running = (it->second == NodeExecVisualState::Running);
            }
            D2D1_COLOR_F col = from_running
                ? rpa::theme::kStateRunning.ToD2D()
                : (is_sel ? rpa::theme::kAccent.ToD2D() : rpa::theme::kExecWire.ToD2D());
            float w = is_hov ? 3.2f : 2.2f;
            rpa::theme::DrawBezierWire(d2d_factory_, render_target_, brush_, p0, p1, col, w,
                                       from_running ? dash_style_ : nullptr);
        }
    }

    /* 4. 資料流連線 */
    for (const auto& e : doc_->data_edges) {
        D2D1_POINT_2F p0{}, p1{};
        if (find_port_pos(e.from_node, e.from_port, false, true, p0) &&
            find_port_pos(e.to_node, e.to_port, false, false, p1)) {
            uint32_t dt = RPA_TYPE_ANY;
            if (const DocNode* fn = doc_->FindNode(e.from_node)) {
                if (const NodeSpec* fs = catalog_->Find(fn->module_id)) {
                    for (const auto& p : fs->outputs) if (p.port_id == e.from_port) { dt = p.data_type; break; }
                }
            }
            bool is_sel = selected_edge_.valid && !selected_edge_.is_flow &&
                          selected_edge_.from_node == e.from_node && selected_edge_.from_port == e.from_port &&
                          selected_edge_.to_node == e.to_node && selected_edge_.to_port == e.to_port;
            bool is_hov = hover_edge_.valid && !hover_edge_.is_flow &&
                          hover_edge_.from_node == e.from_node && hover_edge_.from_port == e.from_port &&
                          hover_edge_.to_node == e.to_node && hover_edge_.to_port == e.to_port;

            if (is_sel) {
                rpa::theme::DrawBezierWire(d2d_factory_, render_target_, brush_, p0, p1,
                                           rpa::theme::kAccent.WithAlpha(0x70).ToD2D(), 5.0f);
            }
            auto col = rpa::theme::ColorForDataType(dt).ToD2D();
            rpa::theme::DrawBezierWire(d2d_factory_, render_target_, brush_, p0, p1, col, is_hov ? 2.6f : 1.7f);
        }
    }

    /* 5. 拖曳連線預覽 */
    if (wiring_) {
        D2D1_POINT_2F a = wire_start_.world_pos;
        D2D1_POINT_2F b = wire_cursor_world_;
        if (!wire_start_.is_output) std::swap(a, b);
        D2D1_COLOR_F wcol = wire_start_.is_exec
            ? rpa::theme::kExecWire.ToD2D()
            : rpa::theme::ColorForDataType(wire_start_.data_type).ToD2D();
        rpa::theme::DrawBezierWire(d2d_factory_, render_target_, brush_, a, b, wcol, 2.2f, dash_style_);
    }

    bool any_exec_active = !exec_states_.empty();

    /* 6. 節點卡片 */
    for (const auto& node : doc_->nodes) {
        const NodeSpec* spec = catalog_->Find(node.module_id);
        if (!spec) continue;
        float nw = ComputeNodeWidth(node, *spec);
        float nh = ComputeNodeHeight(node, *spec);
        if (node.x + nw < w_tl.x || node.x > w_br.x || node.y + nh < w_tl.y || node.y > w_br.y) continue;

        auto exec_it = exec_states_.find(node.node_id);
        NodeExecVisualState est = (exec_it != exec_states_.end()) ? exec_it->second : NodeExecVisualState::Idle;
        bool dim = any_exec_active && (est == NodeExecVisualState::Idle);
        bool sel = selected_nodes_.count(node.node_id) > 0;
        bool hov = (hover_node_id_ == node.node_id);

        auto cat_col = rpa::theme::ColorForNodeCategory(spec->node_kind, spec->category);

        /* 選取外光暈 */
        if (sel) {
            D2D1_ROUNDED_RECT glow = D2D1::RoundedRect(
                D2D1::RectF(node.x - 3.0f, node.y - 3.0f, node.x + nw + 3.0f, node.y + nh + 3.0f),
                rpa::theme::kRadiusNode + 2.0f, rpa::theme::kRadiusNode + 2.0f
            );
            brush_->SetColor(rpa::theme::kAccentMuted.ToD2D());
            render_target_->FillRoundedRectangle(glow, brush_);
        }

        D2D1_ROUNDED_RECT rrect = D2D1::RoundedRect(
            D2D1::RectF(node.x, node.y, node.x + nw, node.y + nh),
            rpa::theme::kRadiusNode, rpa::theme::kRadiusNode
        );
        brush_->SetColor(dim ? rpa::theme::kSurfaceNode.WithAlpha(0x99).ToD2D() : rpa::theme::kSurfaceNode.ToD2D());
        render_target_->FillRoundedRectangle(rrect, brush_);

        /* 頂端 3px 分類色條 */
        brush_->SetColor(dim ? cat_col.WithAlpha(0x88).ToD2D() : cat_col.ToD2D());
        render_target_->FillRectangle(D2D1::RectF(node.x, node.y, node.x + nw, node.y + 3.0f), brush_);

        /* 標題列分隔線 */
        brush_->SetColor(rpa::theme::kBorderSubtle.ToD2D());
        render_target_->DrawLine(
            D2D1::Point2F(node.x, node.y + rpa::theme::kNodeHeaderHeight),
            D2D1::Point2F(node.x + nw, node.y + rpa::theme::kNodeHeaderHeight),
            brush_, 1.0f
        );

        /* 外框與執行狀態邊框 */
        D2D1_COLOR_F border_col = rpa::theme::kBorderDefault.ToD2D();
        float border_w = 1.0f;
        if (est == NodeExecVisualState::Running) {
            float pulse = 0.65f + 0.35f * std::sin(anim_phase_);
            border_col = D2D1::ColorF(
                rpa::theme::kStateRunning.r / 255.0f,
                rpa::theme::kStateRunning.g / 255.0f,
                rpa::theme::kStateRunning.b / 255.0f,
                pulse
            );
            border_w = 2.4f;
        } else if (est == NodeExecVisualState::Succeeded) {
            border_col = rpa::theme::kStateSuccess.ToD2D();
            border_w = 1.8f;
        } else if (est == NodeExecVisualState::Failed) {
            border_col = rpa::theme::kStateError.ToD2D();
            border_w = 2.2f;
        } else if (sel) {
            border_col = rpa::theme::kAccent.ToD2D();
            border_w = 1.6f;
        } else if (hov) {
            border_col = rpa::theme::kBorderStrong.ToD2D();
        }
        brush_->SetColor(border_col);
        render_target_->DrawRoundedRectangle(rrect, brush_, border_w);

        /* LOD < 0.30 簡化模式：只畫標題文字 */
        if (doc_->zoom < 0.30f) {
            if (text_title_) {
                brush_->SetColor(rpa::theme::kTextPrimary.ToD2D());
                std::wstring wt = rpa::Utf8ToWide(spec->display_name);
                text_title_->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_CENTER);
                render_target_->DrawTextW(wt.c_str(), static_cast<UINT32>(wt.size()), text_title_,
                    D2D1::RectF(node.x + 6.0f, node.y + 4.0f, node.x + nw - 6.0f, node.y + nh - 4.0f), brush_);
                text_title_->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_LEADING);
            }
            continue;
        }

        /* 標題前分類色點與 display_name */
        brush_->SetColor(cat_col.ToD2D());
        render_target_->FillEllipse(D2D1::Ellipse(D2D1::Point2F(node.x + 12.0f, node.y + 14.5f), 3.2f, 3.2f), brush_);

        if (text_title_) {
            brush_->SetColor(dim ? rpa::theme::kTextSecondary.ToD2D() : rpa::theme::kTextPrimary.ToD2D());
            std::wstring title = rpa::Utf8ToWide(spec->display_name);
            text_title_->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_LEADING);
            render_target_->DrawTextW(title.c_str(), static_cast<UINT32>(title.size()), text_title_,
                D2D1::RectF(node.x + 20.0f, node.y + 3.0f, node.x + nw - 34.0f, node.y + rpa::theme::kNodeHeaderHeight),
                brush_);
        }

        /* 懸停時在標題右側顯示 node_id；執行狀態則顯示耗時/圖示徽章 */
        if (est != NodeExecVisualState::Idle) {
            wchar_t badge_buf[32]{};
            D2D1_COLOR_F b_bg = rpa::theme::kStateSuccess.WithAlpha(0x36).ToD2D();
            D2D1_COLOR_F b_fg = rpa::theme::kStateSuccess.ToD2D();
            if (est == NodeExecVisualState::Running) {
                std::swprintf(badge_buf, 32, L"執行中");
                b_bg = rpa::theme::kStateRunning.WithAlpha(0x36).ToD2D();
                b_fg = rpa::theme::kStateRunning.ToD2D();
            } else if (est == NodeExecVisualState::Failed) {
                std::swprintf(badge_buf, 32, L"✕ 失敗");
                b_bg = rpa::theme::kStateError.WithAlpha(0x36).ToD2D();
                b_fg = rpa::theme::kStateError.ToD2D();
            } else if (auto dit = node_durations_.find(node.node_id); dit != node_durations_.end() && dit->second >= 0) {
                std::swprintf(badge_buf, 32, L"✓ %lldms", static_cast<long long>(dit->second));
            } else {
                std::swprintf(badge_buf, 32, L"✓");
            }
            if (text_small_) {
                text_small_->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_CENTER);
                rpa::theme::DrawStatusBadge(render_target_, brush_, text_small_,
                    D2D1::RectF(node.x + nw - 60.0f, node.y - 18.0f, node.x + nw, node.y - 2.0f),
                    badge_buf, b_bg, b_fg);
                text_small_->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_LEADING);
            }
        } else if (hov && text_small_) {
            std::wstring wid = rpa::Utf8ToWide(node.node_id);
            brush_->SetColor(rpa::theme::kTextDisabled.ToD2D());
            text_small_->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_TRAILING);
            render_target_->DrawTextW(wid.c_str(), static_cast<UINT32>(wid.size()), text_small_,
                D2D1::RectF(node.x + nw - 56.0f, node.y + 4.0f, node.x + nw - 8.0f, node.y + rpa::theme::kNodeHeaderHeight),
                brush_);
            text_small_->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_LEADING);
        } else if (!spec->is_builtin && spec->ui_dll_path.empty() && text_icon_) {
            wchar_t warn = rpa::theme::IconGlyph::Info;
            brush_->SetColor(rpa::theme::kTextDisabled.ToD2D());
            render_target_->DrawTextW(&warn, 1, text_icon_,
                D2D1::RectF(node.x + nw - 22.0f, node.y + 4.0f, node.x + nw - 6.0f, node.y + rpa::theme::kNodeHeaderHeight),
                brush_);
        }

        /* 錯誤氣泡（節點下方） */
        if (est == NodeExecVisualState::Failed) {
            if (auto eit = node_errors_.find(node.node_id); eit != node_errors_.end() && !eit->second.empty() && text_small_) {
                D2D1_RECT_F er{ node.x, node.y + nh + 4.0f, node.x + std::max(nw, 240.0f), node.y + nh + 24.0f };
                text_small_->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_LEADING);
                std::wstring we = rpa::Utf8ToWide("✕ " + eit->second);
                rpa::theme::DrawStatusBadge(render_target_, brush_, text_small_, er, we.c_str(),
                    rpa::theme::kStateError.WithAlpha(0x36).ToD2D(), rpa::theme::kStateError.ToD2D());
            }
        }

        /* 端口繪製 */
        for (const auto& ph : CollectNodePorts(node, *spec)) {
            bool connected = ph.is_exec
                ? doc_->IsExecPortConnected(node.node_id, ph.port_id, ph.is_output)
                : (ph.is_output ? doc_->IsOutputPortConnected(node.node_id, ph.port_id)
                                : doc_->IsInputPortConnected(node.node_id, ph.port_id));

            bool dim_port = wiring_ && !IsPortCompatibleWithWireStart(ph);
            bool hi_port  = wiring_ && IsPortCompatibleWithWireStart(ph);

            if (ph.is_exec) {
                auto col = rpa::theme::kExecWire;
                if (dim_port) col = col.WithAlpha(0x40);
                rpa::theme::DrawExecPortGlyph(d2d_factory_, render_target_, brush_, ph.world_pos,
                    hi_port ? 5.8f : 4.6f, connected, col.ToD2D());
            } else {
                auto col = rpa::theme::ColorForDataType(ph.data_type);
                if (dim_port) col = col.WithAlpha(0x40);
                rpa::theme::DrawDataPortGlyph(d2d_factory_, render_target_, brush_, ph.world_pos,
                    hi_port ? 5.8f : 4.5f, ph.data_type, connected, col.ToD2D());
            }

            if (doc_->zoom >= 0.50f && text_port_) {
                std::string label = ph.display_name.empty() ? ph.port_id : ph.display_name;
                if (!ph.is_exec && !ph.is_output && !connected) {
                    std::string dv = doc_->GetInputDefaultDisplayValue(node.node_id, ph.port_id);
                    if (!dv.empty()) {
                        if (dv.size() > 10) dv = dv.substr(0, 8) + "…";
                        label += " [" + dv + "]";
                    }
                }
                std::wstring plbl = rpa::Utf8ToWide(label);
                brush_->SetColor((dim_port || dim) ? rpa::theme::kTextDisabled.ToD2D() : rpa::theme::kTextSecondary.ToD2D());
                D2D1_RECT_F tr = ph.is_output
                    ? D2D1::RectF(node.x + nw * 0.42f, ph.world_pos.y - 9.0f, node.x + nw - 10.0f, ph.world_pos.y + 9.0f)
                    : D2D1::RectF(node.x + 10.0f, ph.world_pos.y - 9.0f, node.x + nw * 0.65f, ph.world_pos.y + 9.0f);
                text_port_->SetTextAlignment(ph.is_output ? DWRITE_TEXT_ALIGNMENT_TRAILING : DWRITE_TEXT_ALIGNMENT_LEADING);
                render_target_->DrawTextW(plbl.c_str(), static_cast<UINT32>(plbl.size()), text_port_, tr, brush_);
            }
        }

        /* 底部通用參數摘要 */
        if (doc_->zoom >= 0.50f && text_small_) {
            std::string sum = BuildNodeConfigSummary(node, *spec);
            if (!sum.empty()) {
                std::wstring ws = rpa::Utf8ToWide(sum);
                brush_->SetColor(rpa::theme::kTextDisabled.ToD2D());
                text_small_->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_LEADING);
                render_target_->DrawTextW(ws.c_str(), static_cast<UINT32>(ws.size()), text_small_,
                    D2D1::RectF(node.x + 10.0f, node.y + nh - 20.0f, node.x + nw - 10.0f, node.y + nh - 4.0f),
                    brush_);
            }
        }
    }

    /* 7. 框選矩形 */
    if (marquee_) {
        D2D1_RECT_F mr = D2D1::RectF(
            std::min(marquee_start_world_.x, marquee_end_world_.x),
            std::min(marquee_start_world_.y, marquee_end_world_.y),
            std::max(marquee_start_world_.x, marquee_end_world_.x),
            std::max(marquee_start_world_.y, marquee_end_world_.y)
        );
        brush_->SetColor(rpa::theme::kAccentMuted.ToD2D());
        render_target_->FillRectangle(mr, brush_);
        brush_->SetColor(rpa::theme::kAccent.ToD2D());
        render_target_->DrawRectangle(mr, brush_, 1.2f / doc_->zoom);
    }

    /* 切換回 DIP 螢幕座標繪製 HUD（迷你地圖與快速新增面板） */
    render_target_->SetTransform(D2D1::Matrix3x2F::Identity());

    if (wiring_ && text_small_) {
        D2D1_POINT_2F cur_dip{
            wire_cursor_world_.x * doc_->zoom + doc_->pan_x + 14.0f,
            wire_cursor_world_.y * doc_->zoom + doc_->pan_y - 10.0f
        };
        std::wstring tip = wire_start_.is_exec ? L"控制流" : L"資料流";
        rpa::theme::DrawStatusBadge(render_target_, brush_, text_small_,
            D2D1::RectF(cur_dip.x, cur_dip.y, cur_dip.x + 56.0f, cur_dip.y + 20.0f),
            tip.c_str(), rpa::theme::kBgElevated.ToD2D(), rpa::theme::kTextPrimary.ToD2D());
    }

    if (show_minimap_ && vw > 260.0f && vh > 180.0f) {
        RenderMinimap(vw, vh);
    }
    if (quick_add_open_) {
        RenderQuickAddPopup(vw, vh);
    }

    HRESULT hr = render_target_->EndDraw();
    if (hr == D2DERR_RECREATE_TARGET) {
        DiscardD2DResources();
    }
}

void StudioCanvas::RenderMinimap(float view_w_dip, float view_h_dip) {
    const float mw = 156.0f, mh = 100.0f;
    const float mx = view_w_dip - mw - 12.0f;
    const float my = view_h_dip - mh - 12.0f;

    D2D1_ROUNDED_RECT bg = D2D1::RoundedRect(D2D1::RectF(mx, my, mx + mw, my + mh), 4.0f, 4.0f);
    brush_->SetColor(rpa::theme::kBgPanel.WithAlpha(0xD8).ToD2D());
    render_target_->FillRoundedRectangle(bg, brush_);
    brush_->SetColor(rpa::theme::kBorderDefault.ToD2D());
    render_target_->DrawRoundedRectangle(bg, brush_, 1.0f);

    if (doc_->nodes.empty()) return;

    float min_x = 1e9f, min_y = 1e9f, max_x = -1e9f, max_y = -1e9f;
    for (const auto& n : doc_->nodes) {
        min_x = std::min(min_x, n.x);
        min_y = std::min(min_y, n.y);
        max_x = std::max(max_x, n.x + 220.0f);
        max_y = std::max(max_y, n.y + 90.0f);
    }
    D2D1_POINT_2F vtl = DipToWorld(0, 0);
    D2D1_POINT_2F vbr = DipToWorld(view_w_dip, view_h_dip);
    min_x = std::min(min_x, vtl.x);
    min_y = std::min(min_y, vtl.y);
    max_x = std::max(max_x, vbr.x);
    max_y = std::max(max_y, vbr.y);

    float bw = std::max(200.0f, max_x - min_x);
    float bh = std::max(200.0f, max_y - min_y);
    float sc = std::min((mw - 12.0f) / bw, (mh - 12.0f) / bh);
    float ox = mx + 6.0f;
    float oy = my + 6.0f;

    render_target_->PushAxisAlignedClip(D2D1::RectF(mx + 2, my + 2, mx + mw - 2, my + mh - 2), D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);
    for (const auto& n : doc_->nodes) {
        const NodeSpec* sp = catalog_->Find(n.module_id);
        auto col = sp ? rpa::theme::ColorForNodeCategory(sp->node_kind, sp->category) : rpa::theme::kAccent;
        bool sel = selected_nodes_.count(n.node_id) > 0;
        brush_->SetColor(sel ? rpa::theme::kAccent.ToD2D() : col.WithAlpha(0xB0).ToD2D());
        float rx = ox + (n.x - min_x) * sc;
        float ry = oy + (n.y - min_y) * sc;
        render_target_->FillRectangle(D2D1::RectF(rx, ry, rx + std::max(3.0f, 200.0f * sc), ry + std::max(2.0f, 70.0f * sc)), brush_);
    }

    D2D1_RECT_F vr{
        ox + (vtl.x - min_x) * sc, oy + (vtl.y - min_y) * sc,
        ox + (vbr.x - min_x) * sc, oy + (vbr.y - min_y) * sc
    };
    brush_->SetColor(rpa::theme::kAccent.WithAlpha(0x28).ToD2D());
    render_target_->FillRectangle(vr, brush_);
    brush_->SetColor(rpa::theme::kAccent.ToD2D());
    render_target_->DrawRectangle(vr, brush_, 1.0f);
    render_target_->PopAxisAlignedClip();
}

void StudioCanvas::RenderQuickAddPopup(float /*view_w_dip*/, float /*view_h_dip*/) {
    float pw = 260.0f;
    float row_h = 24.0f;
    float ph = 42.0f + std::max<size_t>(1, quick_matches_.size()) * row_h + 8.0f;

    D2D1_ROUNDED_RECT bg = D2D1::RoundedRect(
        D2D1::RectF(quick_add_dip_x_, quick_add_dip_y_, quick_add_dip_x_ + pw, quick_add_dip_y_ + ph),
        4.0f, 4.0f
    );
    brush_->SetColor(rpa::theme::kBgElevated.ToD2D());
    render_target_->FillRoundedRectangle(bg, brush_);
    brush_->SetColor(rpa::theme::kBorderStrong.ToD2D());
    render_target_->DrawRoundedRectangle(bg, brush_, 1.2f);

    float y = quick_add_dip_y_ + 42.0f;
    if (quick_matches_.empty() && text_small_) {
        brush_->SetColor(rpa::theme::kTextDisabled.ToD2D());
        render_target_->DrawTextW(L"無符合的模塊", 6, text_small_,
            D2D1::RectF(quick_add_dip_x_ + 12.0f, y, quick_add_dip_x_ + pw - 12.0f, y + row_h), brush_);
        return;
    }

    for (size_t i = 0; i < quick_matches_.size(); ++i) {
        const auto* sp = quick_matches_[i];
        bool sel = (static_cast<int>(i) == quick_sel_idx_);
        if (sel) {
            brush_->SetColor(rpa::theme::kAccentMuted.ToD2D());
            render_target_->FillRectangle(
                D2D1::RectF(quick_add_dip_x_ + 6.0f, y, quick_add_dip_x_ + pw - 6.0f, y + row_h), brush_);
        }
        auto col = rpa::theme::ColorForNodeCategory(sp->node_kind, sp->category);
        brush_->SetColor(col.ToD2D());
        render_target_->FillEllipse(D2D1::Ellipse(D2D1::Point2F(quick_add_dip_x_ + 16.0f, y + row_h * 0.5f), 3.0f, 3.0f), brush_);

        if (text_port_) {
            brush_->SetColor(rpa::theme::kTextPrimary.ToD2D());
            text_port_->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_LEADING);
            std::wstring nm = rpa::Utf8ToWide(sp->display_name);
            render_target_->DrawTextW(nm.c_str(), static_cast<UINT32>(nm.size()), text_port_,
                D2D1::RectF(quick_add_dip_x_ + 26.0f, y, quick_add_dip_x_ + pw - 86.0f, y + row_h), brush_);
        }
        if (text_small_) {
            brush_->SetColor(rpa::theme::kTextDisabled.ToD2D());
            text_small_->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_TRAILING);
            std::wstring cat = rpa::Utf8ToWide(sp->category);
            render_target_->DrawTextW(cat.c_str(), static_cast<UINT32>(cat.size()), text_small_,
                D2D1::RectF(quick_add_dip_x_ + pw - 90.0f, y, quick_add_dip_x_ + pw - 10.0f, y + row_h), brush_);
            text_small_->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_LEADING);
        }
        y += row_h;
    }
}

LRESULT CALLBACK StudioCanvas::WndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    auto* self = reinterpret_cast<StudioCanvas*>(::GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    if (msg == WM_CREATE) {
        auto* cs = reinterpret_cast<CREATESTRUCTW*>(lParam);
        self = static_cast<StudioCanvas*>(cs->lpCreateParams);
        ::SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
    }
    return self ? self->HandleMessage(msg, wParam, lParam) : ::DefWindowProcW(hwnd, msg, wParam, lParam);
}

LRESULT StudioCanvas::HandleMessage(UINT msg, WPARAM wParam, LPARAM lParam) {
    switch (msg) {
        case WM_MEASUREITEM:
            if (DarkPopupMenu::HandleMeasureItem(hwnd_, reinterpret_cast<MEASUREITEMSTRUCT*>(lParam), dpi_)) {
                return TRUE;
            }
            break;
        case WM_DRAWITEM:
            if (DarkPopupMenu::HandleDrawItem(hwnd_, reinterpret_cast<const DRAWITEMSTRUCT*>(lParam), dpi_)) {
                return TRUE;
            }
            break;
        case WM_PAINT: {
            PAINTSTRUCT ps{};
            ::BeginPaint(hwnd_, &ps);
            Render();
            ::EndPaint(hwnd_, &ps);
            return 0;
        }
        case WM_TIMER:
            if (wParam == IDT_CANVAS_ANIM) {
                anim_phase_ += 0.14f;
                if (dash_style_) {
                    /* 同步刷新流動感 */
                }
                Invalidate();
                return 0;
            }
            break;
        case WM_CTLCOLOREDIT: {
            HDC hdc = reinterpret_cast<HDC>(wParam);
            ::SetTextColor(hdc, rpa::theme::kTextPrimary.ToColorRef());
            ::SetBkColor(hdc, rpa::theme::kBgInput.ToColorRef());
            return reinterpret_cast<LRESULT>(quick_edit_brush_);
        }
        case WM_COMMAND: {
            if (LOWORD(wParam) == IDC_QUICK_SEARCH_EDIT && HIWORD(wParam) == EN_CHANGE && quick_edit_) {
                int len = ::GetWindowTextLengthW(quick_edit_);
                std::wstring wb(static_cast<size_t>(len + 1), L'\0');
                int got = ::GetWindowTextW(quick_edit_, wb.data(), len + 1);
                wb.resize(static_cast<size_t>(got > 0 ? got : 0));
                quick_query_ = rpa::WideToUtf8(wb);
                quick_sel_idx_ = 0;
                RebuildQuickAddMatches();
                Invalidate();
                return 0;
            }
            break;
        }
        case WM_LBUTTONDOWN: {
            ::SetFocus(hwnd_);
            int sx = static_cast<int>(static_cast<short>(LOWORD(lParam)));
            int sy = static_cast<int>(static_cast<short>(HIWORD(lParam)));
            D2D1_POINT_2F dip = ScreenPxToDip(sx, sy);

            if (quick_add_open_) {
                float row_h = 24.0f;
                float ph = 42.0f + std::max<size_t>(1, quick_matches_.size()) * row_h + 8.0f;
                if (dip.x >= quick_add_dip_x_ && dip.x <= quick_add_dip_x_ + 260.0f &&
                    dip.y >= quick_add_dip_y_ && dip.y <= quick_add_dip_y_ + ph) {
                    int idx = static_cast<int>((dip.y - quick_add_dip_y_ - 42.0f) / row_h);
                    if (idx >= 0 && idx < static_cast<int>(quick_matches_.size())) {
                        ConfirmQuickAdd(static_cast<size_t>(idx));
                    }
                    return 0;
                }
                CloseQuickAdd();
            }

            /* 檢查迷你地圖點擊 */
            RECT rc{};
            ::GetClientRect(hwnd_, &rc);
            float vw = rpa::theme::UnscaleDipF(static_cast<float>(rc.right - rc.left), dpi_);
            float vh = rpa::theme::UnscaleDipF(static_cast<float>(rc.bottom - rc.top), dpi_);
            if (show_minimap_ && vw > 260.0f && vh > 180.0f) {
                float mx = vw - 168.0f, my = vh - 112.0f;
                if (dip.x >= mx && dip.x <= mx + 156.0f && dip.y >= my && dip.y <= my + 100.0f) {
                    minimap_dragging_ = true;
                    ::SetCapture(hwnd_);
                    return 0;
                }
            }

            if (space_held_) {
                panning_ = true;
                last_mouse_px_ = { sx, sy };
                ::SetCapture(hwnd_);
                return 0;
            }

            D2D1_POINT_2F wpt = DipToWorld(dip.x, dip.y);
            bool ctrl  = (::GetKeyState(VK_CONTROL) & 0x8000) != 0;
            bool shift = (::GetKeyState(VK_SHIFT)   & 0x8000) != 0;
            bool alt   = (::GetKeyState(VK_MENU)    & 0x8000) != 0;

            PortHit ph;
            if (!read_only_ && HitTestPort(wpt, ph)) {
                if (alt) {
                    if (undo_) undo_->PushSnapshot(*doc_);
                    size_t removed = doc_->DisconnectPort(ph.node_id, ph.port_id, ph.is_exec, ph.is_output);
                    ReportStatus("已斷開 " + std::to_string(removed) + " 條連線");
                    if (doc_changed_cb_) doc_changed_cb_();
                    Invalidate();
                    return 0;
                }
                wiring_ = true;
                wire_start_ = ph;
                wire_cursor_world_ = wpt;
                ::SetCapture(hwnd_);
                Invalidate();
                return 0;
            }

            std::string hit_id = HitTestNode(wpt);
            if (!hit_id.empty()) {
                selected_note_id_.clear();
                selected_edge_ = {};
                if (ctrl) {
                    if (selected_nodes_.count(hit_id)) selected_nodes_.erase(hit_id);
                    else selected_nodes_.insert(hit_id);
                } else if (shift) {
                    selected_nodes_.insert(hit_id);
                } else if (!selected_nodes_.count(hit_id)) {
                    selected_nodes_.clear();
                    selected_nodes_.insert(hit_id);
                }
                primary_selected_node_ = selected_nodes_.count(hit_id)
                    ? hit_id
                    : (selected_nodes_.empty() ? "" : *selected_nodes_.begin());
                NotifySelectionChanged();

                if (!read_only_ && selected_nodes_.count(hit_id)) {
                    dragging_nodes_   = true;
                    drag_pushed_undo_ = false;
                    drag_last_world_  = wpt;
                    drag_orig_positions_.clear();
                    for (const auto& nid : selected_nodes_) {
                        if (const DocNode* dn = doc_->FindNode(nid)) {
                            drag_orig_positions_[nid] = D2D1::Point2F(dn->x, dn->y);
                        }
                    }
                    ::SetCapture(hwnd_);
                }
                Invalidate();
                return 0;
            }

            /* 連線點擊選取 */
            EdgeHit eh = HitTestEdge(wpt);
            if (eh.valid) {
                selected_nodes_.clear();
                primary_selected_node_.clear();
                selected_note_id_.clear();
                selected_edge_ = eh;
                NotifySelectionChanged();
                Invalidate();
                return 0;
            }

            /* 備註框點擊 */
            bool on_resize = false;
            std::string hit_note = HitTestNote(wpt, &on_resize);
            if (!hit_note.empty()) {
                selected_nodes_.clear();
                primary_selected_node_.clear();
                selected_edge_ = {};
                selected_note_id_ = hit_note;
                NotifySelectionChanged();
                if (!read_only_) {
                    if (on_resize) resizing_note_ = true;
                    else           dragging_note_ = true;
                    drag_pushed_undo_ = false;
                    drag_last_world_  = wpt;
                    ::SetCapture(hwnd_);
                }
                Invalidate();
                return 0;
            }

            /* 空白處左鍵：開始框選 */
            if (!ctrl && !shift) {
                selected_nodes_.clear();
                primary_selected_node_.clear();
                selected_note_id_.clear();
                selected_edge_ = {};
                NotifySelectionChanged();
            }
            marquee_ = true;
            marquee_start_world_ = wpt;
            marquee_end_world_   = wpt;
            ::SetCapture(hwnd_);
            Invalidate();
            return 0;
        }
        case WM_LBUTTONDBLCLK: {
            int sx = static_cast<int>(static_cast<short>(LOWORD(lParam)));
            int sy = static_cast<int>(static_cast<short>(HIWORD(lParam)));
            std::string hit_id = HitTestNode(ScreenPxToWorld(sx, sy));
            if (!hit_id.empty()) {
                OpenSelectedOrNodeConfig(hit_id);
            }
            return 0;
        }
        case WM_MBUTTONDOWN: {
            panning_ = true;
            last_mouse_px_ = { static_cast<int>(static_cast<short>(LOWORD(lParam))),
                               static_cast<int>(static_cast<short>(HIWORD(lParam))) };
            ::SetCapture(hwnd_);
            return 0;
        }
        case WM_MOUSEMOVE: {
            int sx = static_cast<int>(static_cast<short>(LOWORD(lParam)));
            int sy = static_cast<int>(static_cast<short>(HIWORD(lParam)));
            D2D1_POINT_2F dip = ScreenPxToDip(sx, sy);
            D2D1_POINT_2F wpt = DipToWorld(dip.x, dip.y);
            if (cursor_cb_) cursor_cb_(wpt.x, wpt.y);

            if (panning_) {
                D2D1_POINT_2F prev_dip = ScreenPxToDip(last_mouse_px_.x, last_mouse_px_.y);
                doc_->pan_x += (dip.x - prev_dip.x);
                doc_->pan_y += (dip.y - prev_dip.y);
                last_mouse_px_ = { sx, sy };
                Invalidate();
            } else if (dragging_nodes_ && !drag_orig_positions_.empty()) {
                if (!drag_pushed_undo_ && undo_) {
                    undo_->PushSnapshot(*doc_);
                    drag_pushed_undo_ = true;
                }
                float dx = wpt.x - drag_last_world_.x;
                float dy = wpt.y - drag_last_world_.y;
                bool snap = ((::GetKeyState(VK_MENU) & 0x8000) == 0);
                for (const auto& kv : drag_orig_positions_) {
                    if (DocNode* n = doc_->FindNode(kv.first)) {
                        float nx = kv.second.x + dx;
                        float ny = kv.second.y + dy;
                        if (snap) {
                            nx = std::round(nx / rpa::theme::kCanvasSnapStep) * rpa::theme::kCanvasSnapStep;
                            ny = std::round(ny / rpa::theme::kCanvasSnapStep) * rpa::theme::kCanvasSnapStep;
                        }
                        n->x = nx;
                        n->y = ny;
                    }
                }
                Invalidate();
            } else if ((dragging_note_ || resizing_note_) && !selected_note_id_.empty()) {
                if (!drag_pushed_undo_ && undo_) {
                    undo_->PushSnapshot(*doc_);
                    drag_pushed_undo_ = true;
                }
                float dx = wpt.x - drag_last_world_.x;
                float dy = wpt.y - drag_last_world_.y;
                if (DocNote* nt = doc_->FindNote(selected_note_id_)) {
                    if (dragging_note_) { nt->x += dx; nt->y += dy; }
                    else {
                        nt->width  = std::max(140.0f, nt->width + dx);
                        nt->height = std::max(80.0f,  nt->height + dy);
                    }
                }
                drag_last_world_ = wpt;
                Invalidate();
            } else if (wiring_) {
                wire_cursor_world_ = wpt;
                Invalidate();
            } else if (marquee_) {
                marquee_end_world_ = wpt;
                Invalidate();
            } else {
                std::string hn = HitTestNode(wpt);
                EdgeHit he = hn.empty() ? HitTestEdge(wpt) : EdgeHit{};
                bool chg = (hn != hover_node_id_) ||
                           (he.valid != hover_edge_.valid) ||
                           (he.from_node != hover_edge_.from_node || he.to_node != hover_edge_.to_node ||
                            he.from_port != hover_edge_.from_port || he.to_port != hover_edge_.to_port);
                if (chg) {
                    hover_node_id_ = hn;
                    hover_edge_    = he;
                    Invalidate();
                }
            }
            return 0;
        }
        case WM_LBUTTONUP: {
            int sx = static_cast<int>(static_cast<short>(LOWORD(lParam)));
            int sy = static_cast<int>(static_cast<short>(HIWORD(lParam)));
            D2D1_POINT_2F dip = ScreenPxToDip(sx, sy);
            D2D1_POINT_2F wpt = DipToWorld(dip.x, dip.y);

            if (minimap_dragging_) {
                minimap_dragging_ = false;
                ::ReleaseCapture();
                return 0;
            }
            if (panning_ && space_held_) {
                panning_ = false;
                ::ReleaseCapture();
                return 0;
            }
            if (wiring_) {
                wiring_ = false;
                ::ReleaseCapture();
                PortHit end_hit;
                if (HitTestPort(wpt, end_hit)) {
                    if (end_hit.is_exec == wire_start_.is_exec && end_hit.is_output != wire_start_.is_output) {
                        if (undo_) undo_->PushSnapshot(*doc_);
                        const PortHit& src = wire_start_.is_output ? wire_start_ : end_hit;
                        const PortHit& dst = wire_start_.is_output ? end_hit : wire_start_;
                        std::string err;
                        bool ok = src.is_exec
                            ? doc_->TryAddFlowEdge(*catalog_, src.node_id, src.port_id, dst.node_id, dst.port_id, &err)
                            : doc_->TryAddDataEdge(*catalog_, src.node_id, src.port_id, dst.node_id, dst.port_id, &err);
                        ReportStatus(ok ? "連線成功" : ("連線失敗: " + err));
                        if (ok && doc_changed_cb_) doc_changed_cb_();
                    } else {
                        ReportStatus("端口方向或流類型不相容");
                    }
                } else if (HitTestNode(wpt).empty()) {
                    /* 拖到空白處放開 -> 開啟相容快速新增 */
                    OpenQuickAdd(wpt, dip.x, dip.y, true);
                }
                Invalidate();
                return 0;
            }
            if (marquee_) {
                marquee_ = false;
                ::ReleaseCapture();
                float l = std::min(marquee_start_world_.x, marquee_end_world_.x);
                float r = std::max(marquee_start_world_.x, marquee_end_world_.x);
                float t = std::min(marquee_start_world_.y, marquee_end_world_.y);
                float b = std::max(marquee_start_world_.y, marquee_end_world_.y);
                if (r - l > 4.0f || b - t > 4.0f) {
                    for (const auto& n : doc_->nodes) {
                        const NodeSpec* sp = catalog_->Find(n.module_id);
                        float nw = sp ? ComputeNodeWidth(n, *sp) : 200.0f;
                        float nh = sp ? ComputeNodeHeight(n, *sp) : 80.0f;
                        if (n.x + nw >= l && n.x <= r && n.y + nh >= t && n.y <= b) {
                            selected_nodes_.insert(n.node_id);
                            if (primary_selected_node_.empty()) primary_selected_node_ = n.node_id;
                        }
                    }
                    NotifySelectionChanged();
                }
                Invalidate();
                return 0;
            }
            if (dragging_nodes_ || dragging_note_ || resizing_note_) {
                dragging_nodes_ = false;
                dragging_note_  = false;
                resizing_note_  = false;
                drag_orig_positions_.clear();
                ::ReleaseCapture();
                if (drag_pushed_undo_ && doc_changed_cb_) doc_changed_cb_();
            }
            return 0;
        }
        case WM_MBUTTONUP:
            if (panning_) {
                panning_ = false;
                ::ReleaseCapture();
            }
            return 0;
        case WM_RBUTTONUP: {
            int sx = static_cast<int>(static_cast<short>(LOWORD(lParam)));
            int sy = static_cast<int>(static_cast<short>(HIWORD(lParam)));
            POINT pt{ sx, sy };
            ::ClientToScreen(hwnd_, &pt);
            D2D1_POINT_2F dip = ScreenPxToDip(sx, sy);
            D2D1_POINT_2F wpt = DipToWorld(dip.x, dip.y);
            std::string hit_id = HitTestNode(wpt);
            if (!hit_id.empty()) {
                if (!selected_nodes_.count(hit_id)) {
                    selected_nodes_.clear();
                    selected_nodes_.insert(hit_id);
                    primary_selected_node_ = hit_id;
                    selected_note_id_.clear();
                    NotifySelectionChanged();
                }
                Invalidate();
                ShowNodeContextMenu(hit_id, pt.x, pt.y);
            } else {
                EdgeHit eh = HitTestEdge(wpt);
                if (eh.valid) {
                    ShowEdgeContextMenu(eh, pt.x, pt.y);
                } else {
                    OpenQuickAdd(wpt, dip.x, dip.y, false);
                }
            }
            return 0;
        }
        case WM_MOUSEWHEEL: {
            POINT pt{ static_cast<short>(LOWORD(lParam)), static_cast<short>(HIWORD(lParam)) };
            ::ScreenToClient(hwnd_, &pt);
            D2D1_POINT_2F dip = ScreenPxToDip(pt.x, pt.y);
            D2D1_POINT_2F anchor = DipToWorld(dip.x, dip.y);

            short delta = GET_WHEEL_DELTA_WPARAM(wParam);
            bool fine = (::GetKeyState(VK_CONTROL) & 0x8000) != 0;
            float factor = (delta > 0) ? (fine ? 1.05f : 1.14f) : (fine ? 0.95f : 0.88f);
            doc_->zoom = std::clamp(doc_->zoom * factor, 0.1f, 3.0f);
            /* 游標錨點縮放 */
            doc_->pan_x = dip.x - anchor.x * doc_->zoom;
            doc_->pan_y = dip.y - anchor.y * doc_->zoom;
            Invalidate();
            if (doc_changed_cb_) doc_changed_cb_();
            return 0;
        }
        case WM_KEYDOWN: {
            if (wParam == VK_SPACE) { space_held_ = true; return 0; }
            if (wParam == VK_TAB && !read_only_) {
                RECT rc{};
                ::GetClientRect(hwnd_, &rc);
                float cx = rpa::theme::UnscaleDipF(static_cast<float>(rc.right - rc.left), dpi_) * 0.5f;
                float cy = rpa::theme::UnscaleDipF(static_cast<float>(rc.bottom - rc.top), dpi_) * 0.5f;
                OpenQuickAdd(DipToWorld(cx, cy), cx - 130.0f, cy - 80.0f, false);
                return 0;
            }
            if (wParam == 'M') { ToggleMinimap(); return 0; }
            if (wParam == VK_DELETE) { DeleteSelection(); return 0; }
            if (wParam == VK_ESCAPE && quick_add_open_) { CloseQuickAdd(); return 0; }
            break;
        }
        case WM_KEYUP:
            if (wParam == VK_SPACE) { space_held_ = false; return 0; }
            break;
    }
    return ::DefWindowProcW(hwnd_, msg, wParam, lParam);
}

} /* namespace rpa::studio */
