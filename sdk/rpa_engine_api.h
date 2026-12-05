#ifndef RPA_ENGINE_API_H
#define RPA_ENGINE_API_H

/*
 * rpa_engine_api.h — Workflow Engine DLL 對外統一純 C ABI 契約
 *
 * 規範依據：docs/ARCHITECTURE.md (v1.1) 第 6、9、10、11、12、13 節
 * 1. Engine 完全獨立於 Studio UI 與 Module UI DLL。
 * 2. 內建流程控制節點透過 RpaEngine_GetBuiltinDescriptors 以統一 RpaModuleDescriptor 提供給 Studio。
 * 3. 任何外部 C/C++ 或支援 C ABI 的應用程式皆可直接載入 WorkflowEngine.dll 執行工作流。
 */

#include "rpa_module_api.h"

RPA_EXTERN_C_BEGIN

typedef void* RpaEngineHandle;
typedef void* RpaWorkflowHandle;
typedef void* RpaSessionHandle;

/* 執行工作階段狀態 */
typedef enum RpaSessionState {
    RPA_SESSION_CREATED    = 0,
    RPA_SESSION_RUNNING    = 1,
    RPA_SESSION_CANCELLING = 2,
    RPA_SESSION_SUCCEEDED  = 3,
    RPA_SESSION_FAILED     = 4,
    RPA_SESSION_CANCELLED  = 5,
    RPA_SESSION_TIMED_OUT  = 6,
    RPA_SESSION_TAINTED    = 7  /* 遭遇 SEH 等不可恢復異常，應引導安全重啟 */
} RpaSessionState;

/* 節點執行事件類型 */
typedef enum RpaEngineEventType {
    RPA_EVENT_SESSION_STARTED  = 0,
    RPA_EVENT_SESSION_FINISHED = 1,
    RPA_EVENT_NODE_STARTED     = 2,
    RPA_EVENT_NODE_FINISHED    = 3,
    RPA_EVENT_LOG              = 4
} RpaEngineEventType;

typedef struct RpaEngineEvent {
    uint32_t    struct_size; /* 由 Engine 初始化為 sizeof(RpaEngineEvent) */
    int32_t     event_type;  /* 對應 RpaEngineEventType */
    int32_t     state;       /* 對應 RpaSessionState 或節點狀態 */
    RpaStatus   status;      /* 對應 RpaStatus */
    const char* node_id;     /* 若為節點事件則填寫 node_id */
    const char* message;     /* UTF-8 訊息或日誌內容 */
} RpaEngineEvent;

typedef void (RPA_CALL *RpaEngineEventCallback)(
    void*                 user_data,
    const RpaEngineEvent* ev
);

/* 引擎建立組態 */
typedef struct RpaEngineConfig {
    uint32_t       struct_size;         /* 呼叫端須初始化為 sizeof(RpaEngineConfig) */
    const char*    modules_dir_utf8;    /* 功能模塊目錄路徑 */
    uint8_t        strict_version_check;/* 0: 同 Major 向下相容 (預設), 1: 嚴格版本鎖定 */
    uint8_t        enable_seh_guard;    /* 1: 啟用 Windows SEH 診斷防護（不代表可恢復執行） */
    uint8_t        reserved[2];
    RpaLogCallback log_fn;              /* 選填：全域日誌回呼 */
    void*          log_ctx;
} RpaEngineConfig;

/* 單次工作流執行選項 */
typedef struct RpaRunOptions {
    uint32_t               struct_size;        /* 呼叫端須初始化為 sizeof(RpaRunOptions) */
    uint32_t               default_timeout_ms; /* 0 代表無預設逾時 */
    uint8_t                run_async;          /* 1: 於背景工作執行緒啟動, 0: 同步執行 */
    uint8_t                reserved[3];
    RpaEngineEventCallback event_cb;           /* 選填：狀態與節點執行事件回呼 */
    void*                  event_user_data;
} RpaRunOptions;

/* 引擎生命週期 */
RPA_EXPORT RpaStatus RPA_CALL RpaEngine_Create(
    const RpaEngineConfig* config,
    RpaEngineHandle*       out_engine
);

RPA_EXPORT void RPA_CALL RpaEngine_Destroy(RpaEngineHandle engine);

/* 查詢 Engine 內建流程控制節點的統一自描述清單（供 Studio 動態生成，禁止硬編碼） */
RPA_EXPORT RpaStatus RPA_CALL RpaEngine_GetBuiltinDescriptors(
    const RpaModuleDescriptor* const** out_descriptors,
    size_t*                            out_count
);

/* 載入、驗證與卸載工作流 */
RPA_EXPORT RpaStatus RPA_CALL RpaEngine_LoadWorkflowFile(
    RpaEngineHandle    engine,
    const char*        workflow_path_utf8,
    RpaWorkflowHandle* out_workflow,
    RpaErrorInfo*      out_err
);

RPA_EXPORT RpaStatus RPA_CALL RpaEngine_LoadWorkflowJson(
    RpaEngineHandle    engine,
    const char*        workflow_json_utf8,
    size_t             json_len,
    RpaWorkflowHandle* out_workflow,
    RpaErrorInfo*      out_err
);

RPA_EXPORT void RPA_CALL RpaEngine_UnloadWorkflow(RpaWorkflowHandle workflow);

/* 工作流執行、等待、協作式中止與狀態查詢 */
RPA_EXPORT RpaStatus RPA_CALL RpaEngine_Start(
    RpaEngineHandle     engine,
    RpaWorkflowHandle   workflow,
    const RpaRunOptions* options,
    RpaSessionHandle*   out_session,
    RpaErrorInfo*       out_err
);

RPA_EXPORT RpaStatus RPA_CALL RpaEngine_Wait(
    RpaSessionHandle session,
    uint32_t         timeout_ms
);

RPA_EXPORT RpaStatus RPA_CALL RpaEngine_Cancel(RpaSessionHandle session);

RPA_EXPORT RpaStatus RPA_CALL RpaEngine_GetSessionState(
    RpaSessionHandle session,
    int32_t*         out_state, /* 對應 RpaSessionState */
    RpaErrorInfo*    out_err
);

RPA_EXPORT void RPA_CALL RpaEngine_DestroySession(RpaSessionHandle session);

RPA_EXTERN_C_END

#endif /* RPA_ENGINE_API_H */
