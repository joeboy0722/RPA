#include "studio_document.h"
#include "rpa_json.h"

#include <algorithm>
#include <cstdlib>
#include <unordered_map>

namespace rpa::studio {
namespace {

const char* DataTypeToWorkflowTypeName(uint32_t dt) {
    switch (dt) {
        case RPA_TYPE_BOOL:          return "Bool";
        case RPA_TYPE_INT64:         return "Int64";
        case RPA_TYPE_FLOAT64:       return "Float64";
        case RPA_TYPE_STRING:        return "String";
        case RPA_TYPE_BYTES:         return "Bytes";
        case RPA_TYPE_POINT:         return "Point";
        case RPA_TYPE_RECT:          return "Rect";
        case RPA_TYPE_IMAGE:         return "Image";
        case RPA_TYPE_WINDOW_HANDLE: return "WindowHandle";
        case RPA_TYPE_LIST:          return "List";
        case RPA_TYPE_MAP:           return "Map";
        case RPA_TYPE_CUSTOM:        return "Custom";
        default:                     return "Any";
    }
}

} /* namespace */

bool StudioDocument::ArePortsTypeCompatible(const PortSpec& out_p, const PortSpec& in_p) {
    if (out_p.data_type == RPA_TYPE_ANY || in_p.data_type == RPA_TYPE_ANY) {
        return true;
    }
    if (out_p.data_type != in_p.data_type) {
        /* 嚴格禁止跨型態隱式轉型（包含 Int64 -> Float64） */
        return false;
    }
    if (out_p.data_type == RPA_TYPE_CUSTOM) {
        if (out_p.custom_type_name.empty() || out_p.custom_type_name != in_p.custom_type_name) {
            return false;
        }
        if (RPA_VERSION_MAJOR(out_p.custom_type_version) != RPA_VERSION_MAJOR(in_p.custom_type_version)) {
            return false;
        }
        if (RPA_VERSION_MINOR(out_p.custom_type_version) < RPA_VERSION_MINOR(in_p.custom_type_version)) {
            return false;
        }
    }
    return true;
}

void StudioDocument::Clear() {
    workflow_name = "未命名工作流";
    variables.clear();
    nodes.clear();
    flow_edges.clear();
    data_edges.clear();
    notes.clear();
    pan_x = 0.0f;
    pan_y = 0.0f;
    zoom  = 1.0f;
    next_node_seq_ = 1;
    next_note_seq_ = 1;
}

std::string StudioDocument::AddNode(const NodeSpec& spec, float x, float y) {
    DocNode node;
    while (true) {
        std::string cand = "n_" + std::to_string(next_node_seq_++);
        if (!FindNode(cand)) {
            node.node_id = std::move(cand);
            break;
        }
    }
    node.module_id      = spec.module_id;
    node.module_version = spec.version;
    node.x              = x;
    node.y              = y;
    nodes.push_back(node);
    return node.node_id;
}

bool StudioDocument::RemoveNode(const std::string& node_id) {
    auto it = std::find_if(nodes.begin(), nodes.end(), [&](const DocNode& n) {
        return n.node_id == node_id;
    });
    if (it == nodes.end()) return false;
    nodes.erase(it);
    DisconnectNode(node_id);
    return true;
}

DocNode* StudioDocument::FindNode(const std::string& node_id) {
    for (auto& n : nodes) {
        if (n.node_id == node_id) return &n;
    }
    return nullptr;
}

const DocNode* StudioDocument::FindNode(const std::string& node_id) const {
    for (const auto& n : nodes) {
        if (n.node_id == node_id) return &n;
    }
    return nullptr;
}

std::string StudioDocument::AddNote(const std::string& title, float x, float y, float w, float h, int color_index) {
    DocNote note;
    while (true) {
        std::string cand = "note_" + std::to_string(next_note_seq_++);
        if (!FindNote(cand)) {
            note.note_id = std::move(cand);
            break;
        }
    }
    note.title       = title.empty() ? "備註" : title;
    note.x           = x;
    note.y           = y;
    note.width       = w;
    note.height      = h;
    note.color_index = color_index;
    notes.push_back(note);
    return note.note_id;
}

bool StudioDocument::RemoveNote(const std::string& note_id) {
    auto it = std::find_if(notes.begin(), notes.end(), [&](const DocNote& n) {
        return n.note_id == note_id;
    });
    if (it == notes.end()) return false;
    notes.erase(it);
    return true;
}

DocNote* StudioDocument::FindNote(const std::string& note_id) {
    for (auto& n : notes) {
        if (n.note_id == note_id) return &n;
    }
    return nullptr;
}

const DocNote* StudioDocument::FindNote(const std::string& note_id) const {
    for (const auto& n : notes) {
        if (n.note_id == note_id) return &n;
    }
    return nullptr;
}

std::vector<const PortSpec*> StudioDocument::GetVisibleInputPorts(const DocNode& node, const NodeSpec& spec) const {
    std::vector<const PortSpec*> out;
    for (const auto& p : spec.inputs) {
        if (p.is_required || node.visible_optional_inputs.count(p.port_id) > 0) {
            out.push_back(&p);
        }
    }
    return out;
}

std::vector<const PortSpec*> StudioDocument::GetVisibleOutputPorts(const DocNode& node, const NodeSpec& spec) const {
    std::vector<const PortSpec*> out;
    for (const auto& p : spec.outputs) {
        if (p.default_visible || node.visible_optional_outputs.count(p.port_id) > 0) {
            out.push_back(&p);
        }
    }
    return out;
}

bool StudioDocument::IsInputPortConnected(const std::string& node_id, const std::string& port_id) const {
    for (const auto& e : data_edges) {
        if (e.to_node == node_id && e.to_port == port_id) return true;
    }
    return false;
}

bool StudioDocument::IsOutputPortConnected(const std::string& node_id, const std::string& port_id) const {
    for (const auto& e : data_edges) {
        if (e.from_node == node_id && e.from_port == port_id) return true;
    }
    return false;
}

bool StudioDocument::IsExecPortConnected(const std::string& node_id, const std::string& exec_port_id, bool is_output) const {
    for (const auto& e : flow_edges) {
        if (is_output) {
            if (e.from_node == node_id && e.from_exec_port == exec_port_id) return true;
        } else {
            if (e.to_node == node_id && e.to_exec_port == exec_port_id) return true;
        }
    }
    return false;
}

bool StudioDocument::ToggleOptionalInput(const std::string& node_id, const std::string& port_id, std::string* out_err) {
    DocNode* node = FindNode(node_id);
    if (!node) return false;
    if (node->visible_optional_inputs.count(port_id)) {
        if (IsInputPortConnected(node_id, port_id)) {
            if (out_err) *out_err = "該輸入端口已有資料連線，請先斷開連線後再隱藏";
            return false;
        }
        node->visible_optional_inputs.erase(port_id);
    } else {
        node->visible_optional_inputs.insert(port_id);
    }
    return true;
}

bool StudioDocument::ToggleOptionalOutput(const std::string& node_id, const std::string& port_id, std::string* out_err) {
    DocNode* node = FindNode(node_id);
    if (!node) return false;
    if (node->visible_optional_outputs.count(port_id)) {
        if (IsOutputPortConnected(node_id, port_id)) {
            if (out_err) *out_err = "該輸出端口已有資料連線，請先斷開連線後再隱藏";
            return false;
        }
        node->visible_optional_outputs.erase(port_id);
    } else {
        node->visible_optional_outputs.insert(port_id);
    }
    return true;
}

bool StudioDocument::TryAddFlowEdge(
    const NodeCatalog& catalog,
    const std::string& from_node, const std::string& from_exec_port,
    const std::string& to_node,   const std::string& to_exec_port,
    std::string* out_err
) {
    if (from_node == to_node) {
        if (out_err) *out_err = "不允許節點控制流直接連回自身";
        return false;
    }
    const DocNode* fn = FindNode(from_node);
    const DocNode* tn = FindNode(to_node);
    if (!fn || !tn) return false;

    const NodeSpec* fspec = catalog.Find(fn->module_id);
    const NodeSpec* tspec = catalog.Find(tn->module_id);
    if (!fspec || !tspec) return false;

    bool found_out = (from_exec_port == "on_error");
    for (const auto& ep : fspec->exec_out) {
        if (ep.exec_port_id == from_exec_port) { found_out = true; break; }
    }
    bool found_in = false;
    for (const auto& ep : tspec->exec_in) {
        if (ep.exec_port_id == to_exec_port) { found_in = true; break; }
    }
    if (!found_out || !found_in) {
        if (out_err) *out_err = "無效的控制流端口";
        return false;
    }

    for (const auto& e : flow_edges) {
        if (e.from_node == from_node && e.from_exec_port == from_exec_port &&
            e.to_node == to_node && e.to_exec_port == to_exec_port) {
            return true;
        }
    }
    /* 單一 exec_out 同一時間只能連向一個目標，覆寫舊連線 */
    flow_edges.erase(std::remove_if(flow_edges.begin(), flow_edges.end(), [&](const DocFlowEdge& e) {
        return e.from_node == from_node && e.from_exec_port == from_exec_port;
    }), flow_edges.end());

    flow_edges.push_back({ from_node, from_exec_port, to_node, to_exec_port });
    return true;
}

bool StudioDocument::HasDataCycleIfAdded(const DocDataEdge& candidate) const {
    std::unordered_map<std::string, size_t> id_to_idx;
    for (size_t i = 0; i < nodes.size(); ++i) {
        id_to_idx[nodes[i].node_id] = i;
    }
    std::vector<std::vector<size_t>> deps(nodes.size());
    for (const auto& e : data_edges) {
        auto it_to = id_to_idx.find(e.to_node);
        auto it_fr = id_to_idx.find(e.from_node);
        if (it_to != id_to_idx.end() && it_fr != id_to_idx.end()) {
            deps[it_to->second].push_back(it_fr->second);
        }
    }
    deps[id_to_idx[candidate.to_node]].push_back(id_to_idx[candidate.from_node]);

    std::vector<uint8_t> color(nodes.size(), 0);
    auto dfs = [&](auto& self, size_t u) -> bool {
        color[u] = 1;
        for (size_t v : deps[u]) {
            if (color[v] == 1) return true;
            if (color[v] == 0 && self(self, v)) return true;
        }
        color[u] = 2;
        return false;
    };
    for (size_t i = 0; i < nodes.size(); ++i) {
        if (color[i] == 0 && dfs(dfs, i)) return true;
    }
    return false;
}

bool StudioDocument::TryAddDataEdge(
    const NodeCatalog& catalog,
    const std::string& from_node, const std::string& from_port,
    const std::string& to_node,   const std::string& to_port,
    std::string* out_err
) {
    if (from_node == to_node) {
        if (out_err) *out_err = "不允許資料流直接連回自身";
        return false;
    }
    const DocNode* fn = FindNode(from_node);
    const DocNode* tn = FindNode(to_node);
    if (!fn || !tn) return false;

    const NodeSpec* fspec = catalog.Find(fn->module_id);
    const NodeSpec* tspec = catalog.Find(tn->module_id);
    if (!fspec || !tspec) return false;

    const PortSpec* out_p = nullptr;
    for (const auto& p : fspec->outputs) {
        if (p.port_id == from_port) { out_p = &p; break; }
    }
    const PortSpec* in_p = nullptr;
    for (const auto& p : tspec->inputs) {
        if (p.port_id == to_port) { in_p = &p; break; }
    }
    if (!out_p || !in_p) {
        if (out_err) *out_err = "找不到指定的資料端口";
        return false;
    }
    if (!ArePortsTypeCompatible(*out_p, *in_p)) {
        if (out_err) *out_err = "資料型態不相容（禁止隱式轉型）";
        return false;
    }

    DocDataEdge cand{ from_node, from_port, to_node, to_port };
    if (HasDataCycleIfAdded(cand)) {
        if (out_err) *out_err = "偵測到資料流循環依賴，禁止連線";
        return false;
    }

    /* 單一輸入資料端口僅保留最新一條來源連線 */
    data_edges.erase(std::remove_if(data_edges.begin(), data_edges.end(), [&](const DocDataEdge& e) {
        return e.to_node == to_node && e.to_port == to_port;
    }), data_edges.end());

    data_edges.push_back(std::move(cand));
    return true;
}

bool StudioDocument::RemoveFlowEdge(
    const std::string& from_node, const std::string& from_exec_port,
    const std::string& to_node,   const std::string& to_exec_port
) {
    size_t before = flow_edges.size();
    flow_edges.erase(std::remove_if(flow_edges.begin(), flow_edges.end(), [&](const DocFlowEdge& e) {
        return e.from_node == from_node && e.from_exec_port == from_exec_port &&
               e.to_node == to_node && e.to_exec_port == to_exec_port;
    }), flow_edges.end());
    return flow_edges.size() != before;
}

bool StudioDocument::RemoveDataEdge(
    const std::string& from_node, const std::string& from_port,
    const std::string& to_node,   const std::string& to_port
) {
    size_t before = data_edges.size();
    data_edges.erase(std::remove_if(data_edges.begin(), data_edges.end(), [&](const DocDataEdge& e) {
        return e.from_node == from_node && e.from_port == from_port &&
               e.to_node == to_node && e.to_port == to_port;
    }), data_edges.end());
    return data_edges.size() != before;
}

size_t StudioDocument::DisconnectPort(const std::string& node_id, const std::string& port_id, bool is_exec, bool is_output) {
    size_t removed = 0;
    if (is_exec) {
        size_t before = flow_edges.size();
        flow_edges.erase(std::remove_if(flow_edges.begin(), flow_edges.end(), [&](const DocFlowEdge& e) {
            return is_output
                ? (e.from_node == node_id && e.from_exec_port == port_id)
                : (e.to_node == node_id && e.to_exec_port == port_id);
        }), flow_edges.end());
        removed = before - flow_edges.size();
    } else {
        size_t before = data_edges.size();
        data_edges.erase(std::remove_if(data_edges.begin(), data_edges.end(), [&](const DocDataEdge& e) {
            return is_output
                ? (e.from_node == node_id && e.from_port == port_id)
                : (e.to_node == node_id && e.to_port == port_id);
        }), data_edges.end());
        removed = before - data_edges.size();
    }
    return removed;
}

size_t StudioDocument::DisconnectNode(const std::string& node_id) {
    size_t before = flow_edges.size() + data_edges.size();
    flow_edges.erase(std::remove_if(flow_edges.begin(), flow_edges.end(), [&](const DocFlowEdge& e) {
        return e.from_node == node_id || e.to_node == node_id;
    }), flow_edges.end());
    data_edges.erase(std::remove_if(data_edges.begin(), data_edges.end(), [&](const DocDataEdge& e) {
        return e.from_node == node_id || e.to_node == node_id;
    }), data_edges.end());
    return before - (flow_edges.size() + data_edges.size());
}

std::string StudioDocument::GetInputDefaultDisplayValue(const std::string& node_id, const std::string& port_id) const {
    const DocNode* n = FindNode(node_id);
    if (!n || n->input_defaults_json.empty()) return {};
    rpa::JsonValue defs;
    rpa::JsonError jerr;
    if (!rpa::ParseJson(n->input_defaults_json, defs, jerr) || !defs.IsObject()) return {};
    const auto* entry = defs.Find(port_id);
    if (!entry || !entry->IsObject()) return {};
    const auto* val = entry->Find("value");
    if (!val) return {};
    if (val->IsString()) return val->AsString();
    if (val->IsBool()) return val->AsBool() ? "true" : "false";
    if (val->IsInt64()) return std::to_string(val->AsInt64());
    if (val->IsDouble()) return rpa::SerializeJson(*val, false);
    return rpa::SerializeJson(*val, false);
}

bool StudioDocument::SetInputDefaultValue(const std::string& node_id, const PortSpec& port, const std::string& raw_value_utf8) {
    DocNode* n = FindNode(node_id);
    if (!n) return false;
    rpa::JsonValue defs = rpa::JsonValue::MakeObject();
    if (!n->input_defaults_json.empty()) {
        rpa::JsonError jerr;
        rpa::JsonValue parsed;
        if (rpa::ParseJson(n->input_defaults_json, parsed, jerr) && parsed.IsObject()) {
            defs = std::move(parsed);
        }
    }

    rpa::JsonValue val;
    switch (port.data_type) {
        case RPA_TYPE_BOOL:
            val = rpa::JsonValue(raw_value_utf8 == "true" || raw_value_utf8 == "1");
            break;
        case RPA_TYPE_INT64:
        case RPA_TYPE_WINDOW_HANDLE:
            val = rpa::JsonValue(static_cast<int64_t>(std::strtoll(raw_value_utf8.c_str(), nullptr, 10)));
            break;
        case RPA_TYPE_FLOAT64:
            val = rpa::JsonValue(std::strtod(raw_value_utf8.c_str(), nullptr));
            break;
        case RPA_TYPE_POINT:
        case RPA_TYPE_RECT:
        case RPA_TYPE_LIST:
        case RPA_TYPE_MAP: {
            rpa::JsonValue p;
            rpa::JsonError jerr;
            if (rpa::ParseJson(raw_value_utf8, p, jerr)) {
                val = std::move(p);
            } else {
                return false;
            }
            break;
        }
        default:
            val = rpa::JsonValue(raw_value_utf8);
            break;
    }

    rpa::JsonValue entry = rpa::JsonValue::MakeObject();
    entry.Set("type", DataTypeToWorkflowTypeName(port.data_type));
    entry.Set("value", std::move(val));
    defs.Set(port.port_id, std::move(entry));
    n->input_defaults_json = rpa::SerializeJson(defs, false);
    return true;
}

void StudioDocument::ClearInputDefaultValue(const std::string& node_id, const std::string& port_id) {
    DocNode* n = FindNode(node_id);
    if (!n || n->input_defaults_json.empty()) return;
    rpa::JsonValue defs;
    rpa::JsonError jerr;
    if (!rpa::ParseJson(n->input_defaults_json, defs, jerr) || !defs.IsObject()) return;
    auto& obj = defs.AsObject();
    obj.erase(std::remove_if(obj.begin(), obj.end(), [&](const auto& kv) {
        return kv.first == port_id;
    }), obj.end());
    n->input_defaults_json = rpa::SerializeJson(defs, false);
}

std::string StudioDocument::SerializeSelectionFragment(
    const std::set<std::string>& node_ids,
    const std::set<std::string>& note_ids
) const {
    rpa::JsonValue root = rpa::JsonValue::MakeObject();
    root.Set("rpa_fragment", true);

    rpa::JsonValue jnodes = rpa::JsonValue::MakeArray();
    for (const auto& n : nodes) {
        if (!node_ids.count(n.node_id)) continue;
        rpa::JsonValue item = rpa::JsonValue::MakeObject();
        item.Set("node_id", n.node_id);
        item.Set("module_id", n.module_id);
        item.Set("module_version", n.module_version);
        item.Set("config_json", n.config_json);
        item.Set("input_defaults_json", n.input_defaults_json);
        item.Set("x", static_cast<double>(n.x));
        item.Set("y", static_cast<double>(n.y));
        rpa::JsonValue vin = rpa::JsonValue::MakeArray();
        for (const auto& p : n.visible_optional_inputs) vin.PushBack(p);
        item.Set("visible_optional_inputs", std::move(vin));
        rpa::JsonValue vout = rpa::JsonValue::MakeArray();
        for (const auto& p : n.visible_optional_outputs) vout.PushBack(p);
        item.Set("visible_optional_outputs", std::move(vout));
        jnodes.PushBack(std::move(item));
    }
    root.Set("nodes", std::move(jnodes));

    rpa::JsonValue fedges = rpa::JsonValue::MakeArray();
    for (const auto& e : flow_edges) {
        if (node_ids.count(e.from_node) && node_ids.count(e.to_node)) {
            rpa::JsonValue item = rpa::JsonValue::MakeObject();
            item.Set("from_node", e.from_node);
            item.Set("from_exec_port", e.from_exec_port);
            item.Set("to_node", e.to_node);
            item.Set("to_exec_port", e.to_exec_port);
            fedges.PushBack(std::move(item));
        }
    }
    root.Set("flow_edges", std::move(fedges));

    rpa::JsonValue dedges = rpa::JsonValue::MakeArray();
    for (const auto& e : data_edges) {
        if (node_ids.count(e.from_node) && node_ids.count(e.to_node)) {
            rpa::JsonValue item = rpa::JsonValue::MakeObject();
            item.Set("from_node", e.from_node);
            item.Set("from_port", e.from_port);
            item.Set("to_node", e.to_node);
            item.Set("to_port", e.to_port);
            dedges.PushBack(std::move(item));
        }
    }
    root.Set("data_edges", std::move(dedges));

    rpa::JsonValue jnotes = rpa::JsonValue::MakeArray();
    for (const auto& nt : notes) {
        if (!note_ids.count(nt.note_id)) continue;
        rpa::JsonValue item = rpa::JsonValue::MakeObject();
        item.Set("title", nt.title);
        item.Set("text", nt.text);
        item.Set("x", static_cast<double>(nt.x));
        item.Set("y", static_cast<double>(nt.y));
        item.Set("width", static_cast<double>(nt.width));
        item.Set("height", static_cast<double>(nt.height));
        item.Set("color_index", static_cast<int64_t>(nt.color_index));
        jnotes.PushBack(std::move(item));
    }
    root.Set("notes", std::move(jnotes));

    return rpa::SerializeJson(root, false);
}

bool StudioDocument::PasteFragment(
    const std::string& fragment_json,
    const NodeCatalog& catalog,
    float offset_x,
    float offset_y,
    std::set<std::string>* out_new_node_ids,
    std::set<std::string>* out_new_note_ids
) {
    rpa::JsonValue root;
    rpa::JsonError jerr;
    if (!rpa::ParseJson(fragment_json, root, jerr) || !root.IsObject()) return false;
    const auto* tag = root.Find("rpa_fragment");
    if (!tag || !tag->IsBool() || !tag->AsBool()) return false;

    std::unordered_map<std::string, std::string> id_map;
    if (out_new_node_ids) out_new_node_ids->clear();
    if (out_new_note_ids) out_new_note_ids->clear();

    if (const auto* jnodes = root.Find("nodes"); jnodes && jnodes->IsArray()) {
        for (const auto& item : jnodes->AsArray()) {
            const auto* mid_v = item.Find("module_id");
            const auto* old_v = item.Find("node_id");
            if (!mid_v || !mid_v->IsString()) continue;
            const NodeSpec* sp = catalog.Find(mid_v->AsString());
            if (!sp) continue;

            float nx = 100.0f, ny = 100.0f;
            if (const auto* v = item.Find("x"); v && v->IsNumber()) nx = static_cast<float>(v->AsDouble());
            if (const auto* v = item.Find("y"); v && v->IsNumber()) ny = static_cast<float>(v->AsDouble());

            std::string new_id = AddNode(*sp, nx + offset_x, ny + offset_y);
            if (old_v && old_v->IsString()) {
                id_map[old_v->AsString()] = new_id;
            }
            if (DocNode* dn = FindNode(new_id)) {
                if (const auto* v = item.Find("config_json"); v && v->IsString()) dn->config_json = v->AsString();
                if (const auto* v = item.Find("input_defaults_json"); v && v->IsString()) dn->input_defaults_json = v->AsString();
                if (const auto* arr = item.Find("visible_optional_inputs"); arr && arr->IsArray()) {
                    for (const auto& p : arr->AsArray()) if (p.IsString()) dn->visible_optional_inputs.insert(p.AsString());
                }
                if (const auto* arr = item.Find("visible_optional_outputs"); arr && arr->IsArray()) {
                    for (const auto& p : arr->AsArray()) if (p.IsString()) dn->visible_optional_outputs.insert(p.AsString());
                }
            }
            if (out_new_node_ids) out_new_node_ids->insert(new_id);
        }
    }

    if (const auto* fedges = root.Find("flow_edges"); fedges && fedges->IsArray()) {
        for (const auto& e : fedges->AsArray()) {
            const auto* fn = e.Find("from_node");
            const auto* fp = e.Find("from_exec_port");
            const auto* tn = e.Find("to_node");
            const auto* tp = e.Find("to_exec_port");
            if (!fn || !fp || !tn || !tp) continue;
            auto it_f = id_map.find(fn->AsString());
            auto it_t = id_map.find(tn->AsString());
            if (it_f != id_map.end() && it_t != id_map.end()) {
                TryAddFlowEdge(catalog, it_f->second, fp->AsString(), it_t->second, tp->AsString());
            }
        }
    }

    if (const auto* dedges = root.Find("data_edges"); dedges && dedges->IsArray()) {
        for (const auto& e : dedges->AsArray()) {
            const auto* fn = e.Find("from_node");
            const auto* fp = e.Find("from_port");
            const auto* tn = e.Find("to_node");
            const auto* tp = e.Find("to_port");
            if (!fn || !fp || !tn || !tp) continue;
            auto it_f = id_map.find(fn->AsString());
            auto it_t = id_map.find(tn->AsString());
            if (it_f != id_map.end() && it_t != id_map.end()) {
                TryAddDataEdge(catalog, it_f->second, fp->AsString(), it_t->second, tp->AsString());
            }
        }
    }

    if (const auto* jnotes = root.Find("notes"); jnotes && jnotes->IsArray()) {
        for (const auto& item : jnotes->AsArray()) {
            std::string title = "備註", text;
            float nx = 100.0f, ny = 100.0f, nw = 260.0f, nh = 140.0f;
            int col = 0;
            if (const auto* v = item.Find("title"); v && v->IsString()) title = v->AsString();
            if (const auto* v = item.Find("text"); v && v->IsString()) text = v->AsString();
            if (const auto* v = item.Find("x"); v && v->IsNumber()) nx = static_cast<float>(v->AsDouble());
            if (const auto* v = item.Find("y"); v && v->IsNumber()) ny = static_cast<float>(v->AsDouble());
            if (const auto* v = item.Find("width"); v && v->IsNumber()) nw = static_cast<float>(v->AsDouble());
            if (const auto* v = item.Find("height"); v && v->IsNumber()) nh = static_cast<float>(v->AsDouble());
            if (const auto* v = item.Find("color_index"); v && v->IsInt64()) col = static_cast<int>(v->AsInt64());
            std::string nid = AddNote(title, nx + offset_x, ny + offset_y, nw, nh, col);
            if (DocNote* nt = FindNote(nid)) nt->text = text;
            if (out_new_note_ids) out_new_note_ids->insert(nid);
        }
    }

    return true;
}

std::string StudioDocument::SerializeToJson(bool include_editor_layout) const {
    rpa::JsonValue root = rpa::JsonValue::MakeObject();
    root.Set("schema_version", "1.0");

    rpa::JsonValue meta = rpa::JsonValue::MakeObject();
    meta.Set("name", workflow_name);
    root.Set("metadata", std::move(meta));

    rpa::JsonValue vars = rpa::JsonValue::MakeArray();
    for (const auto& v : variables) {
        rpa::JsonValue item = rpa::JsonValue::MakeObject();
        item.Set("name", v.name);
        item.Set("type", v.type_name);
        rpa::JsonValue dv;
        rpa::JsonError jerr;
        if (rpa::ParseJson(v.default_json, dv, jerr)) {
            item.Set("default", std::move(dv));
        }
        vars.PushBack(std::move(item));
    }
    root.Set("variables", std::move(vars));

    rpa::JsonValue jnodes = rpa::JsonValue::MakeArray();
    for (const auto& n : nodes) {
        rpa::JsonValue item = rpa::JsonValue::MakeObject();
        item.Set("node_id", n.node_id);
        item.Set("module_id", n.module_id);
        if (!n.module_version.empty()) {
            item.Set("module_version", n.module_version);
        }
        rpa::JsonValue cfg;
        rpa::JsonError jerr;
        if (!n.config_json.empty() && rpa::ParseJson(n.config_json, cfg, jerr) && cfg.IsObject()) {
            item.Set("config", std::move(cfg));
        } else {
            item.Set("config", rpa::JsonValue::MakeObject());
        }
        rpa::JsonValue defs;
        if (!n.input_defaults_json.empty() && rpa::ParseJson(n.input_defaults_json, defs, jerr) &&
            defs.IsObject() && !defs.AsObject().empty()) {
            item.Set("input_defaults", std::move(defs));
        }
        jnodes.PushBack(std::move(item));
    }
    root.Set("nodes", std::move(jnodes));

    rpa::JsonValue fedges = rpa::JsonValue::MakeArray();
    for (const auto& e : flow_edges) {
        rpa::JsonValue item = rpa::JsonValue::MakeObject();
        item.Set("from_node", e.from_node);
        item.Set("from_exec_port", e.from_exec_port);
        item.Set("to_node", e.to_node);
        item.Set("to_exec_port", e.to_exec_port);
        fedges.PushBack(std::move(item));
    }
    root.Set("flow_edges", std::move(fedges));

    rpa::JsonValue dedges = rpa::JsonValue::MakeArray();
    for (const auto& e : data_edges) {
        rpa::JsonValue item = rpa::JsonValue::MakeObject();
        item.Set("from_node", e.from_node);
        item.Set("from_port", e.from_port);
        item.Set("to_node", e.to_node);
        item.Set("to_port", e.to_port);
        dedges.PushBack(std::move(item));
    }
    root.Set("data_edges", std::move(dedges));

    if (include_editor_layout) {
        rpa::JsonValue layout = rpa::JsonValue::MakeObject();
        rpa::JsonValue vp = rpa::JsonValue::MakeObject();
        vp.Set("x", static_cast<double>(pan_x));
        vp.Set("y", static_cast<double>(pan_y));
        vp.Set("zoom", static_cast<double>(zoom));
        layout.Set("viewport", std::move(vp));

        rpa::JsonValue lnodes = rpa::JsonValue::MakeObject();
        for (const auto& n : nodes) {
            rpa::JsonValue ln = rpa::JsonValue::MakeObject();
            ln.Set("x", static_cast<double>(n.x));
            ln.Set("y", static_cast<double>(n.y));

            rpa::JsonValue vis_in = rpa::JsonValue::MakeArray();
            for (const auto& p : n.visible_optional_inputs) vis_in.PushBack(p);
            ln.Set("visible_optional_inputs", std::move(vis_in));

            rpa::JsonValue vis_out = rpa::JsonValue::MakeArray();
            for (const auto& p : n.visible_optional_outputs) vis_out.PushBack(p);
            ln.Set("visible_optional_outputs", std::move(vis_out));

            lnodes.Set(n.node_id, std::move(ln));
        }
        layout.Set("nodes", std::move(lnodes));

        if (!notes.empty()) {
            rpa::JsonValue lnotes = rpa::JsonValue::MakeArray();
            for (const auto& nt : notes) {
                rpa::JsonValue jn = rpa::JsonValue::MakeObject();
                jn.Set("note_id", nt.note_id);
                jn.Set("title", nt.title);
                jn.Set("text", nt.text);
                jn.Set("x", static_cast<double>(nt.x));
                jn.Set("y", static_cast<double>(nt.y));
                jn.Set("width", static_cast<double>(nt.width));
                jn.Set("height", static_cast<double>(nt.height));
                jn.Set("color_index", static_cast<int64_t>(nt.color_index));
                lnotes.PushBack(std::move(jn));
            }
            layout.Set("notes", std::move(lnotes));
        }

        root.Set("editor_layout", std::move(layout));
    }

    std::string out = rpa::SerializeJson(root, true, 2);
    out.push_back('\n');
    return out;
}

bool StudioDocument::LoadFromJson(const std::string& json_utf8, const NodeCatalog& catalog, std::string* out_err) {
    rpa::JsonValue root;
    rpa::JsonError jerr;
    if (!rpa::ParseJson(json_utf8, root, jerr) || !root.IsObject()) {
        if (out_err) *out_err = "JSON 解析失敗: " + jerr.message;
        return false;
    }

    Clear();
    if (const auto* meta = root.Find("metadata"); meta && meta->IsObject()) {
        if (const auto* nm = meta->Find("name"); nm && nm->IsString()) {
            workflow_name = nm->AsString();
        }
    }

    if (const auto* vars = root.Find("variables"); vars && vars->IsArray()) {
        for (const auto& v : vars->AsArray()) {
            DocVariable dv;
            if (const auto* nm = v.Find("name"); nm && nm->IsString()) dv.name = nm->AsString();
            if (const auto* tp = v.Find("type"); tp && tp->IsString()) dv.type_name = tp->AsString();
            if (const auto* df = v.Find("default")) dv.default_json = rpa::SerializeJson(*df, false);
            variables.push_back(std::move(dv));
        }
    }

    if (const auto* jnodes = root.Find("nodes"); jnodes && jnodes->IsArray()) {
        float auto_x = 80.0f;
        for (const auto& jn : jnodes->AsArray()) {
            DocNode n;
            if (const auto* v = jn.Find("node_id");        v && v->IsString()) n.node_id        = v->AsString();
            if (const auto* v = jn.Find("module_id");      v && v->IsString()) n.module_id      = v->AsString();
            if (const auto* v = jn.Find("module_version"); v && v->IsString()) n.module_version = v->AsString();
            if (const auto* v = jn.Find("config"))         n.config_json = rpa::SerializeJson(*v, false);
            if (const auto* v = jn.Find("input_defaults")) n.input_defaults_json = rpa::SerializeJson(*v, false);
            n.x = auto_x;
            n.y = 120.0f;
            auto_x += 240.0f;
            nodes.push_back(std::move(n));
        }
    }

    if (const auto* fedges = root.Find("flow_edges"); fedges && fedges->IsArray()) {
        for (const auto& e : fedges->AsArray()) {
            DocFlowEdge fe;
            if (const auto* v = e.Find("from_node");      v && v->IsString()) fe.from_node      = v->AsString();
            if (const auto* v = e.Find("from_exec_port"); v && v->IsString()) fe.from_exec_port = v->AsString();
            if (const auto* v = e.Find("to_node");        v && v->IsString()) fe.to_node        = v->AsString();
            if (const auto* v = e.Find("to_exec_port");   v && v->IsString()) fe.to_exec_port   = v->AsString();
            flow_edges.push_back(std::move(fe));
        }
    }

    if (const auto* dedges = root.Find("data_edges"); dedges && dedges->IsArray()) {
        for (const auto& e : dedges->AsArray()) {
            DocDataEdge de;
            if (const auto* v = e.Find("from_node"); v && v->IsString()) de.from_node = v->AsString();
            if (const auto* v = e.Find("from_port"); v && v->IsString()) de.from_port = v->AsString();
            if (const auto* v = e.Find("to_node");   v && v->IsString()) de.to_node   = v->AsString();
            if (const auto* v = e.Find("to_port");   v && v->IsString()) de.to_port   = v->AsString();
            data_edges.push_back(std::move(de));
        }
    }

    if (const auto* layout = root.Find("editor_layout"); layout && layout->IsObject()) {
        if (const auto* vp = layout->Find("viewport"); vp && vp->IsObject()) {
            if (const auto* v = vp->Find("x");    v && v->IsNumber()) pan_x = static_cast<float>(v->AsDouble());
            if (const auto* v = vp->Find("y");    v && v->IsNumber()) pan_y = static_cast<float>(v->AsDouble());
            if (const auto* v = vp->Find("zoom"); v && v->IsNumber()) zoom  = static_cast<float>(v->AsDouble(1.0));
        }
        if (const auto* lnodes = layout->Find("nodes"); lnodes && lnodes->IsObject()) {
            for (const auto& kv : lnodes->AsObject()) {
                DocNode* dn = FindNode(kv.first);
                if (!dn || !kv.second.IsObject()) continue;
                if (const auto* v = kv.second.Find("x"); v && v->IsNumber()) dn->x = static_cast<float>(v->AsDouble());
                if (const auto* v = kv.second.Find("y"); v && v->IsNumber()) dn->y = static_cast<float>(v->AsDouble());
                if (const auto* arr = kv.second.Find("visible_optional_inputs"); arr && arr->IsArray()) {
                    for (const auto& item : arr->AsArray()) {
                        if (item.IsString()) dn->visible_optional_inputs.insert(item.AsString());
                    }
                }
                if (const auto* arr = kv.second.Find("visible_optional_outputs"); arr && arr->IsArray()) {
                    for (const auto& item : arr->AsArray()) {
                        if (item.IsString()) dn->visible_optional_outputs.insert(item.AsString());
                    }
                }
            }
        }
        if (const auto* lnotes = layout->Find("notes"); lnotes && lnotes->IsArray()) {
            for (const auto& item : lnotes->AsArray()) {
                if (!item.IsObject()) continue;
                DocNote nt;
                if (const auto* v = item.Find("note_id");     v && v->IsString()) nt.note_id     = v->AsString();
                if (const auto* v = item.Find("title");       v && v->IsString()) nt.title       = v->AsString();
                if (const auto* v = item.Find("text");        v && v->IsString()) nt.text        = v->AsString();
                if (const auto* v = item.Find("x");           v && v->IsNumber()) nt.x           = static_cast<float>(v->AsDouble());
                if (const auto* v = item.Find("y");           v && v->IsNumber()) nt.y           = static_cast<float>(v->AsDouble());
                if (const auto* v = item.Find("width");       v && v->IsNumber()) nt.width       = static_cast<float>(v->AsDouble(260.0));
                if (const auto* v = item.Find("height");      v && v->IsNumber()) nt.height      = static_cast<float>(v->AsDouble(140.0));
                if (const auto* v = item.Find("color_index"); v && v->IsInt64())  nt.color_index = static_cast<int>(v->AsInt64());
                if (nt.note_id.empty()) {
                    nt.note_id = "note_" + std::to_string(next_note_seq_++);
                }
                notes.push_back(std::move(nt));
            }
        }
    }

    /* 確保既有資料連線的端口保持顯示 */
    for (const auto& e : data_edges) {
        if (DocNode* fn = FindNode(e.from_node)) {
            if (const NodeSpec* spec = catalog.Find(fn->module_id)) {
                for (const auto& p : spec->outputs) {
                    if (p.port_id == e.from_port && !p.default_visible) {
                        fn->visible_optional_outputs.insert(p.port_id);
                    }
                }
            }
        }
        if (DocNode* tn = FindNode(e.to_node)) {
            if (const NodeSpec* spec = catalog.Find(tn->module_id)) {
                for (const auto& p : spec->inputs) {
                    if (p.port_id == e.to_port && !p.is_required) {
                        tn->visible_optional_inputs.insert(p.port_id);
                    }
                }
            }
        }
    }

    return true;
}

} /* namespace rpa::studio */
