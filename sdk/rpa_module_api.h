#ifndef RPA_MODULE_API_H
#define RPA_MODULE_API_H

/*
 * rpa_module_api.h — 功能模塊 DLL 統一純 C ABI 契約與自描述規格
 *
 * 規範依據：docs/ARCHITECTURE.md (v1.1) 第 2、3、5、9、10、11 節
 * 1. 每個功能模塊 DLL 僅匯出 RpaModule_QueryInterface。
 * 2. 支援五類自描述中繼資料：基本資訊、控制流端口、輸入資料端口、輸出資料端口、設定參數。
 * 3. Engine 內建流程控制節點亦透過相同的 RpaModuleDescriptor 對外描述。
 */

#include "rpa_types.h"

RPA_EXTERN_C_BEGIN

#define RPA_MODULE_QUERY_INTERFACE_SYMBOL "RpaModule_QueryInterface"

typedef void* RpaModuleHandle;   /* 模塊全域上下文句柄 */
typedef void* RpaInstanceHandle; /* 單一節點實例句柄 */

/* 節點執行模型分類 */
typedef enum RpaNodeKind {
    RPA_NODE_ACTION       = 0, /* 具控制流端口的一般自動化動作節點 */
    RPA_NODE_PURE         = 1, /* 無控制流端口的純計算/轉換節點（按需拉取求值） */
    RPA_NODE_CONTROL_FLOW = 2  /* 流程控制節點（Start/End/If/Loop/Switch 等） */
} RpaNodeKind;

/* 模塊能力旗標 */
enum {
    RPA_CAP_NONE              = 0,
    RPA_CAP_SUPPORTS_CANCEL   = 1u << 0, /* 支援協作式中止 */
    RPA_CAP_STATELESS         = 1u << 1, /* 實例執行無跨次狀態依賴 */
    RPA_CAP_REQUIRES_STA_COM  = 1u << 2, /* 執行執行緒需初始化 STA COM */
    RPA_CAP_HAS_SIDE_EFFECTS  = 1u << 3  /* 對外部系統或 UI 產生副作用 */
};

/* 日誌等級 */
typedef enum RpaLogLevel {
    RPA_LOG_TRACE = 0,
    RPA_LOG_DEBUG = 1,
    RPA_LOG_INFO  = 2,
    RPA_LOG_WARN  = 3,
    RPA_LOG_ERROR = 4
} RpaLogLevel;

typedef void (RPA_CALL *RpaLogCallback)(
    void*       log_ctx,
    int32_t     level,       /* 對應 RpaLogLevel */
    const char* source,
    const char* message_utf8
);

/* 控制流端口描述 */
typedef struct RpaExecPortDescriptor {
    const char* exec_port_id;       /* 如 "in", "next", "true", "false", "on_error" */
    const char* display_name;       /* UTF-8 顯示名稱 */
    uint8_t     is_default_visible; /* 1: 預設顯示，0: 預設隱藏 */
    uint8_t     reserved[3];
    const char* description;        /* UTF-8 說明 */
} RpaExecPortDescriptor;

/* 輸入資料端口描述 */
typedef struct RpaInputPortDescriptor {
    const char* port_id;
    const char* display_name;
    uint32_t    data_type;           /* 對應 RpaDataType */
    const char* custom_type_name;    /* 若 data_type == RPA_TYPE_CUSTOM 時必填 */
    uint32_t    custom_type_version; /* 若 data_type == RPA_TYPE_CUSTOM 時必填 (RPA_MAKE_VERSION) */
    uint8_t     is_required;         /* 1: 必須輸入（預設顯示），0: 非必須（預設隱藏） */
    uint8_t     reserved[3];
    RpaValue    default_value;       /* 未連線且無覆寫時之預設值 */
    const char* description;
} RpaInputPortDescriptor;

/* 輸出資料端口描述 */
typedef struct RpaOutputPortDescriptor {
    const char* port_id;
    const char* display_name;
    uint32_t    data_type;           /* 對應 RpaDataType */
    const char* custom_type_name;    /* 若 data_type == RPA_TYPE_CUSTOM 時必填 */
    uint32_t    custom_type_version; /* 若 data_type == RPA_TYPE_CUSTOM 時必填 (RPA_MAKE_VERSION) */
    uint8_t     default_visible;     /* 1: 預設顯示，0: 預設隱藏 */
    uint8_t     reserved[3];
    const char* description;
} RpaOutputPortDescriptor;

/* 節點靜態組態參數描述 */
typedef struct RpaConfigParamDescriptor {
    const char* param_id;
    const char* display_name;
    uint32_t    data_type;          /* 對應 RpaDataType */
    uint8_t     is_required;
    uint8_t     bindable_as_input;  /* 是否允許以資料端口動態覆寫 */
    uint8_t     reserved[2];
    RpaValue    default_value;
    const char* constraints_json;   /* 選填：UTF-8 JSON（如 min/max/enum_options） */
    const char* description;
} RpaConfigParamDescriptor;

