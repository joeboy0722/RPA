#include "property_inspector.h"
#include "rpa_dpi_utils.h"
#include "rpa_json.h"
#include "rpa_os_utils.h"
#include "rpa_theme_tokens.h"

#include <algorithm>
#include <cstdlib>

namespace rpa::studio {
namespace {

constexpr UINT kCtrlIdBase = 7100;

std::string GetCtrlUtf8(HWND ctrl) {
    int len = ::GetWindowTextLengthW(ctrl);
    if (len <= 0) return {};
    std::wstring w(static_cast<size_t>(len + 1), L'\0');
    int got = ::GetWindowTextW(ctrl, w.data(), len + 1);
    w.resize(static_cast<size_t>(got > 0 ? got : 0));
    return rpa::WideToUtf8(w);
}

std::string JsonValToDisplay(const rpa::JsonValue& v) {
    if (v.IsString()) return v.AsString();
    if (v.IsBool())   return v.AsBool() ? "true" : "false";
    if (v.IsInt64())  return std::to_string(v.AsInt64());
    return rpa::SerializeJson(v, false);
}

} /* namespace */

PropertyInspector::PropertyInspector(StudioDocument* doc, const NodeCatalog* catalog)
    : doc_(doc), catalog_(catalog) {}

PropertyInspector::~PropertyInspector() {
    ClearDynamicControls();
    if (font_ui_)   ::DeleteObject(font_ui_);
    if (font_bold_) ::DeleteObject(font_bold_);
    if (font_mono_) ::DeleteObject(font_mono_);
    if (br_panel_)  ::DeleteObject(br_panel_);
    if (br_input_)  ::DeleteObject(br_input_);
}

void PropertyInspector::UpdateFonts() {
    if (font_ui_)   ::DeleteObject(font_ui_);
    if (font_bold_) ::DeleteObject(font_bold_);
    if (font_mono_) ::DeleteObject(font_mono_);
    font_ui_   = rpa::theme::CreateScaledUiFont(dpi_, 11.5f, FW_NORMAL, false);
    font_bold_ = rpa::theme::CreateScaledUiFont(dpi_, 12.0f, FW_SEMIBOLD, false);
    font_mono_ = rpa::theme::CreateScaledUiFont(dpi_, 11.0f, FW_NORMAL, true);
}

bool PropertyInspector::Create(HWND parent, HINSTANCE hInst, int x, int y, int w, int h) {
    hinst_ = hInst;
    const wchar_t* cls = L"RpaStudioPropertyInspector";
    WNDCLASSEXW wc{};
    if (!::GetClassInfoExW(hInst, cls, &wc)) {
        wc.cbSize        = sizeof(WNDCLASSEXW);
        wc.lpfnWndProc   = &PropertyInspector::WndProc;
        wc.hInstance     = hInst;
        wc.hCursor       = ::LoadCursorW(nullptr, IDC_ARROW);
        wc.lpszClassName = cls;
        if (!::RegisterClassExW(&wc)) return false;
    }

    hwnd_ = ::CreateWindowExW(0, cls, L"", WS_CHILD | WS_VISIBLE | WS_CLIPCHILDREN,
                              x, y, w, h, parent, nullptr, hInst, this);
    if (!hwnd_) return false;
    dpi_ = rpa::theme::GetWindowDpi(hwnd_);
    br_panel_ = ::CreateSolidBrush(rpa::theme::kBgPanel.ToColorRef());
    br_input_ = ::CreateSolidBrush(rpa::theme::kBgInput.ToColorRef());
    UpdateFonts();
    RebuildControls();
    return true;
}

void PropertyInspector::Resize(int x, int y, int w, int h) {
    if (!hwnd_) return;
    UINT new_dpi = rpa::theme::GetWindowDpi(hwnd_);
    if (new_dpi != dpi_) {
        dpi_ = new_dpi;
        UpdateFonts();
    }
    ::MoveWindow(hwnd_, x, y, w, h, TRUE);
    RebuildControls();
}

void PropertyInspector::Refresh() {
    RebuildControls();
}

void PropertyInspector::SetSelectedNode(const std::string& node_id) {
    if (selected_node_id_ == node_id && selected_note_id_.empty() && !show_variables_) return;
    selected_node_id_ = node_id;
    selected_note_id_.clear();
    if (!node_id.empty()) show_variables_ = false;
    scroll_y_ = 0;
    RebuildControls();
}

void PropertyInspector::SetSelectedNote(const std::string& note_id) {
    selected_note_id_ = note_id;
    selected_node_id_.clear();
    if (!note_id.empty()) show_variables_ = false;
    scroll_y_ = 0;
    RebuildControls();
}

void PropertyInspector::SetReadOnly(bool ro) {
    if (read_only_ == ro) return;
    read_only_ = ro;
    RebuildControls();
}

void PropertyInspector::SwitchTab(bool show_variables) {
    if (show_variables_ == show_variables) return;
    show_variables_ = show_variables;
    scroll_y_ = 0;
    RebuildControls();
}

void PropertyInspector::SetNodeTelemetry(const std::string& node_id, const NodeExecTelemetry& tel) {
    telemetry_[node_id] = tel;
    if (selected_node_id_ == node_id && !show_variables_) {
        RebuildControls();
    }
}

void PropertyInspector::ClearAllTelemetry() {
    telemetry_.clear();
    if (!selected_node_id_.empty() && !show_variables_) {
        RebuildControls();
    }
}

void PropertyInspector::ClearDynamicControls() {
    for (const auto& b : bindings_) {
        if (b.ctrl && ::IsWindow(b.ctrl)) {
            ::DestroyWindow(b.ctrl);
        }
    }
    bindings_.clear();
    labels_.clear();
}

void PropertyInspector::RebuildControls() {
    if (!hwnd_ || !doc_) return;
    rebuilding_ = true;
    ClearDynamicControls();

    RECT rc{};
    ::GetClientRect(hwnd_, &rc);
    int w = std::max(180, static_cast<int>(rc.right - rc.left));
    auto S = [&](int dip) { return rpa::theme::ScaleDip(dip, dpi_); };

    UINT next_id = kCtrlIdBase;
    auto add_btn = [&](FieldKind kind, const std::wstring& txt, int bx, int by, int bw, int bh,
                       const std::string& key = "", size_t idx = 0, bool primary = false, bool danger = false, bool disabled = false) {
        UINT id = next_id++;
        HWND h = ::CreateWindowExW(0, L"BUTTON", txt.c_str(),
            WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_OWNERDRAW | (disabled ? WS_DISABLED : 0),
            bx, by, bw, bh, hwnd_, reinterpret_cast<HMENU>(static_cast<UINT_PTR>(id)), hinst_, nullptr);
        ::SendMessageW(h, WM_SETFONT, reinterpret_cast<WPARAM>(font_ui_), TRUE);
        bindings_.push_back({ h, id, kind, key, idx, RPA_TYPE_STRING, primary, danger });
        return h;
    };

    auto add_edit = [&](FieldKind kind, const std::string& val, int ex, int ey, int ew, int eh,
                        const std::string& key, size_t idx, uint32_t dt, bool multiline = false, bool mono = false) {
        UINT id = next_id++;
        DWORD style = WS_CHILD | WS_VISIBLE | WS_TABSTOP | WS_BORDER |
                      (multiline ? (ES_MULTILINE | ES_AUTOVSCROLL | ES_WANTRETURN) : ES_AUTOHSCROLL) |
                      (read_only_ ? ES_READONLY : 0);
        std::wstring wv = rpa::Utf8ToWide(val);
        HWND h = ::CreateWindowExW(0, L"EDIT", wv.c_str(), style,
            ex, ey, ew, eh, hwnd_, reinterpret_cast<HMENU>(static_cast<UINT_PTR>(id)), hinst_, nullptr);
        ::SendMessageW(h, WM_SETFONT, reinterpret_cast<WPARAM>(mono ? font_mono_ : font_ui_), TRUE);
        bindings_.push_back({ h, id, kind, key, idx, dt, false, false });
        return h;
    };

    /* 頂部固定頁籤列 */
    int tab_h = S(28);
    int half_w = (w - S(16)) / 2;
    add_btn(FieldKind::TabNode, L"節點屬性", S(8), S(4), half_w, S(22), "", 0, !show_variables_, false, false);
    add_btn(FieldKind::TabVars, L"工作流變數", S(8) + half_w + S(4), S(4), half_w - S(4), S(22), "", 0, show_variables_, false, false);

    int y = tab_h + S(8) - scroll_y_;
    int lx = S(12);
    int rw = w - S(24);

    if (show_variables_) {
        labels_.push_back({ { lx, y, lx + rw, y + S(20) }, L"工作流變數（Scope: 全域）", true, false, false });
        y += S(24);
        add_btn(FieldKind::VarAddBtn, L"+ 新增變數", lx, y, rw, S(26), "", 0, true, false, read_only_);
        y += S(34);

        for (size_t i = 0; i < doc_->variables.size(); ++i) {
            const auto& v = doc_->variables[i];
            labels_.push_back({ { lx, y, lx + S(48), y + S(22) }, L"名稱", false, true, false });
            add_edit(FieldKind::VarNameEdit, v.name, lx + S(48), y, rw - S(76), S(22), "", i, RPA_TYPE_STRING);
            add_btn(FieldKind::VarDeleteBtn, L"✕", lx + rw - S(24), y, S(24), S(22), "", i, false, true, read_only_);
            y += S(26);

            labels_.push_back({ { lx, y, lx + S(48), y + S(22) }, L"型別", false, true, false });
            UINT cid = next_id++;
            HWND cmb = ::CreateWindowExW(0, L"COMBOBOX", L"",
                WS_CHILD | WS_VISIBLE | WS_TABSTOP | CBS_DROPDOWNLIST | (read_only_ ? WS_DISABLED : 0),
                lx + S(48), y, rw - S(48), S(120), hwnd_, reinterpret_cast<HMENU>(static_cast<UINT_PTR>(cid)), hinst_, nullptr);
            ::SendMessageW(cmb, WM_SETFONT, reinterpret_cast<WPARAM>(font_ui_), TRUE);
            const wchar_t* types[] = { L"Int64", L"Float64", L"Bool", L"String" };
            int cur_sel = 0;
            for (int t = 0; t < 4; ++t) {
                ::SendMessageW(cmb, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(types[t]));
                if (rpa::WideToUtf8(types[t]) == v.type_name) cur_sel = t;
            }
            ::SendMessageW(cmb, CB_SETCURSEL, cur_sel, 0);
            bindings_.push_back({ cmb, cid, FieldKind::VarTypeCombo, "", i, RPA_TYPE_STRING, false, false });
            y += S(26);

            labels_.push_back({ { lx, y, lx + S(48), y + S(22) }, L"預設", false, true, false });
            add_edit(FieldKind::VarDefaultEdit, v.default_json, lx + S(48), y, rw - S(48), S(22), "", i, RPA_TYPE_STRING, false, true);
            y += S(32);
        }
        content_h_ = y + scroll_y_ + S(16);
    } else if (!selected_note_id_.empty()) {
        const DocNote* nt = doc_->FindNote(selected_note_id_);
        if (nt) {
            labels_.push_back({ { lx, y, lx + rw, y + S(20) }, L"畫布備註框", true, false, false });
            y += S(26);
            labels_.push_back({ { lx, y, lx + rw, y + S(18) }, L"標題", false, true, false });
            y += S(20);
            add_edit(FieldKind::NoteTitleEdit, nt->title, lx, y, rw, S(24), nt->note_id, 0, RPA_TYPE_STRING);
            y += S(30);
            labels_.push_back({ { lx, y, lx + rw, y + S(18) }, L"備註內容", false, true, false });
            y += S(20);
            add_edit(FieldKind::NoteTextEdit, nt->text, lx, y, rw, S(90), nt->note_id, 0, RPA_TYPE_STRING, true);
            y += S(98);
            add_btn(FieldKind::NoteColorCycle, L"切換備註色彩", lx, y, rw, S(26), nt->note_id, 0, false, false, read_only_);
            y += S(34);
        }
        content_h_ = y + scroll_y_ + S(16);
    } else if (const DocNode* node = doc_->FindNode(selected_node_id_)) {
        const NodeSpec* spec = catalog_ ? catalog_->Find(node->module_id) : nullptr;
        if (spec) {
            labels_.push_back({ { lx, y, lx + rw, y + S(22) }, rpa::Utf8ToWide(spec->display_name), true, false, false });
            y += S(22);
            labels_.push_back({ { lx, y, lx + rw, y + S(18) },
                rpa::Utf8ToWide(spec->module_id + "  ·  v" + spec->version), false, true, false });
            y += S(20);
            if (!spec->description.empty()) {
                labels_.push_back({ { lx, y, lx + rw, y + S(32) }, rpa::Utf8ToWide(spec->description), false, true, false });
                y += S(34);
            }

            /* Q1：參數區 */
            labels_.push_back({ { lx, y, lx + rw, y + S(20) }, L"節點設定 (Config)", true, false, false });
            y += S(24);
            if (spec->is_builtin) {
                if (spec->config_params.empty()) {
                    labels_.push_back({ { lx, y, lx + rw, y + S(20) }, L"此內建節點無靜態參數", false, true, false });
                    y += S(24);
                } else {
                    rpa::JsonValue cfg_obj;
                    rpa::JsonError jerr;
                    rpa::ParseJson(node->config_json, cfg_obj, jerr);
                    for (const auto& cp : spec->config_params) {
                        std::string cur_val;
                        if (cfg_obj.IsObject()) {
                            if (const auto* fv = cfg_obj.Find(cp.param_id)) cur_val = JsonValToDisplay(*fv);
                        }
                        if (cur_val.empty() && !cp.default_value_json.empty()) {
                            rpa::JsonValue dv;
                            if (rpa::ParseJson(cp.default_value_json, dv, jerr)) cur_val = JsonValToDisplay(dv);
                        }
                        labels_.push_back({ { lx, y, lx + S(88), y + S(22) }, rpa::Utf8ToWide(cp.display_name), false, true, false });

                        bool has_enum = false;
                        if (!cp.constraints_json.empty()) {
                            rpa::JsonValue cj;
                            if (rpa::ParseJson(cp.constraints_json, cj, jerr) && cj.IsObject()) {
                                if (const auto* en = cj.Find("enum"); en && en->IsArray() && !en->AsArray().empty()) {
                                    has_enum = true;
                                    UINT cid = next_id++;
                                    HWND cmb = ::CreateWindowExW(0, L"COMBOBOX", L"",
                                        WS_CHILD | WS_VISIBLE | WS_TABSTOP | CBS_DROPDOWNLIST | (read_only_ ? WS_DISABLED : 0),
                                        lx + S(90), y, rw - S(90), S(140), hwnd_, reinterpret_cast<HMENU>(static_cast<UINT_PTR>(cid)), hinst_, nullptr);
                                    ::SendMessageW(cmb, WM_SETFONT, reinterpret_cast<WPARAM>(font_ui_), TRUE);
                                    int sel_idx = 0;
                                    for (size_t k = 0; k < en->AsArray().size(); ++k) {
                                        std::string opt = JsonValToDisplay(en->AsArray()[k]);
                                        ::SendMessageW(cmb, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(rpa::Utf8ToWide(opt).c_str()));
                                        if (opt == cur_val) sel_idx = static_cast<int>(k);
                                    }
                                    ::SendMessageW(cmb, CB_SETCURSEL, sel_idx, 0);
                                    bindings_.push_back({ cmb, cid, FieldKind::BuiltinParamCombo, cp.param_id, 0, cp.data_type, false, false });
                                }
                            }
                        }
                        if (!has_enum) {
                            add_edit(FieldKind::BuiltinParamEdit, cur_val, lx + S(90), y, rw - S(90), S(22), cp.param_id, 0, cp.data_type);
                        }
                        y += S(26);
                    }
                }
            } else {
                /* 外部功能模塊：Studio 不接管設定，僅唯讀摘要 + 開啟 Module UI DLL */
                rpa::JsonValue cfg_obj;
                rpa::JsonError jerr;
                if (rpa::ParseJson(node->config_json, cfg_obj, jerr) && cfg_obj.IsObject() && !cfg_obj.AsObject().empty()) {
                    for (const auto& kv : cfg_obj.AsObject()) {
                        std::string line = kv.first + ": " + JsonValToDisplay(kv.second);
                        labels_.push_back({ { lx, y, lx + rw, y + S(18) }, rpa::Utf8ToWide(line), false, true, false });
                        y += S(18);
                    }
                } else {
                    labels_.push_back({ { lx, y, lx + rw, y + S(18) }, L"（尚未設定或採用預設組態）", false, true, false });
                    y += S(20);
                }
                if (!spec->ui_dll_path.empty()) {
                    add_btn(FieldKind::OpenModUiBtn, L"⚙ 開啟模塊設定視窗…", lx, y + S(2), rw, S(26),
                            node->node_id, 0, true, false, read_only_);
                    y += S(34);
                } else {
                    labels_.push_back({ { lx, y, lx + rw, y + S(18) }, L"未配置 Module UI DLL（唯讀）", false, true, false });
                    y += S(22);
                }
            }

            /* 輸入預設值區（未連線之可見輸入端口） */
            auto vis_in = doc_->GetVisibleInputPorts(*node, *spec);
            bool any_unconnected = false;
            for (const auto* p : vis_in) {
                if (!doc_->IsInputPortConnected(node->node_id, p->port_id)) {
                    any_unconnected = true;
                    break;
                }
            }
            if (any_unconnected) {
                y += S(6);
                labels_.push_back({ { lx, y, lx + rw, y + S(20) }, L"輸入預設值 (未連線端口)", true, false, false });
                y += S(24);
                for (const auto* p : vis_in) {
                    if (doc_->IsInputPortConnected(node->node_id, p->port_id)) continue;
                    std::string val = doc_->GetInputDefaultDisplayValue(node->node_id, p->port_id);
                    if (val.empty() && !p->default_value_json.empty() && p->default_value_json != "null") {
                        rpa::JsonValue dv;
                        rpa::JsonError jerr;
                        if (rpa::ParseJson(p->default_value_json, dv, jerr)) val = JsonValToDisplay(dv);
                    }
                    labels_.push_back({ { lx, y, lx + S(88), y + S(22) }, rpa::Utf8ToWide(p->display_name), false, true, false });
                    if (p->data_type == RPA_TYPE_BOOL) {
                        bool is_true = (val == "true" || val == "1");
                        add_btn(FieldKind::InputDefaultBool, is_true ? L"true (點擊切換)" : L"false (點擊切換)",
                                lx + S(90), y, rw - S(90), S(22), p->port_id, 0, is_true, false, read_only_);
                    } else {
                        HWND ed = add_edit(FieldKind::InputDefaultEdit, val, lx + S(90), y, rw - S(90), S(22), p->port_id, 0, p->data_type, false, true);
                        if (ed && val.empty()) {
                            ::SendMessageW(ed, 0x1501 /* EM_SETCUEBANNER */, TRUE,
                                           reinterpret_cast<LPARAM>(L"跟隨節點設定 (留空)"));
                        }
                    }
                    y += S(26);
                }
            }

            /* 非必須端口顯示開關 */
            bool has_opt = false;
            for (const auto& p : spec->inputs)  if (!p.is_required)     { has_opt = true; break; }
            for (const auto& p : spec->outputs) if (!p.default_visible) { has_opt = true; break; }
            if (has_opt) {
                y += S(6);
                labels_.push_back({ { lx, y, lx + rw, y + S(20) }, L"選填端口顯示", true, false, false });
                y += S(24);
                for (const auto& p : spec->inputs) {
                    if (p.is_required) continue;
                    bool vis = node->visible_optional_inputs.count(p.port_id) > 0;
                    std::wstring txt = rpa::Utf8ToWide((vis ? "☑ 輸入: " : "☐ 輸入: ") + p.display_name);
                    add_btn(FieldKind::OptionalInToggle, txt, lx, y, rw, S(22), p.port_id, 0, false, false, read_only_);
                    y += S(25);
                }
                for (const auto& p : spec->outputs) {
                    if (p.default_visible) continue;
                    bool vis = node->visible_optional_outputs.count(p.port_id) > 0;
                    std::wstring txt = rpa::Utf8ToWide((vis ? "☑ 輸出: " : "☐ 輸出: ") + p.display_name);
                    add_btn(FieldKind::OptionalOutToggle, txt, lx, y, rw, S(22), p.port_id, 0, false, false, read_only_);
                    y += S(25);
                }
            }

            /* 上次執行狀態 */
            if (auto it = telemetry_.find(node->node_id); it != telemetry_.end()) {
                y += S(8);
                labels_.push_back({ { lx, y, lx + rw, y + S(20) }, L"上次執行結果", true, false, false });
                y += S(22);
                const char* st_str = "閒置";
                if (it->second.state == 1) st_str = "執行中…";
                else if (it->second.state == 2) st_str = "成功";
                else if (it->second.state == 3) st_str = "失敗";
                std::string info = std::string("狀態: ") + st_str;
                if (it->second.duration_ms >= 0) info += "  (" + std::to_string(it->second.duration_ms) + " ms)";
                labels_.push_back({ { lx, y, lx + rw, y + S(20) }, rpa::Utf8ToWide(info), false, false, it->second.state == 3 });
                y += S(20);
                if (!it->second.error_msg.empty()) {
                    labels_.push_back({ { lx, y, lx + rw, y + S(36) }, rpa::Utf8ToWide(it->second.error_msg), false, false, true });
                    y += S(38);
                }
            }
        }
        content_h_ = y + scroll_y_ + S(16);
    } else {
        labels_.push_back({ { lx, y + S(8), lx + rw, y + S(50) },
            L"選取畫布上的節點或備註框以檢視屬性；或切換至「工作流變數」編輯全域變數。", false, true, false });
        content_h_ = S(100);
    }

    rebuilding_ = false;
    ::InvalidateRect(hwnd_, nullptr, TRUE);
}

void PropertyInspector::Paint(HDC hdc) {
    RECT rc{};
    ::GetClientRect(hwnd_, &rc);
    ::FillRect(hdc, &rc, br_panel_);

    /* 左側邊框線 */
    HPEN pen = ::CreatePen(PS_SOLID, 1, rpa::theme::kBorderSubtle.ToColorRef());
    HGDIOBJ old_pen = ::SelectObject(hdc, pen);
    ::MoveToEx(hdc, 0, 0, nullptr);
    ::LineTo(hdc, 0, rc.bottom);
    ::SelectObject(hdc, old_pen);
    ::DeleteObject(pen);

    ::SetBkMode(hdc, TRANSPARENT);
    int top_clip = rpa::theme::ScaleDip(30, dpi_);
    ::IntersectClipRect(hdc, 0, top_clip, rc.right, rc.bottom);

    for (const auto& lbl : labels_) {
        HFONT f = lbl.is_section ? font_bold_ : font_ui_;
        HGDIOBJ old_f = ::SelectObject(hdc, f);
        COLORREF c = rpa::theme::kTextPrimary.ToColorRef();
        if (lbl.is_error) c = rpa::theme::kStateError.ToColorRef();
        else if (lbl.is_muted) c = rpa::theme::kTextSecondary.ToColorRef();
        ::SetTextColor(hdc, c);
        RECT tr = lbl.rect;
        ::DrawTextW(hdc, lbl.text.c_str(), -1, &tr, DT_LEFT | DT_WORDBREAK | DT_NOPREFIX);
        ::SelectObject(hdc, old_f);
    }
}

void PropertyInspector::ApplyScroll(int delta_px) {
    RECT rc{};
    ::GetClientRect(hwnd_, &rc);
    int view_h = static_cast<int>(rc.bottom - rc.top);
    int max_scroll = std::max(0, content_h_ - view_h);
    int next = std::clamp(scroll_y_ + delta_px, 0, max_scroll);
    if (next != scroll_y_) {
        scroll_y_ = next;
        RebuildControls();
    }
}

LRESULT CALLBACK PropertyInspector::WndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    auto* self = reinterpret_cast<PropertyInspector*>(::GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    if (msg == WM_CREATE) {
        auto* cs = reinterpret_cast<CREATESTRUCTW*>(lParam);
        self = static_cast<PropertyInspector*>(cs->lpCreateParams);
        ::SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
    }
    return self ? self->HandleMessage(msg, wParam, lParam) : ::DefWindowProcW(hwnd, msg, wParam, lParam);
}

LRESULT PropertyInspector::HandleMessage(UINT msg, WPARAM wParam, LPARAM lParam) {
    switch (msg) {
        case WM_PAINT: {
            PAINTSTRUCT ps{};
            HDC hdc = ::BeginPaint(hwnd_, &ps);
            Paint(hdc);
            ::EndPaint(hwnd_, &ps);
            return 0;
        }
        case WM_ERASEBKGND:
            return 1;
        case WM_CTLCOLOREDIT:
        case WM_CTLCOLORLISTBOX: {
            HDC hdc = reinterpret_cast<HDC>(wParam);
            ::SetTextColor(hdc, rpa::theme::kTextPrimary.ToColorRef());
            ::SetBkColor(hdc, rpa::theme::kBgInput.ToColorRef());
            return reinterpret_cast<LRESULT>(br_input_);
        }
        case WM_CTLCOLORSTATIC: {
            HDC hdc = reinterpret_cast<HDC>(wParam);
            ::SetTextColor(hdc, rpa::theme::kTextPrimary.ToColorRef());
            ::SetBkColor(hdc, rpa::theme::kBgPanel.ToColorRef());
            return reinterpret_cast<LRESULT>(br_panel_);
        }
        case WM_DRAWITEM: {
            auto* dis = reinterpret_cast<const DRAWITEMSTRUCT*>(lParam);
            if (!dis || dis->CtlType != ODT_BUTTON) break;
            for (const auto& b : bindings_) {
                if (b.id == dis->CtlID) {
                    bool disabled = (dis->itemState & ODS_DISABLED) != 0;
                    bool pressed  = (dis->itemState & ODS_SELECTED) != 0;
                    COLORREF bg = rpa::theme::kSurfaceNode.ToColorRef();
                    COLORREF fg = rpa::theme::kTextPrimary.ToColorRef();
                    if (b.is_primary) {
                        bg = pressed ? rpa::theme::kAccentPressed.ToColorRef() : rpa::theme::kAccent.ToColorRef();
                        fg = RGB(255, 255, 255);
                    } else if (b.is_danger) {
                        bg = rpa::theme::kStateError.ToColorRef();
                        fg = RGB(255, 255, 255);
                    } else if (pressed) {
                        bg = rpa::theme::kSurfaceActive.ToColorRef();
                    }
                    if (disabled) {
                        bg = rpa::theme::kBgInput.ToColorRef();
                        fg = rpa::theme::kTextDisabled.ToColorRef();
                    }
                    HBRUSH hbr = ::CreateSolidBrush(bg);
                    ::FillRect(dis->hDC, &dis->rcItem, hbr);
                    ::DeleteObject(hbr);

                    HPEN pen = ::CreatePen(PS_SOLID, 1, rpa::theme::kBorderDefault.ToColorRef());
                    HGDIOBJ op = ::SelectObject(dis->hDC, pen);
                    ::SelectObject(dis->hDC, ::GetStockObject(NULL_BRUSH));
                    ::Rectangle(dis->hDC, dis->rcItem.left, dis->rcItem.top, dis->rcItem.right, dis->rcItem.bottom);
                    ::SelectObject(dis->hDC, op);
                    ::DeleteObject(pen);

                    wchar_t txt[128]{};
                    ::GetWindowTextW(dis->hwndItem, txt, 128);
                    ::SetBkMode(dis->hDC, TRANSPARENT);
                    ::SetTextColor(dis->hDC, fg);
                    HGDIOBJ of = ::SelectObject(dis->hDC, font_ui_);
                    RECT tr = dis->rcItem;
                    ::DrawTextW(dis->hDC, txt, -1, &tr, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
                    ::SelectObject(dis->hDC, of);
                    return TRUE;
                }
            }
            break;
        }
        case WM_MOUSEWHEEL: {
            short delta = GET_WHEEL_DELTA_WPARAM(wParam);
            ApplyScroll(delta > 0 ? -rpa::theme::ScaleDip(30, dpi_) : rpa::theme::ScaleDip(30, dpi_));
            return 0;
        }
        case WM_COMMAND: {
            if (rebuilding_ || !doc_) break;
            UINT id = LOWORD(wParam);
            WORD code = HIWORD(wParam);
            for (const auto& b : bindings_) {
                if (b.id != id) continue;
                switch (b.kind) {
                    case FieldKind::TabNode:
                        SwitchTab(false);
                        return 0;
                    case FieldKind::TabVars:
                        SwitchTab(true);
                        return 0;
                    case FieldKind::OpenModUiBtn:
                        if (on_open_mod_ui_) on_open_mod_ui_(b.key);
                        return 0;
                    case FieldKind::OptionalInToggle:
                        if (on_before_mutate_) on_before_mutate_();
                        doc_->ToggleOptionalInput(selected_node_id_, b.key);
                        RebuildControls();
                        if (on_changed_) on_changed_();
                        return 0;
                    case FieldKind::OptionalOutToggle:
                        if (on_before_mutate_) on_before_mutate_();
                        doc_->ToggleOptionalOutput(selected_node_id_, b.key);
                        RebuildControls();
                        if (on_changed_) on_changed_();
                        return 0;
                    case FieldKind::InputDefaultBool: {
                        DocNode* n = doc_->FindNode(selected_node_id_);
                        const NodeSpec* sp = n && catalog_ ? catalog_->Find(n->module_id) : nullptr;
                        if (n && sp) {
                            for (const auto& p : sp->inputs) {
                                if (p.port_id == b.key) {
                                    if (on_before_mutate_) on_before_mutate_();
                                    std::string cur = doc_->GetInputDefaultDisplayValue(n->node_id, p.port_id);
                                    bool next = !(cur == "true" || cur == "1");
                                    doc_->SetInputDefaultValue(n->node_id, p, next ? "true" : "false");
                                    RebuildControls();
                                    if (on_changed_) on_changed_();
                                    break;
                                }
                            }
                        }
                        return 0;
                    }
                    case FieldKind::InputDefaultEdit:
                        if (code == EN_KILLFOCUS) {
                            DocNode* n = doc_->FindNode(selected_node_id_);
                            const NodeSpec* sp = n && catalog_ ? catalog_->Find(n->module_id) : nullptr;
                            if (n && sp) {
                                for (const auto& p : sp->inputs) {
                                    if (p.port_id == b.key) {
                                        std::string val = GetCtrlUtf8(b.ctrl);
                                        std::string cur = doc_->GetInputDefaultDisplayValue(n->node_id, p.port_id);
                                        if (val == cur) break;
                                        if (on_before_mutate_) on_before_mutate_();
                                        if (val.empty()) {
                                            doc_->ClearInputDefaultValue(n->node_id, p.port_id);
                                        } else {
                                            doc_->SetInputDefaultValue(n->node_id, p, val);
                                        }
                                        if (on_changed_) on_changed_();
                                        break;
                                    }
                                }
                            }
                        }
                        return 0;
                    case FieldKind::BuiltinParamEdit:
                        if (code == EN_KILLFOCUS) {
                            DocNode* n = doc_->FindNode(selected_node_id_);
                            const NodeSpec* sp = n && catalog_ ? catalog_->Find(n->module_id) : nullptr;
                            if (n && sp && sp->is_builtin) {
                                if (on_before_mutate_) on_before_mutate_();
                                rpa::JsonValue cfg = rpa::JsonValue::MakeObject();
                                rpa::JsonError jerr;
                                rpa::ParseJson(n->config_json, cfg, jerr);
                                if (!cfg.IsObject()) cfg = rpa::JsonValue::MakeObject();
                                std::string val = GetCtrlUtf8(b.ctrl);
                                if (b.data_type == RPA_TYPE_INT64) {
                                    cfg.Set(b.key, static_cast<int64_t>(std::strtoll(val.c_str(), nullptr, 10)));
                                } else if (b.data_type == RPA_TYPE_FLOAT64) {
                                    cfg.Set(b.key, std::strtod(val.c_str(), nullptr));
                                } else if (b.data_type == RPA_TYPE_BOOL) {
                                    cfg.Set(b.key, val == "true" || val == "1");
                                } else {
                                    cfg.Set(b.key, val);
                                }
                                n->config_json = rpa::SerializeJson(cfg, false);
                                if (on_changed_) on_changed_();
                            }
                        }
                        return 0;
                    case FieldKind::BuiltinParamCombo:
                        if (code == CBN_SELCHANGE) {
                            DocNode* n = doc_->FindNode(selected_node_id_);
                            const NodeSpec* sp = n && catalog_ ? catalog_->Find(n->module_id) : nullptr;
                            if (n && sp && sp->is_builtin) {
                                LRESULT sel = ::SendMessageW(b.ctrl, CB_GETCURSEL, 0, 0);
                                if (sel >= 0) {
                                    int len = static_cast<int>(::SendMessageW(b.ctrl, CB_GETLBTEXTLEN, sel, 0));
                                    std::wstring wb(static_cast<size_t>(len + 1), L'\0');
                                    ::SendMessageW(b.ctrl, CB_GETLBTEXT, sel, reinterpret_cast<LPARAM>(wb.data()));
                                    wb.resize(static_cast<size_t>(len));
                                    if (on_before_mutate_) on_before_mutate_();
                                    rpa::JsonValue cfg = rpa::JsonValue::MakeObject();
                                    rpa::JsonError jerr;
                                    rpa::ParseJson(n->config_json, cfg, jerr);
                                    if (!cfg.IsObject()) cfg = rpa::JsonValue::MakeObject();
                                    cfg.Set(b.key, rpa::WideToUtf8(wb));
                                    n->config_json = rpa::SerializeJson(cfg, false);
                                    if (on_changed_) on_changed_();
                                }
                            }
                        }
                        return 0;
                    case FieldKind::NoteTitleEdit:
                        if (code == EN_CHANGE) {
                            if (DocNote* nt = doc_->FindNote(b.key)) {
                                nt->title = GetCtrlUtf8(b.ctrl);
                                if (on_changed_) on_changed_();
                            }
                        }
                        return 0;
                    case FieldKind::NoteTextEdit:
                        if (code == EN_CHANGE) {
                            if (DocNote* nt = doc_->FindNote(b.key)) {
                                nt->text = GetCtrlUtf8(b.ctrl);
                                if (on_changed_) on_changed_();
                            }
                        }
                        return 0;
                    case FieldKind::NoteColorCycle:
                        if (DocNote* nt = doc_->FindNote(b.key)) {
                            if (on_before_mutate_) on_before_mutate_();
                            nt->color_index = (nt->color_index + 1) % 5;
                            if (on_changed_) on_changed_();
                        }
                        return 0;
                    case FieldKind::VarAddBtn: {
                        if (on_before_mutate_) on_before_mutate_();
                        DocVariable dv;
                        dv.name = "var_" + std::to_string(doc_->variables.size() + 1);
                        dv.type_name = "Int64";
                        dv.default_json = "0";
                        doc_->variables.push_back(std::move(dv));
                        RebuildControls();
                        if (on_changed_) on_changed_();
                        return 0;
                    }
                    case FieldKind::VarDeleteBtn:
                        if (b.index < doc_->variables.size()) {
                            if (on_before_mutate_) on_before_mutate_();
                            doc_->variables.erase(doc_->variables.begin() + static_cast<ptrdiff_t>(b.index));
                            RebuildControls();
                            if (on_changed_) on_changed_();
                        }
                        return 0;
                    case FieldKind::VarNameEdit:
                        if (code == EN_KILLFOCUS && b.index < doc_->variables.size()) {
                            if (on_before_mutate_) on_before_mutate_();
                            doc_->variables[b.index].name = GetCtrlUtf8(b.ctrl);
                            if (on_changed_) on_changed_();
                        }
                        return 0;
                    case FieldKind::VarTypeCombo:
                        if (code == CBN_SELCHANGE && b.index < doc_->variables.size()) {
                            LRESULT sel = ::SendMessageW(b.ctrl, CB_GETCURSEL, 0, 0);
                            const char* types[] = { "Int64", "Float64", "Bool", "String" };
                            if (sel >= 0 && sel < 4) {
                                if (on_before_mutate_) on_before_mutate_();
                                doc_->variables[b.index].type_name = types[sel];
                                if (sel == 2) doc_->variables[b.index].default_json = "false";
                                else if (sel == 3) doc_->variables[b.index].default_json = "\"\"";
                                else doc_->variables[b.index].default_json = "0";
                                RebuildControls();
                                if (on_changed_) on_changed_();
                            }
                        }
                        return 0;
                    case FieldKind::VarDefaultEdit:
                        if (code == EN_KILLFOCUS && b.index < doc_->variables.size()) {
                            if (on_before_mutate_) on_before_mutate_();
                            doc_->variables[b.index].default_json = GetCtrlUtf8(b.ctrl);
                            if (on_changed_) on_changed_();
                        }
                        return 0;
                    default:
                        break;
                }
            }
            break;
        }
    }
    return ::DefWindowProcW(hwnd_, msg, wParam, lParam);
}

} /* namespace rpa::studio */
