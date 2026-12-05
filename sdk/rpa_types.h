#ifndef RPA_TYPES_H
#define RPA_TYPES_H

/*
 * rpa_types.h — 共通資料型態與跨 DLL 資料交換容器定義
 *
 * 規範依據：docs/ARCHITECTURE.md (v1.1) 第 4 節與第 5 節
 * 1. 嚴禁所有跨型態隱式轉型（包含 Int64 -> Float64）。
 * 2. 明確區分「輸入借用」、「release_outputs 歸還容器與 1 份初始參考」及「add_ref/release」。
 */

#include "rpa_abi.h"

RPA_EXTERN_C_BEGIN

/* 內建核心資料型態識別碼 */
typedef enum RpaDataType {
    RPA_TYPE_NULL          = 0,   /* 未賦值或空值 (Unset / Null) */
    RPA_TYPE_BOOL          = 1,   /* uint8_t (0 / 1) */
    RPA_TYPE_INT64         = 2,   /* int64_t */
    RPA_TYPE_FLOAT64       = 3,   /* double */
    RPA_TYPE_STRING        = 4,   /* RpaStringView (UTF-8) */
    RPA_TYPE_BYTES         = 5,   /* RpaBufferView */
    RPA_TYPE_POINT         = 6,   /* RpaPoint */
    RPA_TYPE_RECT          = 7,   /* RpaRect */
    RPA_TYPE_IMAGE         = 8,   /* RpaImageView (支援零拷貝參考計數) */
    RPA_TYPE_WINDOW_HANDLE = 9,   /* uint64_t (封裝 HWND) */
    RPA_TYPE_LIST          = 10,  /* RpaListView */
    RPA_TYPE_MAP           = 11,  /* RpaMapView */
    RPA_TYPE_CUSTOM        = 12,  /* RpaOpaqueRef (具版本與契約的自訂不透明型別) */
    RPA_TYPE_ANY           = 255  /* 動態持有上述任一型態 */
} RpaDataType;

/* 影像像素格式 */
typedef enum RpaPixelFormat {
    RPA_PIXEL_UNKNOWN = 0,
    RPA_PIXEL_BGRA8   = 1, /* Windows GDI / DXGI 常用 32-bit BGRA */
    RPA_PIXEL_RGBA8   = 2,
    RPA_PIXEL_BGR8    = 3,
    RPA_PIXEL_GRAY8   = 4
} RpaPixelFormat;

/* RpaValue 旗標 */
enum {
    RPA_VALUE_FLAG_NONE     = 0,
    RPA_VALUE_FLAG_READONLY = 1u << 0
};

typedef struct RpaPoint {
    int32_t x;
    int32_t y;
} RpaPoint;

typedef struct RpaRect {
    int32_t x;
    int32_t y;
    int32_t width;
    int32_t height;
} RpaRect;

/* UTF-8 字串檢視（不含所有權） */
typedef struct RpaStringView {
    const char* data;
    size_t      length; /* 不含結尾 '\0' 的位元組長度 */
} RpaStringView;

/* 原始位元組檢視（不含所有權） */
typedef struct RpaBufferView {
    const uint8_t* data;
    size_t         size;
} RpaBufferView;

/* 影像緩衝區檢視（可透過 ref_ctx + add_ref/release 實現跨 DLL 零拷貝共享） */
typedef struct RpaImageView {
    uint32_t       width;
    uint32_t       height;
    uint32_t       stride;       /* 每列位元組數 */
    int32_t        pixel_format; /* 對應 RpaPixelFormat */
    const uint8_t* data;
    size_t         data_size;
    void*          ref_ctx;      /* 參考計數控制塊指標 */
    void (RPA_CALL *add_ref)(void* ref_ctx);
    void (RPA_CALL *release)(void* ref_ctx);
} RpaImageView;

/* 自訂不透明型別公開操作契約標頭（所有自訂 ops_vtable 首部必須與此相容） */
typedef struct RpaCustomTypeOpsHeader {
    uint32_t struct_size;      /* 公開操作 VTable 實際大小 */
    uint32_t contract_version; /* 公開操作契約版本 (RPA_MAKE_VERSION) */
} RpaCustomTypeOpsHeader;

/* 自訂不透明型別參考結構 */
typedef struct RpaOpaqueRef {
    const char*                   type_name;    /* 型別識別名稱（例："ext.serial.port"） */
    uint32_t                      type_version; /* 型別契約版本 (RPA_MAKE_VERSION) */
    void*                         ptr;          /* 不透明物件指標（消費端不得直接解引用） */
    const RpaCustomTypeOpsHeader* ops_vtable;   /* 選填：該型別公開之純 C 操作契約 VTable */
    void (RPA_CALL *add_ref)(void* ptr);        /* 選填：不支援共享時為 NULL */
    void (RPA_CALL *release)(void* ptr);        /* 必填：由原配置 DLL 釋放 */
} RpaOpaqueRef;

/* 前置宣告供 List / Map 巢狀使用 */
struct RpaValue;
struct RpaMapEntry;

typedef struct RpaListView {
    const struct RpaValue* items;
    size_t                 count;
} RpaListView;

typedef struct RpaMapView {
    const struct RpaMapEntry* entries;
    size_t                    count;
} RpaMapView;

/* 統一資料交換容器（Tagged Union） */
typedef struct RpaValue {
    uint32_t type_id; /* 對應 RpaDataType */
    uint32_t flags;   /* 對應 RPA_VALUE_FLAG_* */
    union {
        uint8_t       as_bool;
        int64_t       as_int;
        double        as_float;
        uint64_t      as_handle;
        RpaPoint      as_point;
        RpaRect       as_rect;
        RpaStringView as_string;
        RpaBufferView as_bytes;
        RpaImageView  as_image;
        RpaListView   as_list;
        RpaMapView    as_map;
        RpaOpaqueRef  as_custom;
    } data;
} RpaValue;

typedef struct RpaMapEntry {
    RpaStringView key;
    RpaValue      value;
} RpaMapEntry;

/* 端口數值項目（供 inputs / outputs 傳遞） */
typedef struct RpaPortValue {
    const char* port_id; /* 對應端口唯一識別鍵 */
    RpaValue    value;
} RpaPortValue;

/* 端口數值清單容器 */
typedef struct RpaPortValueList {
    uint32_t      struct_size;  /* 呼叫端須初始化為 sizeof(RpaPortValueList) */
    RpaPortValue* items;
    size_t        count;
    void*         internal_ctx; /* 由配置端（模塊）保存，供 release_outputs 回收 */
} RpaPortValueList;

RPA_EXTERN_C_END

#endif /* RPA_TYPES_H */
