#include "studio_catalog.h"
#include "rpa_json.h"
#include "rpa_os_utils.h"

namespace rpa::studio {
namespace {

uint32_t ParseDataTypeName(const std::string& name) {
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
    return RPA_TYPE_NULL;
}

int32_t ParseNodeKindName(const std::string& name) {
    if (name == "Pure")        return RPA_NODE_PURE;
    if (name == "ControlFlow") return RPA_NODE_CONTROL_FLOW;
    return RPA_NODE_ACTION;
}

std::string SafeStr(const char* s) {
    return s ? std::string(s) : std::string();
}

std::string DirPrefixOf(const std::string& path) {
    size_t pos = path.find_last_of("\\/");
    return (pos == std::string::npos) ? std::string() : path.substr(0, pos + 1);
}

std::string RpaValueToDefaultJson(const RpaValue& v) {
    switch (v.type_id) {
        case RPA_TYPE_BOOL:
            return rpa::SerializeJson(rpa::JsonValue(v.data.as_bool != 0), false);
        case RPA_TYPE_INT64:
            return rpa::SerializeJson(rpa::JsonValue(v.data.as_int), false);
        case RPA_TYPE_FLOAT64:
            return rpa::SerializeJson(rpa::JsonValue(v.data.as_float), false);
        case RPA_TYPE_STRING: {
            std::string s = (v.data.as_string.data && v.data.as_string.length > 0)
                ? std::string(v.data.as_string.data, v.data.as_string.length)
                : std::string();
            return rpa::SerializeJson(rpa::JsonValue(s), false);
        }
        case RPA_TYPE_POINT: {
            rpa::JsonValue obj = rpa::JsonValue::MakeObject();
            obj.Set("x", static_cast<int64_t>(v.data.as_point.x));
            obj.Set("y", static_cast<int64_t>(v.data.as_point.y));
            return rpa::SerializeJson(obj, false);
        }
        case RPA_TYPE_RECT: {
            rpa::JsonValue obj = rpa::JsonValue::MakeObject();
            obj.Set("x", static_cast<int64_t>(v.data.as_rect.x));
            obj.Set("y", static_cast<int64_t>(v.data.as_rect.y));
            obj.Set("width", static_cast<int64_t>(v.data.as_rect.width));
            obj.Set("height", static_cast<int64_t>(v.data.as_rect.height));
            return rpa::SerializeJson(obj, false);
        }
        default:
            return "null";
    }
}

} /* namespace */

bool NodeCatalog::Load(const std::string& modules_dir_utf8, const std::string& modules_ui_dir_utf8) {
    specs_.clear();
    index_by_id_.clear();

    /* 1. 掃描 modules_ui/*.manifest.json 建立 target_module_id -> UI DLL 路徑映射 */
    std::unordered_map<std::string, std::string> ui_map;
    if (!modules_ui_dir_utf8.empty()) {
        auto ui_files = rpa::ListFilesWithSuffixUtf8(modules_ui_dir_utf8, ".manifest.json");
        for (const auto& path : ui_files) {
            std::string content;
            if (!rpa::ReadFileUtf8(path, content)) continue;
            rpa::JsonValue root;
            rpa::JsonError jerr;
            if (!rpa::ParseJson(content, root, jerr) || !root.IsObject()) continue;
            const auto* kind_v = root.Find("kind");
            const auto* tid_v  = root.Find("target_module_id");
            const auto* dll_v  = root.Find("dll_file");
            if (!kind_v || !tid_v || !dll_v ||
                !kind_v->IsString() || kind_v->AsString() != "module_ui" ||
                !tid_v->IsString() || !dll_v->IsString()) {
                continue;
            }
            ui_map[tid_v->AsString()] = DirPrefixOf(path) + dll_v->AsString();
        }
    }

    /* 2. 向 WorkflowEngine 查詢內建流程控制節點自描述（零硬編碼） */
    const RpaModuleDescriptor* const* builtins = nullptr;
    size_t builtin_count = 0;
    if (RpaEngine_GetBuiltinDescriptors(&builtins, &builtin_count) == RPA_OK && builtins) {
        for (size_t i = 0; i < builtin_count; ++i) {
            const RpaModuleDescriptor* d = builtins[i];
            if (!d || !d->module_id) continue;

            NodeSpec spec;
            spec.module_id    = d->module_id;
            spec.display_name = SafeStr(d->display_name);
            spec.category     = SafeStr(d->category);
            spec.version      = std::to_string(d->version.major) + "." +
                                std::to_string(d->version.minor) + "." +
                                std::to_string(d->version.patch);
            spec.description  = SafeStr(d->description);
            spec.node_kind    = d->node_kind;
            spec.is_builtin   = true;

            for (size_t k = 0; k < d->exec_in_count && d->exec_in_ports; ++k) {
                const auto& p = d->exec_in_ports[k];
                spec.exec_in.push_back({ SafeStr(p.exec_port_id), SafeStr(p.display_name), p.is_default_visible != 0, SafeStr(p.description) });
            }
            for (size_t k = 0; k < d->exec_out_count && d->exec_out_ports; ++k) {
                const auto& p = d->exec_out_ports[k];
                spec.exec_out.push_back({ SafeStr(p.exec_port_id), SafeStr(p.display_name), p.is_default_visible != 0, SafeStr(p.description) });
            }
            for (size_t k = 0; k < d->input_count && d->input_ports; ++k) {
                const auto& p = d->input_ports[k];
                spec.inputs.push_back({
                    SafeStr(p.port_id), SafeStr(p.display_name), p.data_type,
                    SafeStr(p.custom_type_name), p.custom_type_version,
                    p.is_required != 0, p.is_required != 0,
                    RpaValueToDefaultJson(p.default_value), SafeStr(p.description)
                });
            }
            for (size_t k = 0; k < d->output_count && d->output_ports; ++k) {
                const auto& p = d->output_ports[k];
                spec.outputs.push_back({
                    SafeStr(p.port_id), SafeStr(p.display_name), p.data_type,
                    SafeStr(p.custom_type_name), p.custom_type_version,
                    false, p.default_visible != 0,
                    "", SafeStr(p.description)
                });
            }
            for (size_t k = 0; k < d->config_param_count && d->config_params; ++k) {
                const auto& cp = d->config_params[k];
                spec.config_params.push_back({
                    SafeStr(cp.param_id), SafeStr(cp.display_name), cp.data_type,
                    cp.is_required != 0, cp.bindable_as_input != 0,
                    RpaValueToDefaultJson(cp.default_value),
                    SafeStr(cp.constraints_json), SafeStr(cp.description)
                });
            }

            index_by_id_[spec.module_id] = specs_.size();
            specs_.push_back(std::move(spec));
        }
    }

    /* 3. 掃描 modules/*.manifest.json 載入外部功能模塊中繼資料（啟動期零 DLL 載入） */
    if (!modules_dir_utf8.empty()) {
        auto mod_files = rpa::ListFilesWithSuffixUtf8(modules_dir_utf8, ".manifest.json");
        for (const auto& path : mod_files) {
            std::string content;
            if (!rpa::ReadFileUtf8(path, content)) continue;
            rpa::JsonValue root;
            rpa::JsonError jerr;
            if (!rpa::ParseJson(content, root, jerr) || !root.IsObject()) continue;

            const auto* kind_v = root.Find("kind");
            const auto* id_v   = root.Find("module_id");
            const auto* dll_v  = root.Find("dll_file");
            if (!kind_v || !id_v || !dll_v ||
                !kind_v->IsString() || kind_v->AsString() != "module" ||
                !id_v->IsString() || !dll_v->IsString()) {
                continue;
            }

            NodeSpec spec;
            spec.module_id = id_v->AsString();
            if (const auto* v = root.Find("display_name"); v && v->IsString()) spec.display_name = v->AsString();
            if (const auto* v = root.Find("category");     v && v->IsString()) spec.category     = v->AsString();
            if (const auto* v = root.Find("version");      v && v->IsString()) spec.version      = v->AsString();
            if (const auto* v = root.Find("description");  v && v->IsString()) spec.description  = v->AsString();
            if (const auto* v = root.Find("node_kind");    v && v->IsString()) spec.node_kind    = ParseNodeKindName(v->AsString());
            spec.is_builtin = false;
            spec.dll_path   = DirPrefixOf(path) + dll_v->AsString();
            if (auto uit = ui_map.find(spec.module_id); uit != ui_map.end()) {
                spec.ui_dll_path = uit->second;
            }

            if (const auto* arr = root.Find("exec_in_ports"); arr && arr->IsArray()) {
                for (const auto& item : arr->AsArray()) {
                    ExecPortSpec ep;
                    if (const auto* v = item.Find("exec_port_id"); v && v->IsString()) ep.exec_port_id = v->AsString();
                    if (const auto* v = item.Find("display_name"); v && v->IsString()) ep.display_name = v->AsString();
                    if (const auto* v = item.Find("is_default_visible"); v && v->IsBool()) ep.is_default_visible = v->AsBool();
                    if (const auto* v = item.Find("description"); v && v->IsString()) ep.description = v->AsString();
                    spec.exec_in.push_back(std::move(ep));
                }
            }
            if (const auto* arr = root.Find("exec_out_ports"); arr && arr->IsArray()) {
                for (const auto& item : arr->AsArray()) {
                    ExecPortSpec ep;
                    if (const auto* v = item.Find("exec_port_id"); v && v->IsString()) ep.exec_port_id = v->AsString();
                    if (const auto* v = item.Find("display_name"); v && v->IsString()) ep.display_name = v->AsString();
                    if (const auto* v = item.Find("is_default_visible"); v && v->IsBool()) ep.is_default_visible = v->AsBool();
                    if (const auto* v = item.Find("description"); v && v->IsString()) ep.description = v->AsString();
                    spec.exec_out.push_back(std::move(ep));
                }
            }
            if (const auto* arr = root.Find("input_ports"); arr && arr->IsArray()) {
                for (const auto& item : arr->AsArray()) {
                    PortSpec p;
                    if (const auto* v = item.Find("port_id"); v && v->IsString()) p.port_id = v->AsString();
                    if (const auto* v = item.Find("display_name"); v && v->IsString()) p.display_name = v->AsString();
                    if (const auto* v = item.Find("data_type"); v && v->IsString()) p.data_type = ParseDataTypeName(v->AsString());
                    if (const auto* v = item.Find("custom_type_name"); v && v->IsString()) p.custom_type_name = v->AsString();
                    if (const auto* v = item.Find("custom_type_version"); v && v->IsInt64()) p.custom_type_version = static_cast<uint32_t>(v->AsInt64());
                    if (const auto* v = item.Find("is_required"); v && v->IsBool()) p.is_required = v->AsBool();
                    p.default_visible = p.is_required;
                    if (const auto* v = item.Find("default_value")) p.default_value_json = rpa::SerializeJson(*v, false);
                    if (const auto* v = item.Find("description"); v && v->IsString()) p.description = v->AsString();
                    spec.inputs.push_back(std::move(p));
                }
            }
            if (const auto* arr = root.Find("output_ports"); arr && arr->IsArray()) {
                for (const auto& item : arr->AsArray()) {
                    PortSpec p;
                    if (const auto* v = item.Find("port_id"); v && v->IsString()) p.port_id = v->AsString();
                    if (const auto* v = item.Find("display_name"); v && v->IsString()) p.display_name = v->AsString();
                    if (const auto* v = item.Find("data_type"); v && v->IsString()) p.data_type = ParseDataTypeName(v->AsString());
                    if (const auto* v = item.Find("custom_type_name"); v && v->IsString()) p.custom_type_name = v->AsString();
                    if (const auto* v = item.Find("custom_type_version"); v && v->IsInt64()) p.custom_type_version = static_cast<uint32_t>(v->AsInt64());
                    if (const auto* v = item.Find("default_visible"); v && v->IsBool()) p.default_visible = v->AsBool();
                    if (const auto* v = item.Find("description"); v && v->IsString()) p.description = v->AsString();
                    spec.outputs.push_back(std::move(p));
                }
            }
            if (const auto* arr = root.Find("config_params"); arr && arr->IsArray()) {
                for (const auto& item : arr->AsArray()) {
                    ConfigParamSpec cp;
                    if (const auto* v = item.Find("param_id"); v && v->IsString()) cp.param_id = v->AsString();
                    if (const auto* v = item.Find("display_name"); v && v->IsString()) cp.display_name = v->AsString();
                    if (const auto* v = item.Find("data_type"); v && v->IsString()) cp.data_type = ParseDataTypeName(v->AsString());
                    if (const auto* v = item.Find("is_required"); v && v->IsBool()) cp.is_required = v->AsBool();
                    if (const auto* v = item.Find("bindable_as_input"); v && v->IsBool()) cp.bindable_as_input = v->AsBool();
                    if (const auto* v = item.Find("default_value")) cp.default_value_json = rpa::SerializeJson(*v, false);
                    if (const auto* v = item.Find("constraints")) cp.constraints_json = rpa::SerializeJson(*v, false);
                    if (const auto* v = item.Find("description"); v && v->IsString()) cp.description = v->AsString();
                    spec.config_params.push_back(std::move(cp));
                }
            }

            index_by_id_[spec.module_id] = specs_.size();
            specs_.push_back(std::move(spec));
        }
    }

    return true;
}

const NodeSpec* NodeCatalog::Find(const std::string& module_id) const noexcept {
    auto it = index_by_id_.find(module_id);
    if (it == index_by_id_.end()) return nullptr;
    return &specs_[it->second];
}

} /* namespace rpa::studio */
