#ifndef RPA_STUDIO_PROPERTY_INSPECTOR_H
#define RPA_STUDIO_PROPERTY_INSPECTOR_H

/*
 * property_inspector.h — Studio 右側屬性檢視器（「節點/備註屬性」與「工作流變數」）
 *
 * 嚴格遵守 Q1 決策：
 * - 僅編輯未連線輸入端口之 input_defaults
 * - 僅編輯 Engine 內建控制節點（spec.is_builtin）之 config_params
 * - 外部功能模塊之專屬 config 一律交由 Module UI DLL（僅唯讀摘要 + 「開啟設定…」按鈕）
 */

#include "studio_document.h"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

#include <functional>
#include <string>
#include <vector>

namespace rpa::studio {

struct NodeExecTelemetry {
    int         state       = 0; /* 0:Idle, 1:Running, 2:Succeeded, 3:Failed */
    int64_t     duration_ms = -1;
    std::string error_msg;
};

class PropertyInspector {
public:
    using VoidCallback       = std::function<void()>;
    using OpenModuleUiCb     = std::function<void(const std::string& node_id)>;
    using BeforeMutateCb     = std::function<void()>;

    PropertyInspector(StudioDocument* doc, const NodeCatalog* catalog);
    ~PropertyInspector();

    bool Create(HWND parent, HINSTANCE hInst, int x, int y, int w, int h);
    void Resize(int x, int y, int w, int h);
    void Refresh();
    HWND Handle() const noexcept { return hwnd_; }

    void SetSelectedNode(const std::string& node_id);
    void SetSelectedNote(const std::string& note_id);
    void SetReadOnly(bool ro);
    void SwitchTab(bool show_variables);
    bool IsShowingVariables() const noexcept { return show_variables_; }

    void SetNodeTelemetry(const std::string& node_id, const NodeExecTelemetry& tel);
    void ClearAllTelemetry();

    void SetChangedCallback(VoidCallback cb)       { on_changed_       = std::move(cb); }
    void SetOpenModuleUiCallback(OpenModuleUiCb cb) { on_open_mod_ui_   = std::move(cb); }
    void SetBeforeMutateCallback(BeforeMutateCb cb) { on_before_mutate_ = std::move(cb); }

private:
    enum class FieldKind {
        None = 0,
        TabNode,
        TabVars,
        OpenModUiBtn,
        BuiltinParamEdit,
        BuiltinParamCombo,
        InputDefaultEdit,
        InputDefaultBool,
        OptionalInToggle,
        OptionalOutToggle,
        NoteTitleEdit,
        NoteTextEdit,
        NoteColorCycle,
        VarNameEdit,
        VarTypeCombo,
        VarDefaultEdit,
        VarDeleteBtn,
        VarAddBtn
    };

    struct CtrlBinding {
        HWND        ctrl      = nullptr;
        UINT        id        = 0;
        FieldKind   kind      = FieldKind::None;
        std::string key;
        size_t      index     = 0;
        uint32_t    data_type = RPA_TYPE_STRING;
        bool        is_primary = false;
        bool        is_danger  = false;
    };

    struct StaticLabel {
        RECT         rect{};
        std::wstring text;
        bool         is_section = false;
        bool         is_muted   = false;
        bool         is_error   = false;
    };

    static LRESULT CALLBACK WndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam);
    LRESULT HandleMessage(UINT msg, WPARAM wParam, LPARAM lParam);

    void RebuildControls();
    void ClearDynamicControls();
    void UpdateFonts();
    void Paint(HDC hdc);
    void ApplyScroll(int delta_px);

    StudioDocument*   doc_     = nullptr;
    const NodeCatalog* catalog_ = nullptr;
    HWND              hwnd_    = nullptr;
    HINSTANCE         hinst_   = nullptr;
    UINT              dpi_     = 96;

    HFONT             font_ui_    = nullptr;
    HFONT             font_bold_  = nullptr;
    HFONT             font_mono_  = nullptr;
    HBRUSH            br_panel_   = nullptr;
    HBRUSH            br_input_   = nullptr;

    std::string       selected_node_id_;
    std::string       selected_note_id_;
    bool              show_variables_ = false;
    bool              read_only_      = false;
    int               scroll_y_       = 0;
    int               content_h_      = 0;
    bool              rebuilding_     = false;

    std::vector<CtrlBinding> bindings_;
    std::vector<StaticLabel> labels_;
    std::unordered_map<std::string, NodeExecTelemetry> telemetry_;

    VoidCallback      on_changed_;
    OpenModuleUiCb    on_open_mod_ui_;
    BeforeMutateCb    on_before_mutate_;
};

} /* namespace rpa::studio */

#endif /* RPA_STUDIO_PROPERTY_INSPECTOR_H */
