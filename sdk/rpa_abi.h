#ifndef RPA_ABI_H
#define RPA_ABI_H

/*
 * rpa_abi.h — 跨 DLL 純 C ABI 基礎契約定義
 *
 * 規範依據：docs/ARCHITECTURE.md (v1.1) 第 2 節
 * 1. 所有跨 DLL 函式皆使用 extern "C" 與統一呼叫慣例 RPA_CALL。
 * 2. 全面使用定寬整數型別 (<stdint.h>) 與明確結構體對齊。
 * 3. 所有輸出結構體與 VTable 首欄位必須為 uint32_t struct_size，
 *    由呼叫端初始化為緩衝區大小，DLL 嚴禁寫入超過此容量，新增欄位僅能向尾端追加。
 */

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
    #define RPA_EXTERN_C_BEGIN extern "C" {
    #define RPA_EXTERN_C_END   }
#else
    #define RPA_EXTERN_C_BEGIN
    #define RPA_EXTERN_C_END
#endif

/* 平台匯出與呼叫慣例巨集 */
#if defined(_WIN32) || defined(_WIN64)
    #ifdef RPA_BUILDING_DLL
        #define RPA_EXPORT __declspec(dllexport)
    #else
        #define RPA_EXPORT __declspec(dllimport)
    #endif
    #define RPA_CALL __stdcall
#else
    #if defined(__GNUC__) && __GNUC__ >= 4
        #define RPA_EXPORT __attribute__((visibility("default")))
    #else
        #define RPA_EXPORT
    #endif
    #define RPA_CALL
#endif

/* 版本編碼巨集：高 16 位為 Major，低 16 位為 Minor */
#define RPA_MAKE_VERSION(major, minor) \
    ((((uint32_t)(major) & 0xFFFFu) << 16) | ((uint32_t)(minor) & 0xFFFFu))

#define RPA_VERSION_MAJOR(ver) ((uint16_t)(((uint32_t)(ver) >> 16) & 0xFFFFu))
#define RPA_VERSION_MINOR(ver) ((uint16_t)((uint32_t)(ver) & 0xFFFFu))

/* 當前 SDK ABI 版本：1.0 */
#define RPA_ABI_VERSION_MAJOR   1u
#define RPA_ABI_VERSION_MINOR   0u
#define RPA_ABI_VERSION_CURRENT RPA_MAKE_VERSION(RPA_ABI_VERSION_MAJOR, RPA_ABI_VERSION_MINOR)

/*
 * 檢查呼叫端提供的 struct_size 是否足夠寫入目標欄位（含該欄位本身）。
 * 用於確保 DLL 絕不越界寫入較舊版本呼叫端提供的較小結構體。
 */
#define RPA_STRUCT_CAN_WRITE(caller_size, StructType, field) \
    ((size_t)(caller_size) >= (offsetof(StructType, field) + sizeof(((const StructType*)0)->field)))

RPA_EXTERN_C_BEGIN

/* 統一狀態碼：0 代表成功，負數代表錯誤，正數保留給警告或非致命提示 */
typedef int32_t RpaStatus;

enum {
    RPA_OK                    = 0,
    RPA_ERR_INVALID_ARG       = -1,   /* 無效參數或空指標 */
    RPA_ERR_ABI_MISMATCH      = -2,   /* ABI 主版本不相容或 struct_size 過小 */
    RPA_ERR_BUFFER_TOO_SMALL  = -3,   /* 呼叫端提供之緩衝區不足 */
    RPA_ERR_OUT_OF_MEMORY     = -4,   /* 記憶體配置失敗 */
    RPA_ERR_NOT_FOUND         = -5,   /* 找不到指定模塊、端口、節點或檔案 */
    RPA_ERR_TYPE_MISMATCH     = -6,   /* 資料型態不相容 */
    RPA_ERR_CONTRACT_MISMATCH = -7,   /* 自訂不透明型別契約版本不相容 */
    RPA_ERR_VALIDATION_FAILED = -8,   /* 工作流或節點參數驗證失敗 */
    RPA_ERR_CANCELLED         = -9,   /* 已透過協作式中止取消執行 */
    RPA_ERR_TIMEOUT           = -10,  /* 節點執行或等待逾時 */
    RPA_ERR_NOT_SUPPORTED     = -11,  /* 不支援的操作或能力 */
    RPA_ERR_STATE_INVALID     = -12,  /* 物件處於無效狀態或尚未初始化 */
    RPA_ERR_INTERNAL          = -13,  /* 內部錯誤（含邊界攔截之 C++ 例外） */
    RPA_ERR_IO                = -14,  /* 檔案或系統 I/O 失敗 */
    RPA_ERR_CYCLE_DETECTED    = -15,  /* 偵測到禁止的資料流循環依賴 */
    RPA_ERR_BUSY_IN_USE       = -16   /* 資源或模塊仍被引用中，無法卸載或銷毀 */
};

/* 語意化版本結構（用於模塊功能版本） */
typedef struct RpaSemVer {
    uint16_t major;
    uint16_t minor;
    uint16_t patch;
    uint16_t reserved; /* 保持 8 位元組對齊 */
} RpaSemVer;

/* 跨 DLL 結構化錯誤資訊 */
typedef struct RpaErrorInfo {
    uint32_t  struct_size;    /* 呼叫端須初始化為 sizeof(RpaErrorInfo) */
    RpaStatus code;           /* 對應 RpaStatus 錯誤碼 */
    char      message[512];   /* UTF-8 錯誤說明（以 '\0' 結尾） */
    char      source[128];    /* UTF-8 錯誤來源（如節點 ID 或模組名稱） */
} RpaErrorInfo;

RPA_EXTERN_C_END

#endif /* RPA_ABI_H */
