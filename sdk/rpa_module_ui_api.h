#ifndef RPA_MODULE_UI_API_H
#define RPA_MODULE_UI_API_H

/*
 * rpa_module_ui_api.h — 模塊 UI DLL 統一純 C ABI 契約
 *
 * 規範依據：docs/ARCHITECTURE.md (v1.1) 第 7 節
 * 1. 採獨立模態視窗（Modal Dialog），由各模塊自己的 UI DLL 管理其工具節點參數與測試。
 * 2. 不限於 Studio 呼叫，任何外部宿主應用程式皆可透過此統一介面開啟設定與測試視窗。
 * 3. 新設定 JSON 透過 RpaUiResultCallback 回呼傳回，記憶體由 UI DLL 配置並在回呼返回後立即釋放，
 *    呼叫端須於回呼內部自行深拷貝保存。
 */

#include "rpa_types.h"

RPA_EXTERN_C_BEGIN

#define RPA_MODULE_UI_QUERY_INTERFACE_SYMBOL "RpaModuleUi_QueryInterface"

/* 對話框結束狀態 */
typedef enum RpaUiDialogResult {
    RPA_UI_CANCELLED = 0, /* 使用者取消，不套用變更 */
    RPA_UI_CONFIRMED = 1  /* 使用者確認，on_result 將收到新設定 JSON */
} RpaUiDialogResult;

/*
 * 參數回傳回呼：
 * accepted == RPA_UI_CONFIRMED 時，new_config_utf8 為有效 UTF-8 JSON 字串。
 * 呼叫端必須於此回呼返回前完成字串複製。
 */
typedef void (RPA_CALL *RpaUiResultCallback)(
    void*       user_data,
    int32_t     dialog_result, /* 對應 RpaUiDialogResult */
    const char* new_config_utf8,
    size_t      new_config_len
);

/* 提供給 UI DLL 進行單節點測試的上下文（可選） */
typedef struct RpaUiTestContext {
    uint32_t                struct_size;      /* 呼叫端須初始化為 sizeof(RpaUiTestContext) */
    const char*             module_dll_path;  /* 對應功能模塊 DLL 完整 UTF-8 路徑（可為 NULL） */
    const RpaPortValueList* mock_inputs;      /* 選填：由宿主提供的模擬輸入端口資料（借用） */
} RpaUiTestContext;

/* 模塊 UI DLL 核心 VTable */
typedef struct RpaModuleUiVTable {
    uint32_t struct_size; /* 呼叫端須初始化為 sizeof(RpaModuleUiVTable)；DLL 不得寫入超過此容量 */
    uint32_t abi_version; /* UI DLL 實作之 ABI 版本 */

    /* 查詢此 UI DLL 對應的目標 module_id（用於配對與產生 Manifest） */
    const char* (RPA_CALL *get_target_module_id)(void);

    /* 開啟模塊專屬之獨立模態設定視窗 */
    RpaStatus (RPA_CALL *open_config_dialog)(
        void*                   parent_hwnd,         /* 宿主視窗 HWND（可為 Studio、外部程式或 NULL） */
        const char*             current_config_utf8, /* 目前節點設定 UTF-8 JSON */
        size_t                  current_config_len,
        const RpaUiTestContext* test_ctx,            /* 選填：單點測試上下文 */
        RpaUiResultCallback     on_result,           /* 結果回呼 */
        void*                   user_data
    );
} RpaModuleUiVTable;

typedef RpaStatus (RPA_CALL *PFN_RpaModuleUi_QueryInterface)(
    uint32_t           requested_abi_version,
    RpaModuleUiVTable* out_vtable
);

RPA_EXPORT RpaStatus RPA_CALL RpaModuleUi_QueryInterface(
    uint32_t           requested_abi_version,
    RpaModuleUiVTable* out_vtable
);

RPA_EXTERN_C_END

#endif /* RPA_MODULE_UI_API_H */
