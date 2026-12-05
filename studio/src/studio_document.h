#ifndef RPA_STUDIO_DOCUMENT_H
#define RPA_STUDIO_DOCUMENT_H

/*
 * studio_document.h — Studio 工作流編輯文件模型與連線/端口顯示驗證
 *
 * 規範依據：docs/ARCHITECTURE.md (v1.1) 第 5、8、9 節
 * 1. 必須輸入/輸出端口預設顯示；非必須端口預設隱藏，透過右鍵選單或屬性面板勾選並存於 editor_layout。
 * 2. 端口顯示狀態與執行語意嚴格分離。
 * 3. 嚴格禁止跨型態隱式轉型與資料流循環依賴。
 */

#include "studio_catalog.h"
#include <set>
#include <string>
#include <vector>

namespace rpa::studio {

struct DocVariable {
    std::string name;
    std::string type_name = "Int64";
    std::string default_json = "0";
};

struct DocNode {
    std::string           node_id;
    std::string           module_id;
    std::string           module_version;
    std::string           config_json = "{}";
    std::string           input_defaults_json = "{}";
    float                 x = 100.0f;
    float                 y = 100.0f;
    std::set<std::string> visible_optional_inputs;
    std::set<std::string> visible_optional_outputs;
};

struct DocFlowEdge {
    std::string from_node;
    std::string from_exec_port;
    std::string to_node;
    std::string to_exec_port;
};

struct DocDataEdge {
    std::string from_node;
    std::string from_port;
    std::string to_node;
    std::string to_port;
};

/* 畫布群組備註框（僅存於 editor_layout，不影響執行語意） */
struct DocNote {
    std::string note_id;
    std::string title       = "備註";
    std::string text;
    float       x           = 100.0f;
    float       y           = 100.0f;
    float       width       = 260.0f;
    float       height      = 140.0f;
    int         color_index = 0;
};

class StudioDocument {
public:
    void Clear();

    std::string    AddNode(const NodeSpec& spec, float x, float y);
    bool           RemoveNode(const std::string& node_id);
    DocNode*       FindNode(const std::string& node_id);
    const DocNode* FindNode(const std::string& node_id) const;

    /* 備註框操作 */
    std::string    AddNote(const std::string& title, float x, float y, float w = 260.0f, float h = 140.0f, int color_index = 0);
    bool           RemoveNote(const std::string& note_id);
    DocNote*       FindNote(const std::string& note_id);
    const DocNote* FindNote(const std::string& note_id) const;

    /* 端口顯示規則：必須端口強制顯示；非必須端口依 visible_optional_* 決定 */
    std::vector<const PortSpec*> GetVisibleInputPorts(const DocNode& node, const NodeSpec& spec) const;
    std::vector<const PortSpec*> GetVisibleOutputPorts(const DocNode& node, const NodeSpec& spec) const;

    bool IsInputPortConnected(const std::string& node_id, const std::string& port_id) const;
    bool IsOutputPortConnected(const std::string& node_id, const std::string& port_id) const;
    bool IsExecPortConnected(const std::string& node_id, const std::string& exec_port_id, bool is_output) const;

    bool ToggleOptionalInput(const std::string& node_id, const std::string& port_id, std::string* out_err = nullptr);
    bool ToggleOptionalOutput(const std::string& node_id, const std::string& port_id, std::string* out_err = nullptr);

    /* 連線建立、刪除與驗證 */
    bool TryAddFlowEdge(
        const NodeCatalog& catalog,
        const std::string& from_node, const std::string& from_exec_port,
        const std::string& to_node,   const std::string& to_exec_port,
        std::string* out_err = nullptr
    );
    bool TryAddDataEdge(
        const NodeCatalog& catalog,
        const std::string& from_node, const std::string& from_port,
        const std::string& to_node,   const std::string& to_port,
        std::string* out_err = nullptr
    );
    bool RemoveFlowEdge(
        const std::string& from_node, const std::string& from_exec_port,
        const std::string& to_node,   const std::string& to_exec_port
    );
    bool RemoveDataEdge(
        const std::string& from_node, const std::string& from_port,
        const std::string& to_node,   const std::string& to_port
    );
    size_t DisconnectPort(const std::string& node_id, const std::string& port_id, bool is_exec, bool is_output);
    size_t DisconnectNode(const std::string& node_id);

    /* 檢查兩個資料端口型態是否相容 */
    static bool ArePortsTypeCompatible(const PortSpec& out_p, const PortSpec& in_p);

    /* input_defaults 讀寫輔助（依 ARCHITECTURE 8.2 {"port": {"type": "...", "value": ...}}） */
    std::string GetInputDefaultDisplayValue(const std::string& node_id, const std::string& port_id) const;
    bool        SetInputDefaultValue(const std::string& node_id, const PortSpec& port, const std::string& raw_value_utf8);
    void        ClearInputDefaultValue(const std::string& node_id, const std::string& port_id);

    /* 片段複製貼上 */
    std::string SerializeSelectionFragment(
        const std::set<std::string>& node_ids,
        const std::set<std::string>& note_ids
    ) const;
    bool PasteFragment(
        const std::string& fragment_json,
        const NodeCatalog& catalog,
        float offset_x,
        float offset_y,
        std::set<std::string>* out_new_node_ids = nullptr,
        std::set<std::string>* out_new_note_ids = nullptr
    );

    /* 工作流 JSON 序列化與反序列化 */
    std::string SerializeToJson(bool include_editor_layout = true) const;
    bool        LoadFromJson(const std::string& json_utf8, const NodeCatalog& catalog, std::string* out_err = nullptr);

    std::string              workflow_name = "未命名工作流";
    std::vector<DocVariable> variables;
    std::vector<DocNode>     nodes;
    std::vector<DocFlowEdge> flow_edges;
    std::vector<DocDataEdge> data_edges;
    std::vector<DocNote>     notes;
    float                    pan_x = 0.0f;
    float                    pan_y = 0.0f;
    float                    zoom  = 1.0f;

private:
    bool HasDataCycleIfAdded(const DocDataEdge& candidate) const;
    int  next_node_seq_ = 1;
    int  next_note_seq_ = 1;
};

} /* namespace rpa::studio */

#endif /* RPA_STUDIO_DOCUMENT_H */
