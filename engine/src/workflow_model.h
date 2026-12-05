#ifndef RPA_ENGINE_WORKFLOW_MODEL_H
#define RPA_ENGINE_WORKFLOW_MODEL_H

/*
 * workflow_model.h — 工作流記憶體模型與跨生命週期 OwnedValue 容器
 *
 * 規範依據：docs/ARCHITECTURE.md (v1.1) 第 4、5、8、9 節
 */

#include "module_registry.h"
#include "rpa_json.h"

#include <string>
#include <unordered_map>
#include <vector>

namespace rpa::engine {

/*
 * OwnedValue — 安全持有跨節點/變數生命週期的 RpaValue
 * - String 以 std::string 深拷貝保存。
 * - Image / Custom (若支援 add_ref) 於持有時自動呼叫 add_ref，銷毀時呼叫 release。
 */
class OwnedValue {
public:
    OwnedValue() = default;
    ~OwnedValue();

    OwnedValue(const OwnedValue& other);
    OwnedValue& operator=(const OwnedValue& other);
    OwnedValue(OwnedValue&& other) noexcept;
    OwnedValue& operator=(OwnedValue&& other) noexcept;

    void Clear() noexcept;
    bool AssignFromView(const RpaValue& view);
    RpaValue AsRpaValue() const noexcept;
    bool IsUnset() const noexcept { return val_.type_id == RPA_TYPE_NULL; }

private:
    RpaValue    val_{};
    std::string str_storage_;
};

struct VariableDef {
    std::string name;
    uint32_t    data_type = RPA_TYPE_NULL;
    OwnedValue  default_value;
};

struct NodeDef {
    std::string                node_id;
    std::string                module_id;
    RpaSemVer                  required_version{};
    bool                       has_required_version = false;
    std::string                config_json;
    std::unordered_map<std::string, OwnedValue> input_defaults;

    bool                       is_builtin = false;
    const RpaModuleDescriptor* descriptor = nullptr;
    LoadedModule*              loaded_mod = nullptr;
};

struct FlowEdge {
    std::string from_node;
    std::string from_exec_port;
    std::string to_node;
    std::string to_exec_port;
};

struct DataEdge {
    std::string from_node;
    std::string from_port;
    std::string to_node;
    std::string to_port;
};

struct WorkflowModel {
    ModuleRegistry*                             registry = nullptr;
    std::string                                 name;
    std::vector<VariableDef>                    variables;
    std::vector<NodeDef>                        nodes;
    std::vector<FlowEdge>                       flow_edges;
    std::vector<DataEdge>                       data_edges;
    std::unordered_map<std::string, size_t>     node_index_by_id;
    std::vector<std::string>                    acquired_module_ids;
    size_t                                      start_node_index = static_cast<size_t>(-1);

    ~WorkflowModel();
};

RpaStatus ParseAndValidateWorkflow(
    const std::string& json_utf8,
    ModuleRegistry*    registry,
    bool               strict_version_check,
    WorkflowModel**    out_workflow,
    std::string*       out_err
);

uint32_t DataTypeFromName(const std::string& name);
bool     JsonToOwnedValue(const JsonValue& jv, uint32_t data_type, OwnedValue& out_val);

} /* namespace rpa::engine */

#endif /* RPA_ENGINE_WORKFLOW_MODEL_H */
