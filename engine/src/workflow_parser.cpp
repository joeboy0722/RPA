#include "workflow_model.h"
#include "builtin_nodes.h"

#include <cstring>
#include <unordered_set>

namespace rpa::engine {

OwnedValue::~OwnedValue() {
    Clear();
}

OwnedValue::OwnedValue(const OwnedValue& other) {
    *this = other;
}

OwnedValue& OwnedValue::operator=(const OwnedValue& other) {
    if (this == &other) return *this;
    Clear();
    val_ = other.val_;
    str_storage_ = other.str_storage_;
    if (val_.type_id == RPA_TYPE_STRING) {
        val_.data.as_string.data   = str_storage_.data();
        val_.data.as_string.length = str_storage_.size();
    } else if (val_.type_id == RPA_TYPE_IMAGE && val_.data.as_image.add_ref && val_.data.as_image.ref_ctx) {
        val_.data.as_image.add_ref(val_.data.as_image.ref_ctx);
    } else if (val_.type_id == RPA_TYPE_CUSTOM && val_.data.as_custom.add_ref && val_.data.as_custom.ptr) {
        val_.data.as_custom.add_ref(val_.data.as_custom.ptr);
    }
    return *this;
}

OwnedValue::OwnedValue(OwnedValue&& other) noexcept {
    *this = std::move(other);
}

OwnedValue& OwnedValue::operator=(OwnedValue&& other) noexcept {
    if (this == &other) return *this;
    Clear();
    val_         = other.val_;
    str_storage_ = std::move(other.str_storage_);
    if (val_.type_id == RPA_TYPE_STRING) {
        val_.data.as_string.data   = str_storage_.data();
        val_.data.as_string.length = str_storage_.size();
    }
    other.val_ = RpaValue{};
    return *this;
}

void OwnedValue::Clear() noexcept {
    if (val_.type_id == RPA_TYPE_IMAGE && val_.data.as_image.release && val_.data.as_image.ref_ctx) {
        val_.data.as_image.release(val_.data.as_image.ref_ctx);
    } else if (val_.type_id == RPA_TYPE_CUSTOM && val_.data.as_custom.release && val_.data.as_custom.ptr) {
        val_.data.as_custom.release(val_.data.as_custom.ptr);
    }
    val_ = RpaValue{};
    str_storage_.clear();
}

bool OwnedValue::AssignFromView(const RpaValue& view) {
    Clear();
    val_ = view;
    if (view.type_id == RPA_TYPE_STRING) {
        if (view.data.as_string.data && view.data.as_string.length > 0) {
            str_storage_.assign(view.data.as_string.data, view.data.as_string.length);
        }
        val_.data.as_string.data   = str_storage_.data();
        val_.data.as_string.length = str_storage_.size();
        return true;
    }
    if (view.type_id == RPA_TYPE_IMAGE) {
        if (view.data.as_image.add_ref && view.data.as_image.ref_ctx) {
            view.data.as_image.add_ref(view.data.as_image.ref_ctx);
            return true;
        }
        val_ = RpaValue{};
        return false;
    }
    if (view.type_id == RPA_TYPE_CUSTOM) {
        if (view.data.as_custom.add_ref && view.data.as_custom.ptr) {
            view.data.as_custom.add_ref(view.data.as_custom.ptr);
            return true;
        }
        val_ = RpaValue{};
        return false;
    }
    return true;
}

RpaValue OwnedValue::AsRpaValue() const noexcept {
    RpaValue out = val_;
    if (out.type_id == RPA_TYPE_STRING) {
        out.data.as_string.data   = str_storage_.data();
        out.data.as_string.length = str_storage_.size();
    }
    return out;
}

WorkflowModel::~WorkflowModel() {
    if (registry) {
        for (const auto& mid : acquired_module_ids) {
            registry->ReleaseModule(mid);
        }
    }
}

uint32_t DataTypeFromName(const std::string& name) {
    if (name == "Null")         return RPA_TYPE_NULL;
    if (name == "Bool")         return RPA_TYPE_BOOL;
    if (name == "Int64")        return RPA_TYPE_INT64;
    if (name == "Float64")      return RPA_TYPE_FLOAT64;
    if (name == "String")       return RPA_TYPE_STRING;
    if (name == "Bytes")        return RPA_TYPE_BYTES;
    if (name == "Point")        return RPA_TYPE_POINT;
    if (name == "Rect")         return RPA_TYPE_RECT;
    if (name == "Image")        return RPA_TYPE_IMAGE;
    if (name == "WindowHandle") return RPA_TYPE_WINDOW_HANDLE;
    if (name == "List")         return RPA_TYPE_LIST;
    if (name == "Map")          return RPA_TYPE_MAP;
    if (name == "Custom")       return RPA_TYPE_CUSTOM;
    if (name == "Any")          return RPA_TYPE_ANY;
    return 0xFFFFFFFFu;
}

bool JsonToOwnedValue(const JsonValue& jv, uint32_t data_type, OwnedValue& out_val) {
    if (jv.IsNull()) {
        out_val.Clear();
        return true;
    }
    RpaValue v{};
    v.type_id = data_type;

    if (data_type == RPA_TYPE_ANY) {
        if (jv.IsBool())        return JsonToOwnedValue(jv, RPA_TYPE_BOOL, out_val);
        if (jv.IsInt64())       return JsonToOwnedValue(jv, RPA_TYPE_INT64, out_val);
        if (jv.IsDouble())      return JsonToOwnedValue(jv, RPA_TYPE_FLOAT64, out_val);
        if (jv.IsString())      return JsonToOwnedValue(jv, RPA_TYPE_STRING, out_val);
        return false;
    }

    switch (data_type) {
        case RPA_TYPE_BOOL:
            if (!jv.IsBool()) return false;
            v.data.as_bool = jv.AsBool() ? 1 : 0;
            return out_val.AssignFromView(v);
        case RPA_TYPE_INT64:
            if (!jv.IsInt64()) return false;
            v.data.as_int = jv.AsInt64();
            return out_val.AssignFromView(v);
        case RPA_TYPE_FLOAT64:
            /* 禁止 Int64 -> Float64 隱式轉型；僅接受浮點數 */
            if (!jv.IsDouble()) return false;
            v.data.as_float = jv.AsDouble();
            return out_val.AssignFromView(v);
        case RPA_TYPE_STRING:
            if (!jv.IsString()) return false;
            v.data.as_string.data   = jv.AsString().data();
            v.data.as_string.length = jv.AsString().size();
            return out_val.AssignFromView(v);
        case RPA_TYPE_WINDOW_HANDLE:
            if (!jv.IsInt64()) return false;
            v.data.as_handle = static_cast<uint64_t>(jv.AsInt64());
            return out_val.AssignFromView(v);
        case RPA_TYPE_POINT: {
            if (!jv.IsObject()) return false;
            const auto* xv = jv.Find("x");
            const auto* yv = jv.Find("y");
            if (!xv || !yv || !xv->IsInt64() || !yv->IsInt64()) return false;
            v.data.as_point.x = static_cast<int32_t>(xv->AsInt64());
            v.data.as_point.y = static_cast<int32_t>(yv->AsInt64());
            return out_val.AssignFromView(v);
        }
        case RPA_TYPE_RECT: {
            if (!jv.IsObject()) return false;
            const auto* xv = jv.Find("x");
            const auto* yv = jv.Find("y");
            const auto* wv = jv.Find("width");
            const auto* hv = jv.Find("height");
            if (!xv || !yv || !wv || !hv ||
                !xv->IsInt64() || !yv->IsInt64() || !wv->IsInt64() || !hv->IsInt64()) return false;
            v.data.as_rect.x      = static_cast<int32_t>(xv->AsInt64());
            v.data.as_rect.y      = static_cast<int32_t>(yv->AsInt64());
            v.data.as_rect.width  = static_cast<int32_t>(wv->AsInt64());
            v.data.as_rect.height = static_cast<int32_t>(hv->AsInt64());
            return out_val.AssignFromView(v);
        }
        default:
            return false;
    }
}

namespace {

const RpaExecPortDescriptor* FindExecIn(const RpaModuleDescriptor* d, const std::string& id) {
    if (!d || !d->exec_in_ports) return nullptr;
    for (size_t i = 0; i < d->exec_in_count; ++i) {
        if (d->exec_in_ports[i].exec_port_id && id == d->exec_in_ports[i].exec_port_id) {
            return &d->exec_in_ports[i];
        }
    }
    return nullptr;
}

const RpaExecPortDescriptor* FindExecOut(const RpaModuleDescriptor* d, const std::string& id) {
    if (!d || !d->exec_out_ports) return nullptr;
    for (size_t i = 0; i < d->exec_out_count; ++i) {
        if (d->exec_out_ports[i].exec_port_id && id == d->exec_out_ports[i].exec_port_id) {
            return &d->exec_out_ports[i];
        }
    }
    return nullptr;
}

const RpaInputPortDescriptor* FindInputPort(const RpaModuleDescriptor* d, const std::string& id) {
    if (!d || !d->input_ports) return nullptr;
    for (size_t i = 0; i < d->input_count; ++i) {
        if (d->input_ports[i].port_id && id == d->input_ports[i].port_id) {
            return &d->input_ports[i];
        }
    }
    return nullptr;
}

const RpaOutputPortDescriptor* FindOutputPort(const RpaModuleDescriptor* d, const std::string& id) {
    if (!d || !d->output_ports) return nullptr;
    for (size_t i = 0; i < d->output_count; ++i) {
        if (d->output_ports[i].port_id && id == d->output_ports[i].port_id) {
            return &d->output_ports[i];
        }
    }
    return nullptr;
}

bool ArePortTypesCompatible(const RpaOutputPortDescriptor& out_p, const RpaInputPortDescriptor& in_p) {
    if (in_p.data_type == RPA_TYPE_ANY || out_p.data_type == RPA_TYPE_ANY) {
        return true;
    }
    if (out_p.data_type != in_p.data_type) {
        /* 嚴格禁止所有跨型態隱式轉型（包含 Int64 -> Float64） */
        return false;
    }
    if (out_p.data_type == RPA_TYPE_CUSTOM) {
        if (!out_p.custom_type_name || !in_p.custom_type_name) return false;
        if (std::strcmp(out_p.custom_type_name, in_p.custom_type_name) != 0) return false;
        if (RPA_VERSION_MAJOR(out_p.custom_type_version) != RPA_VERSION_MAJOR(in_p.custom_type_version)) {
            return false;
        }
        if (RPA_VERSION_MINOR(out_p.custom_type_version) < RPA_VERSION_MINOR(in_p.custom_type_version)) {
            return false;
        }
    }
    return true;
}

bool DetectDataCycle(const WorkflowModel& wf) {
    const size_t n = wf.nodes.size();
    /* 建構資料流鄰接表：to_node -> from_node（依賴方向） */
    std::vector<std::vector<size_t>> deps(n);
    for (const auto& edge : wf.data_edges) {
        size_t from_idx = wf.node_index_by_id.at(edge.from_node);
        size_t to_idx   = wf.node_index_by_id.at(edge.to_node);
        deps[to_idx].push_back(from_idx);
    }

    /* 三色標記法：0 = 未訪, 1 = 訪問中, 2 = 已完成 */
    std::vector<uint8_t> color(n, 0);
    auto dfs = [&](auto& self, size_t u) -> bool {
        color[u] = 1;
        for (size_t v : deps[u]) {
            if (color[v] == 1) return true;
            if (color[v] == 0 && self(self, v)) return true;
        }
        color[u] = 2;
        return false;
    };

    for (size_t i = 0; i < n; ++i) {
        if (color[i] == 0 && dfs(dfs, i)) {
            return true;
        }
    }
    return false;
}

} /* namespace */

RpaStatus ParseAndValidateWorkflow(
    const std::string& json_utf8,
    ModuleRegistry*    registry,
    bool               strict_version_check,
    WorkflowModel**    out_workflow,
    std::string*       out_err
) {
    if (!out_workflow || !registry) return RPA_ERR_INVALID_ARG;
    *out_workflow = nullptr;

    JsonValue root;
    JsonError jerr;
    if (!ParseJson(json_utf8, root, jerr) || !root.IsObject()) {
        if (out_err) *out_err = "工作流 JSON 解析失敗: " + jerr.message;
        return RPA_ERR_VALIDATION_FAILED;
    }

    auto wf = std::make_unique<WorkflowModel>();
    wf->registry = registry;

    if (const auto* meta = root.Find("metadata"); meta && meta->IsObject()) {
        if (const auto* nm = meta->Find("name"); nm && nm->IsString()) {
            wf->name = nm->AsString();
        }
    }

    /* 1. 解析工作流變數 */
    if (const auto* vars = root.Find("variables")) {
        if (!vars->IsArray()) {
            if (out_err) *out_err = "variables 必須為陣列";
            return RPA_ERR_VALIDATION_FAILED;
        }
        for (const auto& vitem : vars->AsArray()) {
            if (!vitem.IsObject()) return RPA_ERR_VALIDATION_FAILED;
            const auto* nm = vitem.Find("name");
            const auto* tp = vitem.Find("type");
            if (!nm || !nm->IsString() || !tp || !tp->IsString()) {
                if (out_err) *out_err = "variable 缺少 name 或 type";
                return RPA_ERR_VALIDATION_FAILED;
            }
            uint32_t dt = DataTypeFromName(tp->AsString());
            if (dt == 0xFFFFFFFFu) {
                if (out_err) *out_err = "未知的變數型態: " + tp->AsString();
                return RPA_ERR_TYPE_MISMATCH;
            }
            VariableDef vdef;
            vdef.name      = nm->AsString();
            vdef.data_type = dt;
            if (const auto* dv = vitem.Find("default")) {
                if (!JsonToOwnedValue(*dv, dt, vdef.default_value)) {
                    if (out_err) *out_err = "變數預設值型態不符: " + vdef.name;
                    return RPA_ERR_TYPE_MISMATCH;
                }
            }
            wf->variables.push_back(std::move(vdef));
        }
    }

    /* 2. 解析節點並按需載入外部模塊 */
    const auto* nodes_v = root.Find("nodes");
    if (!nodes_v || !nodes_v->IsArray()) {
        if (out_err) *out_err = "工作流缺少 nodes 陣列";
        return RPA_ERR_VALIDATION_FAILED;
    }

    for (const auto& nitem : nodes_v->AsArray()) {
        if (!nitem.IsObject()) return RPA_ERR_VALIDATION_FAILED;
        const auto* nid = nitem.Find("node_id");
        const auto* mid = nitem.Find("module_id");
        if (!nid || !nid->IsString() || !mid || !mid->IsString()) {
            if (out_err) *out_err = "節點缺少 node_id 或 module_id";
            return RPA_ERR_VALIDATION_FAILED;
        }

        NodeDef node;
        node.node_id   = nid->AsString();
        node.module_id = mid->AsString();

        if (wf->node_index_by_id.count(node.node_id)) {
            if (out_err) *out_err = "重複的 node_id: " + node.node_id;
            return RPA_ERR_VALIDATION_FAILED;
        }

        if (const auto* ver_v = nitem.Find("module_version"); ver_v && ver_v->IsString()) {
            if (!ModuleRegistry::ParseSemVer(ver_v->AsString(), node.required_version)) {
                if (out_err) *out_err = "無效的 module_version: " + ver_v->AsString();
                return RPA_ERR_VALIDATION_FAILED;
            }
            node.has_required_version = true;
        }

        if (const auto* cfg_v = nitem.Find("config")) {
            node.config_json = SerializeJson(*cfg_v, false);
        }

        if (const auto* builtin_desc = FindBuiltinNodeDescriptor(node.module_id.c_str())) {
            node.is_builtin = true;
            node.descriptor = builtin_desc;
        } else {
            std::string acq_err;
            LoadedModule* loaded = nullptr;
            RpaStatus st = registry->AcquireModule(
                node.module_id,
                node.has_required_version ? &node.required_version : nullptr,
                strict_version_check,
                &loaded,
                &acq_err
            );
            if (st != RPA_OK || !loaded) {
                if (out_err) *out_err = acq_err;
                return st;
            }
            node.loaded_mod = loaded;
            node.descriptor = loaded->descriptor;
            wf->acquired_module_ids.push_back(node.module_id);
        }

        /* 解析 input_defaults */
        if (const auto* defs = nitem.Find("input_defaults")) {
            if (!defs->IsObject()) return RPA_ERR_VALIDATION_FAILED;
            for (const auto& kv : defs->AsObject()) {
                const auto* in_port = FindInputPort(node.descriptor, kv.first);
                if (!in_port) {
                    if (out_err) *out_err = "input_defaults 引用未知端口: " + node.node_id + "." + kv.first;
                    return RPA_ERR_NOT_FOUND;
                }
                if (!kv.second.IsObject()) {
                    if (out_err) *out_err = "input_defaults 項目必須為 {type, value} 物件";
                    return RPA_ERR_VALIDATION_FAILED;
                }
                const auto* tp = kv.second.Find("type");
                const auto* vv = kv.second.Find("value");
                if (!tp || !tp->IsString() || !vv) {
                    if (out_err) *out_err = "input_defaults 項目缺少 type 或 value";
                    return RPA_ERR_VALIDATION_FAILED;
                }
                uint32_t dt = DataTypeFromName(tp->AsString());
                if (dt == 0xFFFFFFFFu || (in_port->data_type != RPA_TYPE_ANY && dt != in_port->data_type)) {
                    if (out_err) *out_err = "input_defaults 型態與端口宣告不相容: " + node.node_id + "." + kv.first;
                    return RPA_ERR_TYPE_MISMATCH;
                }
                OwnedValue ov;
                if (!JsonToOwnedValue(*vv, dt, ov)) {
                    if (out_err) *out_err = "input_defaults 數值無法解析為宣告型態: " + node.node_id + "." + kv.first;
                    return RPA_ERR_TYPE_MISMATCH;
                }
                node.input_defaults.emplace(kv.first, std::move(ov));
            }
        }

        size_t idx = wf->nodes.size();
        if (node.module_id == "core.flow.start") {
            if (wf->start_node_index != static_cast<size_t>(-1)) {
                if (out_err) *out_err = "工作流只能有一個 core.flow.start 節點";
                return RPA_ERR_VALIDATION_FAILED;
            }
            wf->start_node_index = idx;
        }
        wf->node_index_by_id[node.node_id] = idx;
        wf->nodes.push_back(std::move(node));
    }

    if (wf->start_node_index == static_cast<size_t>(-1)) {
        if (out_err) *out_err = "工作流缺少起始節點 core.flow.start";
        return RPA_ERR_VALIDATION_FAILED;
    }

    /* 3. 解析與驗證 flow_edges */
    if (const auto* fedges = root.Find("flow_edges")) {
        if (!fedges->IsArray()) return RPA_ERR_VALIDATION_FAILED;
        for (const auto& e : fedges->AsArray()) {
            if (!e.IsObject()) return RPA_ERR_VALIDATION_FAILED;
            const auto* fn = e.Find("from_node");
            const auto* fp = e.Find("from_exec_port");
            const auto* tn = e.Find("to_node");
            const auto* tp = e.Find("to_exec_port");
            if (!fn || !fp || !tn || !tp ||
                !fn->IsString() || !fp->IsString() || !tn->IsString() || !tp->IsString()) {
                if (out_err) *out_err = "flow_edges 項目欄位不完整";
                return RPA_ERR_VALIDATION_FAILED;
            }
            auto fit = wf->node_index_by_id.find(fn->AsString());
            auto tit = wf->node_index_by_id.find(tn->AsString());
            if (fit == wf->node_index_by_id.end() || tit == wf->node_index_by_id.end()) {
                if (out_err) *out_err = "flow_edges 引用不存在的節點";
                return RPA_ERR_NOT_FOUND;
            }
            const auto* fdesc = wf->nodes[fit->second].descriptor;
            const auto* tdesc = wf->nodes[tit->second].descriptor;
            if (!FindExecOut(fdesc, fp->AsString()) && fp->AsString() != "on_error") {
                if (out_err) *out_err = "未知的控制流輸出端口: " + fn->AsString() + "." + fp->AsString();
                return RPA_ERR_NOT_FOUND;
            }
            if (!FindExecIn(tdesc, tp->AsString())) {
                if (out_err) *out_err = "未知的控制流輸入端口: " + tn->AsString() + "." + tp->AsString();
                return RPA_ERR_NOT_FOUND;
            }
            wf->flow_edges.push_back({ fn->AsString(), fp->AsString(), tn->AsString(), tp->AsString() });
        }
    }

    /* 4. 解析與驗證 data_edges（嚴格型態檢查 + 循環依賴檢測） */
    if (const auto* dedges = root.Find("data_edges")) {
        if (!dedges->IsArray()) return RPA_ERR_VALIDATION_FAILED;
        for (const auto& e : dedges->AsArray()) {
            if (!e.IsObject()) return RPA_ERR_VALIDATION_FAILED;
            const auto* fn = e.Find("from_node");
            const auto* fp = e.Find("from_port");
            const auto* tn = e.Find("to_node");
            const auto* tp = e.Find("to_port");
            if (!fn || !fp || !tn || !tp ||
                !fn->IsString() || !fp->IsString() || !tn->IsString() || !tp->IsString()) {
                if (out_err) *out_err = "data_edges 項目欄位不完整";
                return RPA_ERR_VALIDATION_FAILED;
            }
            auto fit = wf->node_index_by_id.find(fn->AsString());
            auto tit = wf->node_index_by_id.find(tn->AsString());
            if (fit == wf->node_index_by_id.end() || tit == wf->node_index_by_id.end()) {
                if (out_err) *out_err = "data_edges 引用不存在的節點";
                return RPA_ERR_NOT_FOUND;
            }
            const auto* out_port = FindOutputPort(wf->nodes[fit->second].descriptor, fp->AsString());
            const auto* in_port  = FindInputPort(wf->nodes[tit->second].descriptor, tp->AsString());
            if (!out_port || !in_port) {
                if (out_err) *out_err = "data_edges 引用未知端口";
                return RPA_ERR_NOT_FOUND;
            }
            if (!ArePortTypesCompatible(*out_port, *in_port)) {
                if (out_err) {
                    *out_err = "資料端口型態不相容: " + fn->AsString() + "." + fp->AsString() +
                               " -> " + tn->AsString() + "." + tp->AsString();
                }
                return RPA_ERR_TYPE_MISMATCH;
            }
            wf->data_edges.push_back({ fn->AsString(), fp->AsString(), tn->AsString(), tp->AsString() });
        }
    }

    if (DetectDataCycle(*wf)) {
        if (out_err) *out_err = "偵測到禁止的資料流循環依賴";
        return RPA_ERR_CYCLE_DETECTED;
    }

    /* 注意：故意忽略 editor_layout，確保視圖狀態與執行語意完全分離 */
    *out_workflow = wf.release();
    return RPA_OK;
}

} /* namespace rpa::engine */
