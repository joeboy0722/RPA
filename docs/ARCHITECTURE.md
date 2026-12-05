# 輕量化模組化自動化腳本系統 — 架構規劃文件

> **文件狀態**：架構規格已定案（v1.1）  
> **核心原則**：低耦合、高擴充性、輕量化、自由組合、純 C/C++ 原生開發、零第三方套件依賴  
> **備註**：本文件所有關鍵架構決策（D1～D13）均已完成拍板定案，並保留決策脈絡與比較表供後續維護參考。

---

## 目錄

1. [系統總覽與核心原則](#1-系統總覽與核心原則)
2. [DLL 統一介面與 ABI 規範](#2-dll-統一介面與-abi-規範)
3. [模塊自描述機制](#3-模塊自描述機制)
4. [共通資料型態與資料交換規範](#4-共通資料型態與資料交換規範)
5. [跨 DLL 記憶體所有權與資源生命週期](#5-跨-dll-記憶體所有權與資源生命週期)
6. [模塊識別、版本與相容性管理](#6-模塊識別版本與相容性管理)
7. [模塊 UI DLL 與宿主參數交換機制](#7-模塊-ui-dll-與宿主參數交換機制)
8. [工作流檔案格式設計](#8-工作流檔案格式設計)
9. [控制流與資料流的執行模型](#9-控制流與資料流的執行模型)
10. [模塊實例管理與執行緒安全](#10-模塊實例管理與執行緒安全)
11. [工作流中止與異常處理機制](#11-工作流中止與異常處理機制)
12. [模塊掃描、載入與卸載機制](#12-模塊掃描載入與卸載機制)
13. [最小化部署與匯出機制](#13-最小化部署與匯出機制)
14. [專案目錄結構與開發階段規劃](#14-專案目錄結構與開發階段規劃)
15. [已定案架構決策總表](#15-已定案架構決策總表)

---

## 1. 系統總覽與核心原則

### 1.1 開發目標與邊界約束

本系統旨在建立一套專注於「電腦操控與腳本自動化」的節點式工作流系統，所有設計均服從以下不可妥協的核心約束：

- **純 C/C++ 與零第三方依賴**：核心引擎與所有功能模塊僅使用 C/C++ 標準函式庫與作業系統原生 API（目標平台以 Windows 為主，使用 Win32 API、GDI/DXGI、Direct2D/DirectWrite 等原生介面）。
- **完全獨立與潔淨室實作**：不引用任何既有公司專案的程式碼或 DLL。
- **嚴格分層與單向依賴**：核心邏輯與介面完全解耦，正式執行期不得載入任何 UI 元件。
- **自描述與零侵入擴充**：新增功能模塊時，僅需放置符合介面規範的 DLL 與對應 Manifest，不需修改 Studio 或 Workflow Engine 的任何原始碼。

### 1.2 四大組件與依賴方向

系統嚴格劃分為四個獨立部分，箭頭僅代表**呼叫與編譯／載入期依賴方向**（不代表資料只能單向流動）：

```mermaid
flowchart TD
    Studio["Studio UI (工作流設計介面)"]
    External["外部呼叫程式 (CLI / 其他應用程式)"]
    ModUI["Module UI DLL (設定與單點測試)"]
    Engine["Workflow Engine DLL (流程執行引擎)"]

    subgraph Modules ["獨立功能模塊 DLL 集合"]
        M1["Mouse.dll"]
        M2["Keyboard.dll"]
        M3["Capture.dll"]
        M4["其他功能模塊 DLL"]
    end

    Studio --> ModUI
    Studio --> Engine
    External --> ModUI
    External --> Engine
    ModUI --> Modules
    Engine --> Modules
```

### 1.3 組件責任邊界矩陣

| 組件 | 核心職責 | 允許依賴 | 嚴格禁止依賴 |
| :--- | :--- | :--- | :--- |
| **功能模塊 DLL** (`Module DLL`) | 封裝單一或一組相關自動化能力的演算法與底層 OS 操作；提供自描述介面 | 僅 OS 原生 API、C/C++ 標準庫、共用的純 Header 契約定義 (`sdk/`) | Module UI DLL、Studio UI、Workflow Engine、其他功能模塊 DLL |
| **模塊 UI DLL** (`Module UI DLL`) | 提供該模塊專屬的參數設定視窗、單節點即時測試與結果呈現，獨立管理自身工具節點設定 | OS 原生 UI API、共用契約 Header、對應的功能模塊 DLL | Studio UI 內部實作、Workflow Engine |
| **工作流執行引擎** (`Workflow Engine DLL`) | 解析與驗證工作流、按需動態載入模塊、排程控制流與資料流、管理中止與錯誤、對外提供執行 API | OS 原生 API、共用契約 Header、透過統一介面動態載入的功能模塊 DLL | Studio UI、任何 Module UI DLL、任何特定功能模塊的硬編碼邏輯 |
| **工作流設計介面** (`Studio UI`) | 透過 Manifest 掃描模塊、繪製節點畫布、管理端口顯示與連線驗證、呼叫 Module UI 設定參數、存取與匯出工作流、呼叫 Engine 執行 | OS 原生 UI API (Win32 + Direct2D/DirectWrite)、共用契約 Header、Workflow Engine DLL、按需載入的 Module DLL 與 Module UI DLL | 直接實作任何自動化底層邏輯、工作流執行排程或模塊專屬參數設定邏輯 |

---

## 2. DLL 統一介面與 ABI 規範

跨 DLL 邊界若直接暴露 C++ 類別、`std::string`、`std::vector` 或 C++ 例外，會因編譯器版本、CRT（C Runtime）連結方式（`/MT` vs `/MD`）、Debug/Release 混用與名稱修飾（Name Mangling）導致崩潰或未定義行為。因此，**所有跨 DLL 邊界必須採用純 C ABI（Application Binary Interface）**。

### 2.1 ABI 基礎規約

1. **語言連結與呼叫慣例**：
   - 所有匯出函式必須包覆在 `extern "C"` 中。
   - 統一使用固定呼叫慣例（Windows x64 下呼叫慣例已統一，若兼顧 x86 則顯式標註 `__stdcall` 或 `__cdecl`，透過巨集 `RPA_CALL` 統一管理）。
2. **定寬型別與對齊**：
   - 嚴禁在跨 DLL 結構體中使用 `int`、`long`、`bool` 或 C++ STL；全面使用 `<stdint.h>`（`int32_t`, `uint32_t`, `int64_t`, `uint8_t`）與固定列舉寬度（`int32_t` 儲存）。
   - 結構體顯式定義位元組對齊（預設自然對齊或 `#pragma pack(push, 8)`）。
3. **前向相容的結構體與 VTable 擴充規則**：
   - 所有跨 DLL 傳遞的配置、描述結構體與 VTable，第一個欄位皆為 `uint32_t struct_size`。
   - **呼叫端初始化原則**：凡由 DLL 填充回傳的輸出結構體與 VTable（如 `out_vtable`），其 `struct_size` **必須由呼叫端在呼叫前初始化為自身結構體緩衝區容量**（`sizeof(...)`）。
   - **寫入上限保護**：DLL 端必須檢查呼叫端傳入的 `struct_size`；若小於最低相容 ABI 所需大小則回傳錯誤碼，且**嚴格禁止寫入超過呼叫端所提供 `struct_size` 的記憶體範圍**（僅填充 `min(caller_size, dll_struct_size)` 涵蓋的欄位，並可將實際填寫大小回寫或保留未支援欄位為 `NULL`）。
   - **尾端追加原則**：同 Major ABI 版本下新增欄位時，**只能向結構體尾端追加**，嚴禁刪除、重排或於既有欄位中間插入新欄位。
4. **字元編碼**：
   - 所有跨 DLL 字串統一採用 **UTF-8 編碼**（`const char*` + 明確長度 `size_t` 或 null-terminated），在需要呼叫 Win32 Wide API 時由模塊內部轉換為 UTF-16（`wchar_t`）。
5. **錯誤碼機制**：
   - 所有介面函式統一回傳 `RpaStatus`（`int32_t`），`0` 代表成功，負數代表系統/通用錯誤，正數保留給警告或非致命狀態。

### 2.2 【已定案】DLL 匯出入口風格（D1）

> **定案規格**：**方案 A — 單一入口函式 + VTable（函式指標表）**

每個 DLL 僅匯出單一入口函式 `RpaModule_QueryInterface(uint32_t requested_abi_version, RpaModuleVTable* out_vtable)`，透過結構體回傳所有操作函式指標。載入端只需一次 `GetProcAddress` 即可完成介面取得與版本協商，兼具極低載入成本與良好的 ABI 演進彈性。

### 2.3 功能模塊 DLL 核心介面規範

```c
// 所有錯誤碼皆為 32 位元整數，0 代表成功
typedef int32_t RpaStatus;
typedef void*   RpaModuleHandle;   // 模塊全域上下文句柄
typedef void*   RpaInstanceHandle; // 單一節點實例句柄

// 執行結果（由模塊填充，決定後續控制流走向）
typedef struct RpaExecResult {
    uint32_t    struct_size;          // 由呼叫端初始化為 sizeof(RpaExecResult)
    const char* next_exec_port_id;    // 下一個要觸發的 Exec Out 端口 ID（如 "next"、"true"、"false"）；
                                      // 填 NULL 代表走該節點唯一預設出口（Pure Node 則忽略此欄位）
    RpaErrorInfo error_info;          // 若回傳非 0 錯誤碼，可填寫結構化錯誤說明
} RpaExecResult;

// 模塊對外暴露的核心函式指標表
typedef struct RpaModuleVTable {
    uint32_t struct_size;          // 由呼叫端初始化為其緩衝區大小 sizeof(RpaModuleVTable)；DLL 不得寫入超過此容量
    uint32_t abi_version;          // 模塊實作的 ABI 版本 (如 0x00010000 代表 1.0)

    // 1. 自描述查詢（可在未 Initialize 前呼叫，供驗證與產生 Manifest）
    RpaStatus (RPA_CALL *get_descriptor)(const RpaModuleDescriptor** out_desc);

    // 2. 模塊層級生命週期（載入後執行一次 / 卸載前執行一次）
    RpaStatus (RPA_CALL *module_init)(const RpaHostContext* host_ctx, RpaModuleHandle* out_mod);
    void      (RPA_CALL *module_shutdown)(RpaModuleHandle mod);

    // 3. 節點實例層級生命週期
    RpaStatus (RPA_CALL *instance_create)(RpaModuleHandle mod, RpaInstanceHandle* out_inst);
    RpaStatus (RPA_CALL *instance_configure)(RpaInstanceHandle inst, const char* config_utf8, size_t config_len);
    RpaStatus (RPA_CALL *instance_validate)(RpaInstanceHandle inst, RpaErrorInfo* out_err);
    void      (RPA_CALL *instance_destroy)(RpaInstanceHandle inst);

    // 4. 執行與中止
    RpaStatus (RPA_CALL *instance_execute)(
        RpaInstanceHandle inst,
        const RpaExecutionContext* exec_ctx, // 包含取消令牌、日誌回呼、執行緒上下文
        const RpaPortValueList* inputs,      // 輸入端口資料（唯讀借用）
        RpaPortValueList* outputs,           // 輸出端口資料（由模塊填充）
        RpaExecResult* exec_result           // 執行結果與下一個 Exec Out 端口（由模塊填充）
    );
    RpaStatus (RPA_CALL *instance_cancel)(RpaInstanceHandle inst);

    // 5. 釋放由本模塊配置之輸出資料（與參考計數關係詳見第 5.1 節）
    void      (RPA_CALL *release_outputs)(RpaInstanceHandle inst, RpaPortValueList* outputs);
} RpaModuleVTable;

// 唯一需要匯出的入口符號
// 呼叫前呼叫端必須先將 out_vtable 清零並設定 out_vtable->struct_size = sizeof(RpaModuleVTable)
RPA_EXPORT RpaStatus RPA_CALL RpaModule_QueryInterface(
    uint32_t requested_abi_version,
    RpaModuleVTable* out_vtable
);
```

---

## 3. 模塊自描述機制

功能模塊必須具備完整的自描述能力，使 **Studio** 能自動生成節點外觀、端口並驗證連線合法性，同時使 **Workflow Engine** 能在執行前驗證參數完整性與型態匹配。

### 3.1 自描述資訊結構

每一個功能模塊（以及 Engine 內建的流程控制節點）必須宣告以下五類中繼資料（Metadata）：

1. **模塊基本資訊（Module Metadata）**
   - `module_id`：全球唯一識別碼（例：`core.mouse.click`）
   - `display_name`：顯示名稱（例：`滑鼠點擊`）
   - `category`：分類路徑（例：`輸入操控/滑鼠`）
   - `version`：模塊語意版本（`major`, `minor`, `patch`）
   - `description`：功能說明
   - `node_kind`：節點類型（如 `Action` 有控制流節點、`Pure` 無控制流純計算節點、`ControlFlow` 流程控制節點）
   - `capabilities`：能力旗標（例：是否支援中止、是否無狀態、是否需要 STA 執行緒等）
   - `ui_module_hint`（選填）：對應 UI DLL 的建議檔名或 ID（僅作提示，模塊本身絕不載入 UI DLL）

2. **控制流端口規格（Execution Port Descriptors）**
   - `exec_in_ports`：輸入控制流端口清單（例：`in`；`Start` 節點與 `Pure` 節點此清單為空）。
   - `exec_out_ports`：輸出控制流端口清單（例：`next`、`true`、`false`、`loop_body`、`completed`、`on_error`；`End` 節點與 `Pure` 節點此清單為空）。
   - 每個控制流端口包含：`exec_port_id`、`display_name`、`is_default_visible`、`description`。
   - 執行完成時，模塊於 `instance_execute` 透過 `exec_result->next_exec_port_id` 回傳對應的 `exec_port_id`；若回傳錯誤狀態且節點宣告並連接了 `on_error` 出口，則由 Engine 依錯誤路由規則導向 `on_error`。

3. **輸入資料端口規格（Input Port Descriptors）**
   - `port_id`：端口內部唯一鍵（例：`x`, `y`, `target_window`）
   - `display_name`：顯示名稱
   - `data_type`：資料型態識別碼（若為自訂不透明型別，另附 `custom_type_name` 與 `custom_type_version`）
   - `is_required`：是否為必須輸入（決定預設是否顯示，及執行前未連線且無預設值時是否報錯）
   - `default_value`：預設值（未連線時使用）
   - `description`：提示說明

4. **輸出資料端口規格（Output Port Descriptors）**
   - `port_id`：端口內部唯一鍵（例：`clicked_pos`, `elapsed_ms`）
   - `display_name`：顯示名稱
   - `data_type`：資料型態識別碼（若為自訂不透明型別，另附 `custom_type_name` 與 `custom_type_version`）
   - `default_visible`：是否必須顯示（決定節點建立時是否預設展開此輸出端口）
   - `description`：提示說明

5. **可設定參數規格（Config Parameter Descriptors）**
   - 描述節點本身的靜態組態（例如點擊類型：`左鍵/右鍵/雙擊`、延遲毫秒數、比對演算法參數等）。
   - 包含：`param_id`、`display_name`、`data_type`、`default_value`、`is_required`、約束條件（`min`/`max`、列舉選項清單、是否可透過端口動態覆寫）。

### 3.2 端口顯示狀態與執行語意分離原則

依據需求規範，節點端口的「視覺呈現」與「執行語意」必須嚴格分離：

- **Studio 視圖層（View State）**：
  - 節點建立時，所有 `is_required == true` 的輸入端口與 `default_visible == true` 的輸出端口**預設顯示**。
  - 其餘非必須端口**預設隱藏**，使用者可透過節點右鍵選單勾選/取消勾選顯示。
  - 若某非必須端口已有連線，禁止隱藏（或隱藏前須提示斷開連線）。
  - 使用者勾選的顯示清單儲存於工作流檔案的「視圖設定區段（`editor_layout`）」。
- **Engine 執行層（Execution Semantics）**：
  - Engine **完全忽略**工作流中的端口顯示狀態。
  - 對於未連線的非必須輸入端口，Engine 統一依照模塊宣告的 `default_value` 或標記為「未提供（Unset）」傳入模塊。
  - 模塊可透過 `outputs` 請求標記（可選優化：告知模塊哪些輸出端口有下游連線）決定是否跳過昂貴的輔助輸出計算，但不受 UI 隱藏與否影響。

### 3.3 【已定案】自描述資料的表達方式（D2）

> **定案規格**：**方案 C — 混合雙軌制（C 結構體核心 + 擴充 JSON 欄位）**

- **核心欄位**：ID、版本、端口清單、資料型態、必選與預設顯示旗標等，使用純 C 靜態結構體（`static const RpaModuleDescriptor`），具備編譯期檢查、零配置與零解析開銷。
- **擴充欄位**：保留選填的 `const char* extra_json`（UTF-8 JSON 字串），用於承載進階描述資訊或未來擴充屬性，不破壞既有 ABI。
- 建置工具可直接呼叫 `get_descriptor()` 自動輸出對應的 Sidecar Manifest（`.manifest.json`），維持單一真相來源。

---

## 4. 共通資料型態與資料交換規範

為了讓不同來源的功能模塊能自由串接，系統定義一套精簡、明確且針對電腦自動化最佳化的共通資料型態系統。

### 4.1 內建核心資料型態（Built-in Types）

| 型態 ID | 名稱 | 底層表示（C ABI） | 說明與自動化用途 |
| :--- | :--- | :--- | :--- |
| `0` | `Null / Unset` | 無 payload | 表示未賦值或空值 |
| `1` | `Bool` | `uint8_t` (`0` / `1`) | 條件判斷結果、開關旗標 |
| `2` | `Int64` | `int64_t` | 座標、計數器、錯誤碼、時間戳 |
| `3` | `Float64` | `double` | 相似度分數、比例、秒數延遲 |
| `4` | `String` | `RpaStringView` (`const char*`, `size_t len`, UTF-8) | 文字輸入、路徑、視窗標題、正則表示式 |
| `5` | `Bytes` | `RpaBufferView` (`const uint8_t*`, `size_t size`) | 原始二進位資料、檔案內容、序列資料 |
| `6` | `Point` | `struct { int32_t x, y; }` | 螢幕或視窗相對座標 |
| `7` | `Rect` | `struct { int32_t x, y, width, height; }` | 截圖區域、UI 元素邊界框、比對結果區域 |
| `8` | `Image` | `RpaImageView`（寬、高、Stride、PixelFormat、資料指標、參考計數） | 螢幕截圖、影像模板（免拷貝傳遞） |
| `9` | `WindowHandle` | `uint64_t`（封裝 `HWND`） | 明確區分一般整數與視窗控制代碼，避免誤連 |
| `10` | `List` | `RpaListView`（`RpaValue* items`, `size_t count`） | 多目標座標清單、多視窗清單、迴圈資料集 |
| `11` | `Map` | `RpaMapView`（Key-Value 陣列） | 結構化結果（如 OCR 多欄位結果、設定物件） |
| `12` | `Custom` | `RpaOpaqueRef`（型別名稱、契約版本、公開操作契約 VTable、不透明指標、`add_ref`/`release` 回呼） | 具版本與公開 C 契約的自訂不透明領域物件 |
| `255` | `Any` | 動態持有上述任一型態 | 供通用流程節點（如變數存取、日誌輸出、條件透傳）使用 |

### 4.2 統一資料交換容器（`RpaValue`）

```c
// 自訂不透明型別的公開操作契約標頭（所有自訂型別的 ops_vtable 首部必須與此相容）
typedef struct RpaCustomTypeOpsHeader {
    uint32_t struct_size;                  // 公開操作 VTable 實際大小
    uint32_t contract_version;             // 公開操作契約版本（高 16 位 Major，低 16 位 Minor）
} RpaCustomTypeOpsHeader;

// 自訂不透明型別參考結構
typedef struct RpaOpaqueRef {
    const char* type_name;                 // 型別識別名稱（例："ext.serial.port"）
    uint32_t    type_version;              // 型別契約版本（高 16 位 Major，低 16 位 Minor）
    void*       ptr;                       // 不透明物件實例指標（消費端不得直接解引用）
    const RpaCustomTypeOpsHeader* ops_vtable; // 選填：該型別公開的純 C 操作契約 VTable
    void (RPA_CALL *add_ref)(void* ptr);   // 選填：支援共享時增加參考計數（不支援共享則為 NULL）
    void (RPA_CALL *release)(void* ptr);   // 必填：由原配置 DLL 釋放物件（配對所有權歸還）
} RpaOpaqueRef;

typedef struct RpaValue {
    uint32_t type_id;        // 對應 RpaDataType 列舉
    uint32_t flags;          // 旗標（如唯讀、擁有權標記）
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
```

### 4.3 型態驗證與轉型規則

- **嚴格連線驗證（Studio 階段與 Engine 預檢階段）**：
  - 相同內建 `type_id` 允許直接連線。
  - 若為 `Custom` 型別，必須同時滿足兩項條件才允許連線：
    1. 兩端端口的 `custom_type_name` 字串完全一致。
    2. `custom_type_version` 契約相容（**Major 版本必須完全一致**，且生產端 Minor 版本須大於等於消費端要求的最低 Minor 版本）。執行期消費端使用 `ops_vtable` 前，亦須驗證其 `struct_size` 與 `contract_version`。
  - 任意型態可連入 `Any` 輸入端口；`Any` 輸出端口連入特定型態時，Studio 給予提示並於 Engine 執行期做動態檢查。
- **隱式轉型限制（嚴格禁止隱式轉型）**：
  - **禁止所有跨型態隱式轉型**，包含 `WindowHandle` ↔ `Int64`、`String` ↔ `Int64`，以及 **`Int64` → `Float64`**。
  - （註：IEEE 754 `Float64` 僅具 53 位元有效精度，超過 ±2^53 的 `Int64` 數值轉為 `Float64` 會發生精度遺失，並非必然無損，因此不得作為隱式轉型。）
  - 所有型態轉換（包含整數與浮點數互轉、字串格式化等）一律透過獨立的型態轉換模塊顯式處理，讓精度取捨或解析失敗行為在流程中完全可見。

### 4.4 【已定案】型態系統擴充能力（D3）

> **定案規格**：**方案 B — 內建型態 + 具版本與公開操作契約的自訂不透明型別（Custom Opaque Type）**

在保持核心型態精簡的同時，允許功能模塊以命名空間字串（如 `ext.serial.port`）加上明確的**型別契約版本（`type_version`）**與**公開純 C 操作契約（`ops_vtable`）**宣告專屬不透明物件。此設計可避免不同模塊使用相同型別名稱但內部結構或操作介面不相容的風險，同時讓 Studio 與 Engine 只需驗證名稱與版本即可完成連線防呆。

---

## 5. 跨 DLL 記憶體所有權與資源生命週期

在 Windows C/C++ 環境中，每個 DLL 可能各自連結獨立的 CRT Heap。**最高鐵律：誰配置的記憶體，必須由誰釋放（Allocate and Free in the same DLL）。**

### 5.1 三種所有權語意與避免重複釋放（Double-Free）契約

1. **借用（Borrow / View）— 用於輸入參數**：
   - Engine 呼叫 `instance_execute(..., inputs, ...)` 時，`inputs` 內的所有指標與參考僅在該次 `instance_execute` 呼叫期間保證有效。
   - 消費端模塊**嚴禁**對借用的 `inputs` 呼叫 `release` 或 `free`。若消費端需要將資料保存至本次呼叫之外：
     - 對於非參考計數型態（`String`、`Bytes`、`List`、`Map`）：必須自行深拷貝。
     - 對於支援參考計數的資源（`Image`、`Custom` 且 `add_ref != NULL`）：必須在該次呼叫返回前先呼叫一次 `add_ref`，並於日後不再持有時呼叫一次對應的 `release`。
2. **所有權歸屬來源模塊（Producer-Owned）— 用於輸出容器（`release_outputs`）**：
   - 模塊在 `instance_execute` 產生的輸出容器及其非參考計數資料（字串、位元組陣列、List/Map 緩衝區），統一由該模塊配置，生命週期維持至 Engine 呼叫同一模塊的 `release_outputs(inst, outputs)` 為止。
   - 若輸出同時被多個下游節點讀取（Fan-out），Engine 僅以唯讀 View 借用給下游，不重複釋放。
3. **`release_outputs` 與 `add_ref` / `release` 的明確分工（零重複釋放原則）**：
   - 模塊於 `instance_execute` 產出參考計數型資源（`Image`、`Custom`）時，初始參考計數為 `1`，該初始計數由該次 `outputs` 容器持有。
   - 當 Engine 呼叫 `release_outputs(inst, outputs)` 時，來源模塊負責：
     1. 釋放該次 `outputs` 容器本身及所有非參考計數型別的緩衝區。
     2. 對 `outputs` 中每個參考計數型資源**遞減 1 次初始參考計數**（等同呼叫 1 次 `release`）；若該資源未被其他地方 `add_ref`，計數歸零即刻釋放；若已被工作流變數或外部持有者 `add_ref`，計數大於 0 則繼續存活。
   - **鐵律**：Engine 或下游持有者對同一個 `outputs` 內的參考計數資源，**絕不可在未呼叫 `add_ref` 的情況下自行呼叫 `release`**；每一次 `release` 都必須嚴格 1 對 1 對應「`release_outputs` 歸還初始參考」或「一次顯式 `add_ref`」。
   - 若某 `Custom` 物件不支援共享（`add_ref == NULL`），則僅能由 `outputs` 容器獨佔持有並隨 `release_outputs` 銷毀，不得跨生命週期複製引用。

### 5.2 【已定案】跨 DLL 記憶體配置策略（D4）

> **定案規格**：**方案 A — 各 DLL 自管 Heap + 介面釋放回呼（`release_outputs`）**

每個 DLL 使用自身的記憶體配置機制，透過 `release_outputs` 或物件自帶的 `release` 回呼釋放，確保任何外部程式直接載入功能模塊 DLL 時不需實作額外的記憶體配置器介面，最大化模塊獨立性。

---

## 6. 模塊識別、版本與相容性管理

### 6.1 唯一識別碼（Module ID）規範

- 採用小寫點分隔的命名空間格式：`<namespace>.<domain>.<action>`。
  - 範例：`core.mouse.click`、`core.keyboard.type`、`core.screen.capture`、`core.flow.if`。
- 禁止以 DLL 檔名作為工作流內的唯一識別鍵，避免檔名變更或目錄重組導致工作流失效。

### 6.2 雙層版本控制

1. **ABI 契約版本（`abi_version`：`uint16_t major, uint16_t minor`）**：
   - `major` 不同：拒絕載入，提示介面不相容。
   - `minor` 差異：透過 `struct_size` 與函式指標判空維持向下相容。
2. **模塊功能版本（`module_version`：`SemVer major.minor.patch`）**：
   - `patch` 變更（Bug 修復）：完全相容。
   - `minor` 變更（新增非必須輸入、新增輸出端口、新增有預設值的設定參數）：向下相容舊工作流。
   - `major` 變更（刪除或重命名既有端口、改變資料型態、改變核心行為語意）：不相容變更。

### 6.3 【已定案】工作流與模塊版本綁定策略（D5）

> **定案規格**：**方案 A — 同 Major 自動向下相容**

工作流記錄建立時的 `module_version`。載入執行時，只要已安裝模塊的 `major` 相同且 `installed_version >= required_version`，即視為相容並允許執行（同時在 Engine 執行選項中可保留選填的嚴格模式開關以應對特殊需求）。

---

## 7. 模塊 UI DLL 與宿主參數交換機制

### 7.1 職責分離、獨立呼叫與互動流程

Module UI DLL 由**各模塊自己的 UI DLL 獨立管理其工具節點的設定介面、單節點即時測試與結果呈現**。正式執行工作流時完全不載入任何 UI DLL。

- **不限於 Studio 呼叫**：Module UI DLL 遵循統一純 C ABI（`RpaModuleUiVTable`），**不應限定只能由 Studio 呼叫**；任何外部應用程式（例如獨立設定工具、測試治具或第三方宿主程式）皆可直接載入並透過相同介面開啟設定與單點測試視窗。

```mermaid
sequenceDiagram
    participant Caller as Studio UI / 外部應用程式
    participant ModUI as Module UI DLL
    participant Mod as Module DLL

    Caller->>ModUI: 1. 開啟設定模態視窗 (ParentHWND, CurrentConfigJSON, TestContext)
    Note over ModUI: 各模塊自有 UI 管理工具節點參數、取點或截圖框選
    ModUI->>Mod: 2. 使用者點擊「測試」-> 建立實例並帶入暫存設定執行
    Mod-->>ModUI: 3. 回傳測試輸出與執行狀態
    Note over ModUI: 在模塊 UI 視窗內即時顯示測試結果與預覽
    ModUI-->>Caller: 4. 使用者點擊「確定」-> 透過回呼傳回 NewConfigJSON (OK / Cancel)
    Caller->>Caller: 5. 拷貝並保存更新後的節點設定
```

### 7.2 Module UI DLL 統一介面規範

```c
typedef struct RpaModuleUiVTable {
    uint32_t struct_size;                  // 由呼叫端初始化為 sizeof(RpaModuleUiVTable)；DLL 不得寫入超過此容量
    uint32_t abi_version;

    // 查詢此 UI DLL 對應的 module_id（用於宿主與 Manifest 配對）
    const char* (RPA_CALL *get_target_module_id)(void);

    // 開啟模塊專屬的獨立模態設定視窗（Studio 與外部應用程式皆可呼叫）
    RpaStatus (RPA_CALL *open_config_dialog)(
        void* parent_hwnd,                 // 呼叫端主視窗 HWND（可為 Studio、外部程式視窗，或 NULL）
        const char* current_config_utf8,   // 目前節點設定 (UTF-8 JSON)
        size_t current_config_len,
        const RpaUiTestContext* test_ctx,  // 選填：提供對應 Module DLL 路徑或模擬輸入，供單點測試用
        RpaUiResultCallback on_result,     // 確認後透過回呼將新設定 JSON 傳回呼叫端（由呼叫端拷貝保存）
        void* user_data
    );
} RpaModuleUiVTable;
```

> 透過 `on_result` 回呼傳遞新設定字串時，字串記憶體由 UI DLL 配置並在回呼返回後立即自行釋放，呼叫端（Studio 或外部應用程式）於回呼內深拷貝保存，徹底避免跨 DLL 記憶體所有權問題。

### 7.3 【已定案】UI 呈現模式與原生繪製技術（D6、D7）

#### 決策 D6（7.3.1）：Module UI 呈現模式

> **定案規格**：**方案 A — 獨立模態視窗（Modal Dialog），由各模塊自己的 UI 管理自己的工具節點**

- Studio 在使用者雙擊節點或點擊「設定」時，依 `module_id` 按需載入對應的 `Module UI DLL` 並傳入 `parent_hwnd` 與目前設定 JSON。
- 每個功能模塊透過自身的 UI DLL 完全掌控其設定介面、參數驗證、取點／框選互動與單點測試體驗。
- DPI、焦點管理與介面生命週期皆與 Studio 畫布徹底隔離，降低耦合度。

#### 決策 D7（7.3.2）：Studio UI 繪製技術

> **定案規格**：**方案 A — Win32 原生視窗 + Direct2D / DirectWrite 節點畫布**

- 外框視窗、選單、工具列與右鍵選單採用原生 Win32 API。
- 工作流節點畫布（節點卡片、端口圓點、貝茲曲線連線、縮放與平移）採用 Windows 內建的 Direct2D + DirectWrite 進行 GPU 硬體加速繪製，兼顧零第三方依賴、高 DPI 清晰度與流暢度。

---

## 8. 工作流檔案格式設計

### 8.1 核心設計原則：邏輯層與視圖層分離

工作流檔案結構嚴格區分：
- **邏輯區段（`metadata`, `variables`, `nodes`, `flow_edges`, `data_edges`）**：Workflow Engine 執行所需的全部資訊。
- **視圖區段（`editor_layout`）**：僅供 Studio 使用的視覺資訊（節點座標、畫布縮放平移、**使用者勾選顯示的非必須端口清單**、群組備註）。

匯出最小化執行環境時，可直接剝離 `editor_layout`，確保端口顯示狀態不會影響執行語意。

### 8.2 工作流 JSON 格式規範範例

```json
{
  "schema_version": "1.0",
  "metadata": {
    "name": "自動登入示範流程",
    "description": "擷取畫面並點擊目標按鈕",
    "author": "user"
  },
  "variables": [
    { "name": "retry_count", "type": "Int64", "default": 3 }
  ],
  "nodes": [
    {
      "node_id": "n_start",
      "module_id": "core.flow.start",
      "module_version": "1.0.0",
      "config": {}
    },
    {
      "node_id": "n_click_1",
      "module_id": "core.mouse.click",
      "module_version": "1.0.0",
      "config": {
        "button": "left",
        "click_type": "single"
      },
      "input_defaults": {
        "x": { "type": "Int64", "value": 500 },
        "y": { "type": "Int64", "value": 300 }
      }
    }
  ],
  "flow_edges": [
    {
      "from_node": "n_start",
      "from_exec_port": "next",
      "to_node": "n_click_1",
      "to_exec_port": "in"
    }
  ],
  "data_edges": [
    {
      "from_node": "n_find_img",
      "from_port": "center_point",
      "to_node": "n_click_1",
      "to_port": "position"
    }
  ],
  "editor_layout": {
    "viewport": { "x": 0, "y": 0, "zoom": 1.0 },
    "nodes": {
      "n_click_1": {
        "x": 320,
        "y": 140,
        "visible_optional_inputs": ["offset_x", "offset_y"],
        "visible_optional_outputs": ["elapsed_ms"]
      }
    }
  }
}
```

### 8.3 參數解析優先順序（執行語意）

當 Engine 準備某節點的輸入端口值時，依序遵循以下優先權：
1. **資料連線值（`data_edges`）**：以連線傳入的上游即時值為準。
2. **節點層級覆寫預設值（`input_defaults`）**：若無連線，採用該節點設定的靜態輸入值。
3. **模塊宣告預設值（Descriptor `default_value`）**：若上述皆無，採用模塊自描述的預設值；若為必須輸入且無預設值，則於驗證階段報錯。

### 8.4 【已定案】工作流檔案序列化格式（D8）

> **定案規格**：**方案 A — 自研極簡標準 JSON 解析/序列化器**

於 `common/json/` 中以純 C/C++ 實作符合 RFC 8259 的輕量 UTF-8 JSON Parser/Writer，零第三方依賴，同時統一用於工作流檔案、Sidecar Manifest 與模塊參數設定（`config_utf8`）。

---

## 9. 控制流與資料流的執行模型

### 9.1 【已定案】工作流執行圖模型（D9）

> **定案規格**：**方案 A — 顯式控制流 + 資料流分離**

- 節點同時具備**控制流端口（Exec In / Exec Out，如 `in`、`next`、`true`、`false`、`on_error`）**與**資料流端口（Data In / Data Out）**。
- 控制流明確決定自動化動作的先後順序、條件分支與迴圈；資料流決定數值在節點間的傳遞。
- 純運算/轉換型節點可宣告為無控制流端口（Pure Node），在被下游節點讀取時按需即時求值。
- Studio 畫布上以明顯不同的視覺風格區分控制線（如粗實線、三角形端口）與資料線（如依資料型態著色的細線、圓形端口）。

### 9.2 流程控制節點的實作邊界與統一自描述

- **核心流程控制（由 Workflow Engine 內建調度）**：
  - `Start` / `End`
  - `If / Else`（條件分支）
  - `Switch`（多路分支）
  - `For / While / ForEach`（迴圈與 `Break` / `Continue`）
  - 節點層級 `OnError` 分支 / `Try-Catch`
  - `SetVariable` / `GetVariable`（工作流作用域變數）
  - `SubWorkflow`（呼叫外部子工作流）
- **內建節點的統一自描述機制**：
  - 上述 Engine 內建流程控制節點**同樣使用統一的 `RpaModuleDescriptor` 結構**（含 `exec_in_ports`、`exec_out_ports`、資料端口與參數描述），並透過 `WorkflowEngine.dll` 匯出的查詢 API（如 `RpaEngine_GetBuiltinDescriptors`）或建置期產生的內建 Manifest 提供給 Studio。
  - Studio 以完全一致的渲染與驗證管線處理「Engine 內建控制節點」與「外部功能模塊 DLL」，**不在 Studio 內硬編碼任何流程控制節點定義**。
- **所有自動化操控與工具功能**（等待 Delay、滑鼠、鍵盤、截圖、視窗控制、影像比對、檔案讀寫等）：一律實作為外部獨立的**功能模塊 DLL**。

### 9.3 執行期資料傳遞、求值語意與快取生命週期

```mermaid
flowchart LR
    Exec["Engine 排程器"] -->|"1. 讀取當前節點"| Fetch["解析輸入端口 (求值 Pure Node / 讀 OutputCache / 預設值)"]
    Fetch -->|"2. 執行"| Mod["呼叫 Module::instance_execute"]
    Mod -->|"3. 寫入新輸出"| Cache["更新該節點 OutputCache (安全歸還舊快取所有權)"]
    Cache -->|"4. 決定下一節點"| Next["依 exec_result.next_exec_port_id 推進控制流"]
```

為確保執行結果具確定性且不讀取無效或過期資料，Engine 嚴格遵守以下五項執行語意與資源規則：

1. **尚未執行的節點（Unexecuted Nodes）**：
   - 工作流啟動時，所有有控制流節點的 `OutputCache` 狀態皆為 `Empty / Unset`。
   - 若下游節點嘗試讀取尚未執行節點的輸出端口，該輸入視為 `Unset`；若該輸入端口為必須輸入且無預設值，Engine 直接回報執行期錯誤，絕不讀取未初始化記憶體。
2. **未進入的條件分支（Untaken Branches）**：
   - 未被觸發的條件分支內節點不執行，其 `OutputCache` 保持 `Empty`（或在進入新分支作用域／新迴圈疊代時標記為失效）。
   - 下游匯合節點若直接連線讀取未進入分支的輸出，將收到 `Unset` 而非先前殘留的過期資料；需要跨分支匯聚結果時，必須透過工作流變數（`SetVariable` / `GetVariable`）或顯式匯聚節點傳遞。
3. **迴圈上一輪輸出與快取更新安全**：
   - 迴圈體進入新一輪疊代開始時，Engine 將該迴圈體內節點上一輪的 `OutputCache` 標記為過期並進行清理，防止本輪某條件未觸發時誤讀上一輪殘留輸出；確需跨輪保留的數值一律透過工作流變數顯式保存。
   - **更新 `OutputCache` 時不得釋放仍被引用的資源**：當新輸出取代舊輸出（或清理過期快取）時，Engine 僅對舊 `OutputCache` 呼叫 `release_outputs` 歸還「快取槽自身持有的那 1 份所有權」；任何已被工作流變數或正在執行中節點透過 `add_ref` 持有的參考計數資源（`Image` / `Custom`）將繼續存活，直到所有持有者皆呼叫 `release`。
4. **Pure Node 求值語意**：
   - 無控制流端口的 Pure Node 採按需拉取（Pull-based / Lazy Evaluation）。
   - 當某個執行節點準備輸入時，若其多個輸入端口（或子依賴）間接指向同一個 Pure Node，Engine 在**該單一消費步驟內（Per-Consumer-Step）**快取該 Pure Node 的計算結果，避免同一步驟重複執行。
   - 當該消費節點執行結束、控制流推進至下一個節點前，Engine 立即釋放本步驟產生的 Pure Node 暫存輸出（呼叫 `release_outputs`），確保下一步驟不會讀到過期值。
5. **循環資料依賴（Cyclic Data Dependencies）**：
   - 資料流邊（特別是 Pure Node 之間的資料依賴）**嚴格禁止循環**。
   - Studio 在建立連線時、以及 Engine 在載入驗證工作流階段，皆須對資料流圖執行環檢測（Cycle Detection）；一旦偵測到資料依賴循環，立即拒絕連線或回報驗證失敗。所有重複運算與狀態回饋必須透過顯式控制流迴圈與工作流變數表達。

---

## 10. 模塊實例管理與執行緒安全

### 10.1 兩層生命週期隔離

1. **模塊層級（Module Level）**：DLL 載入時呼叫 `module_init`，卸載前呼叫 `module_shutdown`，存放跨實例共享的唯讀資源。
2. **實例層級（Instance Level）**：每個節點透過 `instance_create` / `instance_destroy` 擁有獨立的 `RpaInstanceHandle`，存放該節點解析後的組態與有狀態資源。

### 10.2 【已定案】節點實例化策略（D10）

> **定案規格**：**方案 A — Per-Node Instance（每個工作流節點一個實例，綁定於單次 Execution Session）**

- 工作流啟動（建立 Session）時，為工作流中每個節點建立獨立的 `RpaInstanceHandle` 並完成 `instance_configure`。
- 迴圈重複執行時直接復用已配置好的實例，避免重複解析 JSON 設定與重複開啟資源。
- 若多執行緒同時執行同一份工作流，Engine 會為每個 Execution Session 建立彼此隔離的節點實例集，互不干擾。

### 10.3 執行緒模型與執行緒安全契約

- **Studio UI 與 Engine 隔離**：Engine 執行工作流一律於背景工作執行緒（Worker Thread）進行，透過事件回呼或執行緒安全佇列通知 Studio 更新節點狀態與日誌。
- **模塊執行緒安全契約**：
  - 同一 `RpaInstanceHandle` 不會被併發呼叫 `instance_execute`；但 `instance_cancel` **會由另一執行緒（如 UI 停止按鈕）併發呼叫**，因此 `instance_cancel` 必須為執行緒安全。
  - 不同 `RpaInstanceHandle` 可能在不同執行緒並行執行，模塊內部禁止未加鎖的可變全域狀態。
- **Windows COM / STA 注意事項**：Engine 工作執行緒可依需求初始化 COM，並尊重模塊 Descriptor 中宣告的執行緒親和性旗標。

---

## 11. 工作流中止與異常處理機制

### 11.1 協作式中止與逾時保護（Cooperative Cancellation）

嚴禁使用 `TerminateThread` 強殺執行緒，全面採用協作式中止：

1. **雙重中止信號（由 `RpaExecutionContext` 提供）**：
   - **原子旗標輪詢**：`is_cancelled(ctx)`，供運算迴圈快速檢查。
   - **系統等待句柄**：`get_cancel_event(ctx)`（Windows 手動重設 `HANDLE`），供阻塞操作（Delay、等待視窗、IO）搭配 `WaitForSingleObject` / `WaitForMultipleObjects` 達成毫秒級喚醒中止。
2. **中止流程**：呼叫 `RpaEngine_Cancel(session)` → 觸發 Session `cancel_event` 並設定旗標 → 呼叫當前節點 `instance_cancel(inst)` → 等待模塊從 `instance_execute` 返回 → 確認返回後，Engine 才依序釋放所有 OutputCache 與銷毀節點實例。
3. **逾時與未即時返回的強制安全邊界**：
   - **協作式中止不保證模塊一定能立即停止**（例如模塊阻塞於不可中斷的底層系統呼叫或異常卡死）。
   - 節點若超過 `timeout_ms`，Engine 觸發 `instance_cancel` 並向呼叫端回報 `RPA_STATUS_TIMEOUT`（將 Session 狀態標記為 `Cancelling / TimedOutWaiting`）。
   - **最高安全鐵律**：在 `instance_execute` **尚未真正返回之前**，Engine **嚴格禁止**銷毀該 `RpaInstanceHandle`、釋放該次呼叫正在使用的輸入／輸出資源，或卸載該模塊所屬的 DLL（其引用計數必須維持 > 0）。
   - 若卡死模塊最終返回，背景回收流程再補行釋放資源與扣減 DLL 引用計數；若始終無法返回，則由外部宿主決定是否結束整個行程，絕不提前釋放記憶體造成 Use-After-Free 或崩潰。

### 11.2 錯誤分級與異常隔離

| 錯誤層級 | 範例 | 處理策略 |
| :--- | :--- | :--- |
| **業務邏輯未命中（非致命）** | 找圖未找到、視窗不存在 | 透過節點輸出端口（如 `found = false`）或分支端口表達，由流程決定後續走向 |
| **可預期執行錯誤** | 檔案無權限、參數無效、操作逾時 | 回傳負數 `RpaStatus` + 填寫 `RpaErrorInfo`。若節點接有 `OnError` 分支則轉入錯誤處理，否則中止工作流 |
| **C++ 例外（嚴禁跨邊界）** | 模塊內部 `std::bad_alloc` 等 | **嚴格禁止 C++ Exception 跨越 DLL 邊界**；所有匯出函式外層必須以 `try/catch(...)` 攔截並轉為錯誤碼 |
| **系統級崩潰（SEH）** | 存取違規（Access Violation）、堆疊溢位 | Engine 可選擇性以 Windows `__try / __except` 捕獲異常，**但 SEH 捕獲絕不代表行程狀態可以安全繼續執行**。捕獲後僅能盡力記錄診斷資訊（如 Minidump、崩潰模塊與節點定位）及提示使用者備份未存檔工作流，隨即須將 Engine 標記為不可恢復（Tainted / Fatal），禁止啟動新工作流並引導安全重啟行程 |

---

## 12. 模塊掃描、載入與卸載機制

### 12.1 目錄約定與 Sidecar Manifest 配對

```text
app_root/
├── Studio.exe                       # 工作流設計介面（僅開發環境）
├── WorkflowEngine.dll               # 工作流執行引擎
├── modules/                         # 純功能模塊 DLL 與 Sidecar Manifest
│   ├── core.mouse.dll
│   ├── core.mouse.manifest.json     # 由建置工具自動同步產生
│   ├── core.keyboard.dll
│   ├── core.keyboard.manifest.json
│   ├── core.capture.dll
│   └── core.capture.manifest.json
└── modules_ui/                      # 模塊 UI DLL 與 Manifest（僅開發環境，部署時排除）
    ├── core.mouse.ui.dll
    ├── core.mouse.ui.manifest.json
    ├── core.capture.ui.dll
    └── core.capture.ui.manifest.json
```

### 12.2 安全載入與校驗

- Windows 下統一使用 `LoadLibraryExW` 搭配 `LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR | LOAD_LIBRARY_SEARCH_DEFAULT_DIRS`，防範 DLL Hijacking。
- 實際載入 DLL 時，仍會查驗 `RpaModule_QueryInterface`、`abi_version`，並比對 DLL 回報的 `module_id` 與 `version` 是否與 Manifest 一致，防止檔案被錯誤覆蓋。

### 12.3 【已定案】掃描與載入策略（D11）

> **定案規格**：**方案 B — Sidecar Manifest (`.json`) 索引 + 延遲載入（Lazy Load）**

- **啟動掃描（零 DLL 載入）**：Studio 與 Engine 啟動時僅掃描並解析 `*.manifest.json`（使用內建輕量 JSON 解析器），即可建立完整的可用模塊清單、分類樹、端口描述與 UI 配對表，啟動極快且不受異常 DLL 影響。
- **延遲載入（Lazy Load）**：
  - **Studio**：僅在使用者開啟某節點的設定視窗時，才載入該模塊對應的 `Module UI DLL`（及測試所需的 `Module DLL`）。
  - **Workflow Engine**：僅在載入特定工作流並準備執行時，才針對該工作流實際使用到的 `module_id` 載入對應 `Module DLL`。
- **同步保障**：於專案建置階段（CMake post-build 步驟）提供極簡工具 `rpa_manifest_gen.exe`，自動呼叫新編譯 DLL 的 `get_descriptor()` 輸出 `.manifest.json`，徹底避免人工維護不同步問題。

### 12.4 卸載與生命週期保護

- `ModuleRegistry` 為每個已載入的 DLL 維護**全域存活引用計數（Module Lease / Reference Count）**，涵蓋以下所有源自該 DLL 的存活項目：
  1. 尚未銷毀的節點實例（`RpaInstanceHandle`）或尚未返回之 `instance_execute` 呼叫。
  2. 尚未釋放的輸出容器（`outputs`）。
  3. 仍被變數、快取或外部程式持有的參考計數資源（`Image`、`Custom` 不透明物件）。
  4. 任何已註冊且指向該 DLL 程式碼區段的回呼函式指標（如 `release`、事件回呼）。
- **嚴格卸載條件**：只要上述任一項目仍有存活引用（`ref_count > 0`），**嚴禁**呼叫 `module_shutdown` 或 `FreeLibrary`；唯有所有實例、輸出資料、不透明物件與回呼皆已歸還釋放（`ref_count == 0`）後，才允許執行 `module_shutdown` 並卸載 DLL。

---

## 13. 最小化部署與匯出機制

Studio 必須能將設計完成的工作流，匯出為**完全脫離 Studio、僅含必要檔案的最小化執行環境**。

### 13.1 匯出分析流程

1. **依賴收集**：解析目標工作流（含遞迴子工作流）內所有節點，萃取不重複的 `(module_id, module_version)` 集合，並透過 Manifest 索引定位對應的 DLL 與靜態依賴。
2. **工作流精簡**：移除 `editor_layout` 視圖區段，輸出精簡版 `workflow.json`。
3. **檔案篩選**：僅納入 `WorkflowEngine.dll`、實際使用到的 `Module DLL`（與其 `.manifest.json`）、`workflow.json`、必要靜態資產（如模板圖片），以及選配的 `rpa_runner.exe` 或 C SDK Header/Lib。
4. **嚴格排除**：絕不包含 `Studio.exe`、任何 `modules_ui/` 檔案，以及未使用的功能模塊 DLL。

### 13.2 匯出目錄結構範例（精簡資料夾模式）

```text
exported_bot/
├── WorkflowEngine.dll               # 獨立執行引擎
├── rpa_runner.exe                   # （選配）極簡 CLI 啟動器
├── workflow.json                    # 精簡後的工作流定義（不含 editor_layout）
├── assets/                          # 工作流引用的外部資產（如比對用模板圖）
│   └── login_btn.png
└── modules/                         # 僅包含本工作流實際用到的模塊
    ├── core.mouse.dll
    ├── core.mouse.manifest.json
    ├── core.capture.dll
    └── core.capture.manifest.json
```

### 13.3 外部程式呼叫 Workflow Engine 的標準介面

```c
// 外部程式呼叫 WorkflowEngine.dll 的標準流程
RpaEngineHandle engine = NULL;
RpaEngine_Create(&engine_config, &engine);                  // 1. 初始化引擎並指定 modules/ 路徑
RpaWorkflowHandle wf = NULL;
RpaEngine_LoadWorkflowFile(engine, "workflow.json", &wf);   // 2. 載入並驗證工作流與按需載入模塊
RpaSessionHandle session = NULL;
RpaEngine_Start(engine, wf, &run_options, &session);        // 3. 啟動執行（同步或非同步）
RpaEngine_Wait(session, INFINITE);                          // 4. 等待完成（或於他處呼叫 RpaEngine_Cancel）
RpaEngine_DestroySession(session);                          // 5. 釋放資源
RpaEngine_UnloadWorkflow(wf);
RpaEngine_Destroy(engine);
```

### 13.4 【已定案】匯出封裝形式（D12）

> **定案規格**：**方案 A（精簡資料夾匯出）為主，同時支援選用方案 B（單一封裝檔）**

Studio 的匯出對話框提供兩種模式供使用者依部署情境選擇：
1. **模式一（預設）：精簡資料夾匯出（Directory Bundle）**
   - 直接輸出透明的最小化目錄結構，最易於除錯、更新單一模塊，且方便外部開發者直接引用其中的 `WorkflowEngine.dll`。
2. **模式二（選用）：單一封裝檔匯出（Self-Contained Package）**
   - 將上述最小化目錄的所有檔案以自研輕量歸檔格式附加於極簡啟動器（`rpa_bundle_stub.exe`）之後，形成單一可執行檔（或單一 `.rpapkg` 封裝檔）。
   - 執行時由啟動器將必要 DLL 與工作流解壓至受控的暫存目錄（搭配雜湊快取避免重複解壓）並調用 `WorkflowEngine.dll` 執行，兼顧單檔交付便利性與系統安全規範（不使用高風險的記憶體反射載入 DLL）。

---

## 14. 專案目錄結構與開發階段規劃

### 14.1 專案目錄結構

採用單一倉庫（Monorepo）並透過 CMake 嚴格隔離各目標的標頭檔與連結依賴：

```text
RPA/
├── CMakeLists.txt                  # 頂層 CMake 專案與共用建置巨集（含依賴隔離規則）
├── docs/
│   └── ARCHITECTURE.md             # 本架構規劃文件
├── sdk/                            # 【純 Header 契約層】零實作，所有組件唯一共享的純 C ABI 定義
│   ├── rpa_abi.h                   # 巨集、錯誤碼、基本型別
│   ├── rpa_types.h                 # RpaValue、內建型態與 RpaOpaqueRef 定義
│   ├── rpa_module_api.h            # 功能模塊 DLL VTable 與自描述結構
│   ├── rpa_module_ui_api.h         # 模塊 UI DLL Modal Dialog 介面定義
│   └── rpa_engine_api.h            # Workflow Engine 對外 C API
├── common/                         # 內部純 C/C++ 輕量基礎設施（靜態庫，不對外暴露於 ABI）
│   ├── json/                       # 自研極簡 UTF-8 JSON 解析/序列化器
│   ├── archive/                    # 輕量單檔封裝/解包工具（支援模式二單檔匯出）
│   ├── os_utils/                   # Win32 UTF-8/UTF-16 轉換、安全 DLL 載入、路徑與事件工具
│   └── ui_theme/                   # Studio 與 Module UI DLL 共用的深色設計系統 Token 與繪製原語（僅供 UI 層建置期靜態連結）
├── engine/                         # 【Workflow Engine DLL】
│   ├── include/
│   └── src/                        # Manifest 索引、按需載入器、圖驗證、雙流排程器、Session 管理
├── modules/                        # 【功能模塊 DLL 集合】每個子目錄獨立編譯為獨立 DLL + Manifest
│   ├── core_delay/
│   ├── core_mouse/
│   ├── core_keyboard/
│   ├── core_capture/
│   └── core_window/
├── modules_ui/                     # 【模塊 UI DLL 集合】與 modules/ 分離編譯，各自管理 Modal UI
│   ├── core_mouse_ui/
│   └── core_capture_ui/
├── studio/                         # 【Studio UI】Win32 + Direct2D / DirectWrite 工作流設計介面
│   └── src/                        # Direct2D 畫布、節點與端口顯示管理、Manifest 載入、匯出器
├── tools/
│   ├── rpa_manifest_gen/           # 建置期工具：查詢 DLL Descriptor 自動產生 .manifest.json
│   ├── rpa_runner/                 # 極簡 CLI 執行器（驗證 Engine 脫離 Studio 獨立運作）
│   └── rpa_bundle_stub/            # 單檔封裝匯出用的極簡自解壓執行器骨架
└── tests/                          # 單元測試與整合測試（極簡自研斷言巨集，零第三方套件）
    ├── test_json/
    ├── test_abi_and_memory/
    ├── test_engine/
    └── test_modules/
```

### 14.2 【已定案】建置系統選型（D13）

> **定案規格**：**方案 A — CMake（搭配 MSVC / Clang-cl）**

- 透過自訂 CMake 函式（如 `rpa_add_module()`、`rpa_add_module_ui()`）輔助執行以下工作：
  1. 限制並檢查已宣告的 `target_link_libraries` 與 `target_include_directories`，避免目標在建置設定上連結不應依賴的層級。
  2. （注意：CMake 僅能約束**宣告的編譯與靜態連結依賴**，無法完全杜絕開發者在程式碼中透過相對路徑 `#include` 或執行期直接 `LoadLibrary` 繞過隔離；因此仍須搭配目錄規範、Code Review 與 CI 自動化檢查［如驗證產出 DLL 的 Import Table 與標頭檔引用］共同把關。）
  3. 編譯完成後自動執行 `rpa_manifest_gen` 產出最新的 `.manifest.json` 並部署至對應輸出目錄。
  4. 統一輸出目錄結構，使 Debug/Release 建置完成即可直接測試。

### 14.3 分階段開發路線圖（Phased Roadmap）

採**由底向上、先驗證 ABI 與模塊再建引擎與介面**的漸進式開發，每階段完成後皆須實際編譯與測試驗證：

1. **Phase 0：SDK、共用 ABI Header、JSON Parser 與 CMake 建置規範**
   - 實作 `sdk/` 內所有純 C ABI 標頭檔（涵蓋 `struct_size` 擴充規則、控制流自描述、`RpaOpaqueRef` 契約與 `RpaExecResult`）。
   - 完成 `common/json/`（自研極簡 UTF-8 JSON 解析/序列化器）、`common/os_utils/`、`tools/rpa_manifest_gen/`。
   - 建立 CMake 建置骨架、自訂模塊建置函式與極簡單元測試機制，並建立 `DEVELOPMENT.md` 進度記錄。
2. **Phase 1：少量基礎功能 DLL 與獨立測試程式（驗證 SDK 介面）**
   - 實作少量基礎功能模塊 DLL（如 `Delay`、`Mouse`、`Keyboard`、`Capture`）並透過 `rpa_manifest_gen` 自動產生 `.manifest.json`。
   - 撰寫脫離 Studio 與 Engine 的獨立測試程式，實際驗證 VTable 載入、自描述查詢、跨 DLL 記憶體配置/釋放、參考計數與協作式中止。
3. **Phase 2：Workflow Engine DLL 與無 UI 工作流執行測試**
   - 實作 `WorkflowEngine.dll`（Sidecar Manifest 索引、按需延遲載入、內建流程控制節點統一自描述、雙流排程、Per-Node Session 實例管理、循環依賴檢測、協作式中止與安全卸載保護）。
   - 實作極簡 CLI 執行器 `rpa_runner.exe`，以工作流 JSON 進行無 UI 完整執行測試（含條件分支、迴圈、變數、錯誤分支與中止）。
4. **Phase 3：基礎 Module UI DLL（驗證獨立設定與單節點測試）**
   - 實作首批示範性 Module UI DLL（獨立 Modal Dialog，例如座標取點設定、截圖框選與即時測試預覽）。
   - 以獨立宿主測試程式驗證 Module UI DLL 可脫離 Studio 獨立開啟、呼叫對應 Module DLL 進行單點測試並透過回呼安全回傳 JSON 設定。
5. **Phase 4：Studio UI 與完整工作流編輯、執行整合**
   - 實作 Win32 主框架與 Direct2D / DirectWrite 節點畫布（讀取 Manifest 與 Engine 內建節點描述動態生成節點、拖曳縮放、控制線與資料線區分、型態與契約版本連線驗證）。
   - 實作端口顯示規則（必須端口預設顯示、非必須端口預設隱藏、右鍵選單勾選並儲存於 `editor_layout`）。
   - 整合 Module UI DLL 呼叫、工作流存取，以及透過背景執行緒呼叫 `WorkflowEngine.dll` 執行與中止。
6. **Phase 5：最小化部署與雙模式匯出**
   - 實作 Studio 依賴分析與匯出器，支援**精簡資料夾匯出（預設）**與**單一封裝檔匯出（選用，`common/archive/` + `rpa_bundle_stub`）**。
   - 於乾淨環境驗證匯出包可完全脫離 Studio 與 UI DLL 獨立執行，並完成長時迴圈記憶體洩漏與併發穩定性測試。
7. **Phase 6：持續擴充功能模塊**
   - 依實際自動化場景需求，在不修改 Studio 與 Engine 核心程式碼的前提下，持續獨立開發與擴充新的功能模塊 DLL 與對應 Module UI DLL。

---

## 15. 已定案架構決策總表

| 編號 | 決策項目 | 最終定案規格 | 狀態 |
| :--- | :--- | :--- | :---: |
| **D1** | DLL 匯出入口風格 | **方案 A**：單一入口函式 + VTable（函式指標表） | ✅ 已定案 |
| **D2** | 模塊自描述表達方式 | **方案 C**：混合雙軌制（C 結構體核心 + 擴充 JSON 欄位） | ✅ 已定案 |
| **D3** | 資料型態系統擴充性 | **方案 B**：內建型態 + 具版本與公開操作契約的自訂不透明型別（Custom Opaque Type） | ✅ 已定案 |
| **D4** | 跨 DLL 記憶體配置策略 | **方案 A**：各 DLL 自管 Heap + 介面釋放回呼（`release_outputs`） | ✅ 已定案 |
| **D5** | 模塊版本相容策略 | **方案 A**：同 Major 自動向下相容 | ✅ 已定案 |
| **D6** | Module UI 呈現模式 | **方案 A**：獨立模態視窗（Modal Dialog），由各模塊自己的 UI 管理工具節點 | ✅ 已定案 |
| **D7** | Studio UI 繪製技術 | **方案 A**：Win32 原生視窗 + Direct2D / DirectWrite 節點畫布 | ✅ 已定案 |
| **D8** | 工作流檔案序列化格式 | **方案 A**：自研極簡標準 JSON 解析/序列化器 | ✅ 已定案 |
| **D9** | 控制流與資料流模型 | **方案 A**：顯式控制流 + 資料流分離 | ✅ 已定案 |
| **D10** | 節點實例化策略 | **方案 A**：Per-Node Instance（每個工作流節點一個實例，綁定 Session） | ✅ 已定案 |
| **D11** | 模塊掃描與載入策略 | **方案 B**：Sidecar Manifest (`.json`) 索引 + 延遲載入（Lazy Load） | ✅ 已定案 |
| **D12** | 匯出封裝形式 | **方案 A**：精簡資料夾匯出為主，**同時支援選用方案 B（單一封裝檔）** | ✅ 已定案 |
| **D13** | 建置系統選型 | **方案 A**：CMake（搭配 MSVC / Clang-cl） | ✅ 已定案 |