/* 模塊完整自描述結構（靜態唯讀，生命週期與所屬 DLL 相同） */
typedef struct RpaModuleDescriptor {
    uint32_t    struct_size;        /* 必須設為 sizeof(RpaModuleDescriptor) */
    const char* module_id;          /* 唯一識別碼，如 "core.mouse.click" */
    const char* display_name;       /* UTF-8 顯示名稱 */
    const char* category;           /* UTF-8 分類路徑，如 "輸入操控/滑鼠" */
    RpaSemVer   version;            /* 模塊功能語意版本 */
    const char* description;        /* UTF-8 功能描述 */
    int32_t     node_kind;          /* 對應 RpaNodeKind */
    uint32_t    capabilities;       /* 對應 RPA_CAP_* 位元旗標 */
    const char* ui_module_hint;     /* 選填：建議配對之 Module UI DLL 提示（模塊不得載入之） */

    const RpaExecPortDescriptor*   exec_in_ports;
    size_t                         exec_in_count;
    const RpaExecPortDescriptor*   exec_out_ports;
    size_t                         exec_out_count;

    const RpaInputPortDescriptor*  input_ports;
    size_t                         input_count;
    const RpaOutputPortDescriptor* output_ports;
    size_t                         output_count;

    const RpaConfigParamDescriptor* config_params;
    size_t                          config_param_count;

    const char* extra_json;         /* 選填：混合雙軌制擴充 JSON 字串 */
} RpaModuleDescriptor;

/* 模塊初始化時宿主提供的上下文 */
typedef struct RpaHostContext {
    uint32_t       struct_size;     /* 呼叫端須初始化為 sizeof(RpaHostContext) */
    uint32_t       host_abi_version;
    RpaLogCallback log_fn;          /* 選填：日誌回呼 */
    void*          log_ctx;
} RpaHostContext;

/* 單次執行時由 Engine/宿主傳入的上下文（含雙重中止信號） */
typedef struct RpaExecutionContext {
    uint32_t       struct_size;     /* 呼叫端須初始化為 sizeof(RpaExecutionContext) */
    void*          ctx;             /* 傳給以下回呼的上下文指標 */
    uint8_t (RPA_CALL *is_cancelled)(void* ctx);       /* 輪詢中止旗標：1 代表已取消 */
    void*   (RPA_CALL *get_cancel_event)(void* ctx);   /* 回傳 Windows HANDLE（手動重設 Event），可為 NULL */
    RpaLogCallback log_fn;          /* 選填：執行期日誌回呼 */
    void*          log_ctx;
} RpaExecutionContext;

/* 執行結果（決定後續控制流與結構化錯誤說明） */
typedef struct RpaExecResult {
    uint32_t     struct_size;       /* 呼叫端須初始化為 sizeof(RpaExecResult) */
    const char*  next_exec_port_id; /* 指向由模塊靜態字串或實例保存的 port_id；NULL 代表預設唯一出口 */
    RpaErrorInfo error_info;        /* 非 0 狀態時填寫 */
} RpaExecResult;

/* 功能模塊對外暴露的核心 VTable */
typedef struct RpaModuleVTable {
    uint32_t struct_size;           /* 呼叫端須初始化為 sizeof(RpaModuleVTable)；DLL 不得寫入超過此容量 */
    uint32_t abi_version;           /* 模塊實作之 ABI 版本 */

    /* 1. 自描述查詢（可在 module_init 前呼叫） */
    RpaStatus (RPA_CALL *get_descriptor)(const RpaModuleDescriptor** out_desc);

    /* 2. 模塊層級生命週期 */
    RpaStatus (RPA_CALL *module_init)(const RpaHostContext* host_ctx, RpaModuleHandle* out_mod);
    void      (RPA_CALL *module_shutdown)(RpaModuleHandle mod);

    /* 3. 節點實例層級生命週期 */
    RpaStatus (RPA_CALL *instance_create)(RpaModuleHandle mod, RpaInstanceHandle* out_inst);
    RpaStatus (RPA_CALL *instance_configure)(RpaInstanceHandle inst, const char* config_utf8, size_t config_len);
    RpaStatus (RPA_CALL *instance_validate)(RpaInstanceHandle inst, RpaErrorInfo* out_err);
    void      (RPA_CALL *instance_destroy)(RpaInstanceHandle inst);

    /* 4. 執行與協作式中止 */
    RpaStatus (RPA_CALL *instance_execute)(
        RpaInstanceHandle          inst,
        const RpaExecutionContext* exec_ctx,
        const RpaPortValueList*    inputs,
        RpaPortValueList*          outputs,
        RpaExecResult*             exec_result
    );
    RpaStatus (RPA_CALL *instance_cancel)(RpaInstanceHandle inst);

    /* 5. 釋放由本模塊配置之輸出容器與 1 份初始參考 */
    void      (RPA_CALL *release_outputs)(RpaInstanceHandle inst, RpaPortValueList* outputs);
} RpaModuleVTable;

/* 功能模塊 DLL 唯一匯出入口函式型別與宣告 */
typedef RpaStatus (RPA_CALL *PFN_RpaModule_QueryInterface)(
    uint32_t         requested_abi_version,
    RpaModuleVTable* out_vtable
);

RPA_EXPORT RpaStatus RPA_CALL RpaModule_QueryInterface(
    uint32_t         requested_abi_version,
    RpaModuleVTable* out_vtable
);

RPA_EXTERN_C_END

#endif /* RPA_MODULE_API_H */
