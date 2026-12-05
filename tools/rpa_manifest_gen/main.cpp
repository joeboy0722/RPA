/*
 * rpa_manifest_gen — 建置期 Sidecar Manifest 產生工具
 *
 * 用法：
 *   rpa_manifest_gen.exe <module_dll_path> <output_manifest_path>
 *   rpa_manifest_gen.exe --ui <module_ui_dll_path> <output_manifest_path>
 *
 * 本工具會安全載入目標 DLL，透過純 C ABI 查詢自描述資訊，
 * 並輸出對應的 UTF-8 .manifest.json，確保單一真相來源。
 */

#include "rpa_abi.h"
#include "rpa_module_api.h"
#include "rpa_module_ui_api.h"
#include "rpa_json.h"
#include "rpa_os_utils.h"

#include <cstdio>
#include <cstring>
#include <string>

namespace {

const char* SafeStr(const char* s) {
    return s ? s : "";
}

const char* DataTypeToString(uint32_t dt) {
    switch (dt) {
        case RPA_TYPE_NULL:          return "Null";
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
        case RPA_TYPE_ANY:           return "Any";
        default:                     return "Unknown";
    }
}

const char* NodeKindToString(int32_t kind) {
    switch (kind) {
        case RPA_NODE_ACTION:       return "Action";
        case RPA_NODE_PURE:         return "Pure";
        case RPA_NODE_CONTROL_FLOW: return "ControlFlow";
        default:                    return "Action";
    }
}

rpa::JsonValue RpaValueToJson(const RpaValue& v) {
    switch (v.type_id) {
        case RPA_TYPE_NULL:
            return rpa::JsonValue(nullptr);
        case RPA_TYPE_BOOL:
            return rpa::JsonValue(v.data.as_bool != 0);
        case RPA_TYPE_INT64:
            return rpa::JsonValue(v.data.as_int);
        case RPA_TYPE_FLOAT64:
            return rpa::JsonValue(v.data.as_float);
        case RPA_TYPE_STRING:
            if (v.data.as_string.data && v.data.as_string.length > 0) {
                return rpa::JsonValue(std::string(v.data.as_string.data, v.data.as_string.length));
            }
            return rpa::JsonValue("");
        case RPA_TYPE_POINT: {
            rpa::JsonValue obj = rpa::JsonValue::MakeObject();
            obj.Set("x", static_cast<int64_t>(v.data.as_point.x));
            obj.Set("y", static_cast<int64_t>(v.data.as_point.y));
            return obj;
        }
        case RPA_TYPE_RECT: {
            rpa::JsonValue obj = rpa::JsonValue::MakeObject();
            obj.Set("x", static_cast<int64_t>(v.data.as_rect.x));
            obj.Set("y", static_cast<int64_t>(v.data.as_rect.y));
            obj.Set("width", static_cast<int64_t>(v.data.as_rect.width));
            obj.Set("height", static_cast<int64_t>(v.data.as_rect.height));
            return obj;
        }
        default:
            return rpa::JsonValue(nullptr);
    }
}

int GenerateModuleManifest(const char* dll_path, const char* out_path) {
    rpa::SafeLibrary lib;
    std::string err;
    if (!lib.Load(dll_path, &err)) {
        std::fprintf(stderr, "[rpa_manifest_gen] 無法載入模塊 DLL '%s': %s\n", dll_path, err.c_str());
        return 1;
    }

    auto query_fn = lib.GetSymbol<PFN_RpaModule_QueryInterface>(RPA_MODULE_QUERY_INTERFACE_SYMBOL);
    if (!query_fn) {
        std::fprintf(stderr, "[rpa_manifest_gen] DLL '%s' 未匯出 '%s'\n", dll_path, RPA_MODULE_QUERY_INTERFACE_SYMBOL);
        return 1;
    }

    RpaModuleVTable vtable{};
    vtable.struct_size = sizeof(RpaModuleVTable);
    RpaStatus st = query_fn(RPA_ABI_VERSION_CURRENT, &vtable);
    if (st != RPA_OK || !vtable.get_descriptor) {
        std::fprintf(stderr, "[rpa_manifest_gen] QueryInterface 失敗 (status=%d)\n", st);
        return 1;
    }

    const RpaModuleDescriptor* desc = nullptr;
    st = vtable.get_descriptor(&desc);
    if (st != RPA_OK || !desc) {
        std::fprintf(stderr, "[rpa_manifest_gen] get_descriptor 失敗 (status=%d)\n", st);
        return 1;
    }

    rpa::JsonValue root = rpa::JsonValue::MakeObject();
    root.Set("manifest_version", "1.0");
    root.Set("kind", "module");
    root.Set("dll_file", rpa::GetFileNameUtf8(dll_path));
    root.Set("abi_version", static_cast<int64_t>(vtable.abi_version));
    root.Set("module_id", SafeStr(desc->module_id));
    root.Set("display_name", SafeStr(desc->display_name));
    root.Set("category", SafeStr(desc->category));

    std::string ver_str = std::to_string(desc->version.major) + "." +
                          std::to_string(desc->version.minor) + "." +
                          std::to_string(desc->version.patch);
    root.Set("version", ver_str);
    root.Set("description", SafeStr(desc->description));
    root.Set("node_kind", NodeKindToString(desc->node_kind));
    root.Set("capabilities", static_cast<int64_t>(desc->capabilities));
    if (desc->ui_module_hint && desc->ui_module_hint[0] != '\0') {
        root.Set("ui_module_hint", desc->ui_module_hint);
    }

    /* 控制流輸入端口 */
    rpa::JsonValue exec_in = rpa::JsonValue::MakeArray();
    for (size_t i = 0; i < desc->exec_in_count && desc->exec_in_ports; ++i) {
        const auto& p = desc->exec_in_ports[i];
        rpa::JsonValue item = rpa::JsonValue::MakeObject();
        item.Set("exec_port_id", SafeStr(p.exec_port_id));
        item.Set("display_name", SafeStr(p.display_name));
        item.Set("is_default_visible", p.is_default_visible != 0);
        item.Set("description", SafeStr(p.description));
        exec_in.PushBack(std::move(item));
    }
    root.Set("exec_in_ports", std::move(exec_in));

    /* 控制流輸出端口 */
    rpa::JsonValue exec_out = rpa::JsonValue::MakeArray();
    for (size_t i = 0; i < desc->exec_out_count && desc->exec_out_ports; ++i) {
        const auto& p = desc->exec_out_ports[i];
        rpa::JsonValue item = rpa::JsonValue::MakeObject();
        item.Set("exec_port_id", SafeStr(p.exec_port_id));
        item.Set("display_name", SafeStr(p.display_name));
        item.Set("is_default_visible", p.is_default_visible != 0);
        item.Set("description", SafeStr(p.description));
        exec_out.PushBack(std::move(item));
    }
    root.Set("exec_out_ports", std::move(exec_out));

    /* 資料輸入端口 */
    rpa::JsonValue inputs = rpa::JsonValue::MakeArray();
    for (size_t i = 0; i < desc->input_count && desc->input_ports; ++i) {
        const auto& p = desc->input_ports[i];
        rpa::JsonValue item = rpa::JsonValue::MakeObject();
        item.Set("port_id", SafeStr(p.port_id));
        item.Set("display_name", SafeStr(p.display_name));
        item.Set("data_type", DataTypeToString(p.data_type));
        if (p.data_type == RPA_TYPE_CUSTOM) {
            item.Set("custom_type_name", SafeStr(p.custom_type_name));
            item.Set("custom_type_version", static_cast<int64_t>(p.custom_type_version));
        }
        item.Set("is_required", p.is_required != 0);
        item.Set("default_value", RpaValueToJson(p.default_value));
        item.Set("description", SafeStr(p.description));
        inputs.PushBack(std::move(item));
    }
    root.Set("input_ports", std::move(inputs));

    /* 資料輸出端口 */
    rpa::JsonValue outputs = rpa::JsonValue::MakeArray();
    for (size_t i = 0; i < desc->output_count && desc->output_ports; ++i) {
        const auto& p = desc->output_ports[i];
        rpa::JsonValue item = rpa::JsonValue::MakeObject();
        item.Set("port_id", SafeStr(p.port_id));
        item.Set("display_name", SafeStr(p.display_name));
        item.Set("data_type", DataTypeToString(p.data_type));
        if (p.data_type == RPA_TYPE_CUSTOM) {
            item.Set("custom_type_name", SafeStr(p.custom_type_name));
            item.Set("custom_type_version", static_cast<int64_t>(p.custom_type_version));
        }
        item.Set("default_visible", p.default_visible != 0);
        item.Set("description", SafeStr(p.description));
        outputs.PushBack(std::move(item));
    }
    root.Set("output_ports", std::move(outputs));

    /* 可設定參數 */
    rpa::JsonValue params = rpa::JsonValue::MakeArray();
    for (size_t i = 0; i < desc->config_param_count && desc->config_params; ++i) {
        const auto& c = desc->config_params[i];
        rpa::JsonValue item = rpa::JsonValue::MakeObject();
        item.Set("param_id", SafeStr(c.param_id));
        item.Set("display_name", SafeStr(c.display_name));
        item.Set("data_type", DataTypeToString(c.data_type));
        item.Set("is_required", c.is_required != 0);
        item.Set("bindable_as_input", c.bindable_as_input != 0);
        item.Set("default_value", RpaValueToJson(c.default_value));
        if (c.constraints_json && c.constraints_json[0] != '\0') {
            rpa::JsonValue cj;
            rpa::JsonError jerr;
            if (rpa::ParseJson(c.constraints_json, cj, jerr)) {
                item.Set("constraints", std::move(cj));
            }
        }
        item.Set("description", SafeStr(c.description));
        params.PushBack(std::move(item));
    }
    root.Set("config_params", std::move(params));

    if (desc->extra_json && desc->extra_json[0] != '\0') {
        rpa::JsonValue ej;
        rpa::JsonError jerr;
        if (rpa::ParseJson(desc->extra_json, ej, jerr)) {
            root.Set("extra", std::move(ej));
        }
    }

    std::string serialized = rpa::SerializeJson(root, true, 2);
    serialized.push_back('\n');

    if (!rpa::WriteFileUtf8(out_path, serialized, &err)) {
        std::fprintf(stderr, "[rpa_manifest_gen] 寫入 Manifest '%s' 失敗: %s\n", out_path, err.c_str());
        return 1;
    }

    return 0;
}

int GenerateUiManifest(const char* dll_path, const char* out_path) {
    rpa::SafeLibrary lib;
    std::string err;
    if (!lib.Load(dll_path, &err)) {
        std::fprintf(stderr, "[rpa_manifest_gen] 無法載入 UI DLL '%s': %s\n", dll_path, err.c_str());
        return 1;
    }

    auto query_fn = lib.GetSymbol<PFN_RpaModuleUi_QueryInterface>(RPA_MODULE_UI_QUERY_INTERFACE_SYMBOL);
    if (!query_fn) {
        std::fprintf(stderr, "[rpa_manifest_gen] UI DLL '%s' 未匯出 '%s'\n", dll_path, RPA_MODULE_UI_QUERY_INTERFACE_SYMBOL);
        return 1;
    }

    RpaModuleUiVTable vtable{};
    vtable.struct_size = sizeof(RpaModuleUiVTable);
    RpaStatus st = query_fn(RPA_ABI_VERSION_CURRENT, &vtable);
    if (st != RPA_OK || !vtable.get_target_module_id) {
        std::fprintf(stderr, "[rpa_manifest_gen] UI QueryInterface 失敗 (status=%d)\n", st);
        return 1;
    }

    const char* target_id = vtable.get_target_module_id();

    rpa::JsonValue root = rpa::JsonValue::MakeObject();
    root.Set("manifest_version", "1.0");
    root.Set("kind", "module_ui");
    root.Set("dll_file", rpa::GetFileNameUtf8(dll_path));
    root.Set("abi_version", static_cast<int64_t>(vtable.abi_version));
    root.Set("target_module_id", SafeStr(target_id));

    std::string serialized = rpa::SerializeJson(root, true, 2);
    serialized.push_back('\n');

    if (!rpa::WriteFileUtf8(out_path, serialized, &err)) {
        std::fprintf(stderr, "[rpa_manifest_gen] 寫入 UI Manifest '%s' 失敗: %s\n", out_path, err.c_str());
        return 1;
    }

    return 0;
}

} /* namespace */

int main(int argc, char** argv) {
    if (argc == 3) {
        return GenerateModuleManifest(argv[1], argv[2]);
    }
    if (argc == 4 && std::strcmp(argv[1], "--ui") == 0) {
        return GenerateUiManifest(argv[2], argv[3]);
    }

    std::fprintf(stderr,
        "用法:\n"
        "  rpa_manifest_gen <module_dll_path> <output_manifest_path>\n"
        "  rpa_manifest_gen --ui <module_ui_dll_path> <output_manifest_path>\n"
    );
    return 2;
}
