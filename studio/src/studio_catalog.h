#ifndef RPA_STUDIO_CATALOG_H
#define RPA_STUDIO_CATALOG_H

/*
 * studio_catalog.h — Studio 動態模塊與 UI 目錄掃描器
 *
 * 規範依據：docs/ARCHITECTURE.md (v1.1) 第 3、5、9、12 節
 * 嚴格禁止在 Studio 中硬編碼任何功能模塊或流程控制節點定義；
 * 所有節點中繼資料一律來自 RpaEngine_GetBuiltinDescriptors 與 *.manifest.json。
 */

#include "rpa_engine_api.h"
#include <string>
#include <unordered_map>
#include <vector>

namespace rpa::studio {

struct ExecPortSpec {
    std::string exec_port_id;
    std::string display_name;
    bool        is_default_visible = true;
    std::string description;
};

struct PortSpec {
    std::string port_id;
    std::string display_name;
    uint32_t    data_type           = RPA_TYPE_NULL;
    std::string custom_type_name;
    uint32_t    custom_type_version = 0;
    bool        is_required         = false;
    bool        default_visible     = true;
    std::string default_value_json;
    std::string description;
};

struct ConfigParamSpec {
    std::string param_id;
    std::string display_name;
    uint32_t    data_type           = RPA_TYPE_STRING;
    bool        is_required         = false;
    bool        bindable_as_input   = false;
    std::string default_value_json;
    std::string constraints_json;
    std::string description;
};

struct NodeSpec {
    std::string                  module_id;
    std::string                  display_name;
    std::string                  category;
    std::string                  version;
    std::string                  description;
    int32_t                      node_kind = RPA_NODE_ACTION;
    bool                         is_builtin = false;
    std::string                  dll_path;
    std::string                  ui_dll_path;
    std::vector<ExecPortSpec>    exec_in;
    std::vector<ExecPortSpec>    exec_out;
    std::vector<PortSpec>        inputs;
    std::vector<PortSpec>        outputs;
    std::vector<ConfigParamSpec> config_params;
};

class NodeCatalog {
public:
    bool Load(const std::string& modules_dir_utf8, const std::string& modules_ui_dir_utf8);

    const std::vector<NodeSpec>& Specs() const noexcept { return specs_; }
    const NodeSpec*              Find(const std::string& module_id) const noexcept;

private:
    std::vector<NodeSpec>                   specs_;
    std::unordered_map<std::string, size_t> index_by_id_;
};

} /* namespace rpa::studio */

#endif /* RPA_STUDIO_CATALOG_H */
