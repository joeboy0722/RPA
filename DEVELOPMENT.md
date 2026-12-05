# DEVELOPMENT.md — 專案開發進度與驗證紀錄

本文件持續記錄系統各開發階段（Phase 0 ～ Phase 6）的實作進度、實際編譯與測試驗證結果、已知注意事項及下一階段工作項目。所有架構規格以 [docs/ARCHITECTURE.md](docs/ARCHITECTURE.md)（v1.1）為最高依據，工程紀律以 [AGENTS.md](AGENTS.md) 為準。

---

## 當前進度總覽

- **當前階段**：UI/UX 重構（計畫 [docs/UI_UX_REFACTOR_PLAN.md](docs/UI_UX_REFACTOR_PLAN.md)）
- **已完成**：Phase 0 ～ Phase 6 核心開發；**UI/UX 重構 U1 ～ U7 全數完成**（`11/11` CTest 通過，MSVC 0 error / 0 warning）
- **本機操作與視覺驗收**：待使用者於互動式桌面環境操作 `build/bin/Studio.exe` 與各 Module UI 進行最終視覺驗收。

---

## UI/UX 重構進度（U1 ～ U7）

### U1：Design System 基礎（已完成，2026-12-05）

- **已完成項目**：
  - 建立 `common/ui_theme/` 靜態庫 `rpa_ui_theme`（[rpa_theme_tokens.h](common/ui_theme/include/rpa_theme_tokens.h)、[rpa_dpi_utils.h](common/ui_theme/include/rpa_dpi_utils.h)、[rpa_dpi_utils.cpp](common/ui_theme/src/rpa_dpi_utils.cpp)、[rpa_d2d_primitives.h](common/ui_theme/include/rpa_d2d_primitives.h)、[rpa_d2d_primitives.cpp](common/ui_theme/src/rpa_d2d_primitives.cpp)），僅供 Studio 與 Module UI DLL 靜態連結。
  - 完成冷灰深色色彩 Token、13 種資料型別色、`ControlFlow`/`Pure` 與確定性 FNV-1a 分類色、4px 間距規範、系統圖示字型碼位表、Per-Monitor DPI 換算與 `DwmSetWindowAttribute` 深色標題列輔助、共用 D2D 繪製原語（多形狀端口、控制流箭頭、貝茲線、狀態徽章）。
  - 更新 [common/CMakeLists.txt](common/CMakeLists.txt) 與 [docs/ARCHITECTURE.md](docs/ARCHITECTURE.md) 14.1 目錄說明。
  - 新增 [tests/test_ui_theme/test_ui_theme.cpp](tests/test_ui_theme/test_ui_theme.cpp) 並註冊於 [tests/CMakeLists.txt](tests/CMakeLists.txt)。
- **編譯與測試結果**：MSVC 0 error / 0 warning；CTest `11/11` 全數通過（`100% tests passed, 0 tests failed out of 11`）。

### U7：Engine 錯誤訊息與日誌轉送 (Q4)、總回歸與最終驗證（已完成，2026-12-05）

- **已完成項目**：
  - [engine/src/engine_session.h](engine/src/engine_session.h)、[engine/src/engine_session.cpp](engine/src/engine_session.cpp)：依 Q4 決策（不修改公開 ABI），補齊 `RPA_EVENT_NODE_FINISHED` 失敗時傳遞 `last_error_.message`，以及透過 `CtxLog` 將模塊 `exec_ctx->log_fn` 轉送為 `RPA_EVENT_LOG`。
  - [tests/test_engine/test_engine.cpp](tests/test_engine/test_engine.cpp)：新增 `q4_node_finished_carries_error_message` 驗證失敗節點事件帶回錯誤訊息。
  - 修正 [modules_ui/core_window_ui/core_window_ui.cpp](modules_ui/core_window_ui/core_window_ui.cpp) `WM_CREATE` 初始化編輯框文字的跨執行緒競態。
- **依賴隔離與總回歸結果**：
  - `dumpbin /dependents` 驗證 `WorkflowEngine.dll` 與 `modules/core.delay.dll` 僅相依 `KERNEL32.dll` 與 CRT，完全無任何 UI 函式庫依賴。
  - 全專案編譯（MSVC 19.50 x64 Debug）：0 error / 0 warning。
  - CTest `11/11` 全數通過：`test_abi`、`test_json`、`test_os_utils`、`test_manifest_gen`、`test_modules`、`test_engine`、`test_module_ui`、`test_studio`、`test_export`、`test_phase6_extensions`、`test_ui_theme`。

### 實測回饋問題修復（已完成，2026-12-05）

- **畫布拖移／拉線卡頓修復**：
  - [studio_canvas.cpp](studio/src/studio_canvas.cpp)：將背景雙層迴圈逐點繪製改為快取 `ID2D1BitmapBrush`（128x128 DIP tile 單次 `FillRectangle`）；於 `StudioCanvas`、[command_bar.cpp](studio/src/ui/command_bar.cpp)、[status_bar.cpp](studio/src/ui/status_bar.cpp) 啟用 `D2D1_PRESENT_OPTIONS_IMMEDIATELY`；[main.cpp](studio/src/main.cpp) 對 `SetCursorCallback` 進行 60ms 節流且不再於滑鼠移動時重繪命令列。
- **節點右鍵選單顯示異常修復**：
  - [studio_canvas.cpp](studio/src/studio_canvas.cpp)：補上 `WM_MEASUREITEM` 與 `WM_DRAWITEM` 轉送至 `DarkPopupMenu`。
- **滑鼠節點於 Studio 執行時點擊 (0, 0) 修復**：
  - [core_mouse.cpp](modules/core_mouse/core_mouse.cpp)：將 `position` 選填輸入端口的 `default_value` 從 `MakePointValue(0, 0)` 改為 `MakeNullValue()`（`RPA_TYPE_NULL`），避免未連線時覆寫節點組態 `x`/`y`。
  - 順手修正 [core_keyboard_ui.cpp](modules_ui/core_keyboard_ui/core_keyboard_ui.cpp) `kModes` 為 `"text"` / `"key"`，並消除 [core_window_ui.cpp](modules_ui/core_window_ui/core_window_ui.cpp) `WM_CREATE` 初始化競態。
- **驗證結果**：MSVC 0 error / 0 warning；CTest `11/11` 全數通過。

### U5：Module UI 共用 Kit 與 Pickers 升級（已完成，2026-12-05）

- **已完成項目**：
  - 新增 [modules_ui/common_ui/rpa_ui_kit.h](modules_ui/common_ui/rpa_ui_kit.h) 與 [modules_ui/common_ui/rpa_ui_kit.cpp](modules_ui/common_ui/rpa_ui_kit.cpp)（編入 `rpa_ui_helpers`）：提供 `DarkDialogTheme`（DWM 深色標題列、DPI 字型、`WM_CTLCOLOR*`、自繪 Primary/Secondary/Ghost/Danger 按鈕、Header/Card/Footer 繪製）、`RunModalMessageLoop`（支援 `Esc`/`F5`）與 `QuickExecuteModule` 共用單節點測試輔助。
  - 升級 [modules_ui/common_ui/rpa_ui_pickers.cpp](modules_ui/common_ui/rpa_ui_pickers.cpp)：`PickScreenPoint` 加入 8x 像素放大鏡、十字線、座標與 `#RRGGBB` 色碼讀數、方向鍵 1px 微調；`PickScreenRect` 加入尺寸氣泡與 `Shift` 鎖定正方形；取參期間自動隱藏並恢復宿主視窗；`DrawBgraPreview` 改為深色底框。
  - 更新 [modules_ui/CMakeLists.txt](modules_ui/CMakeLists.txt)：全部 7 個 Module UI DLL 連結 `rpa_ui_helpers`。
- **編譯與測試結果**：MSVC 0 error；CTest `11/11` 全數通過。

### U6：重做全部 7 個 Module UI DLL（已完成，2026-12-05）

- **已完成項目**（嚴格保留視窗類別名稱、既有控制項 ID 與 JSON 鍵值，全數通過既有自動化測試）：
  - [core_delay_ui.cpp](modules_ui/core_delay_ui/core_delay_ui.cpp)：深色卡片外殼、毫秒/秒單位切換、`100ms/500ms/1s/3s/5s` 快速預設與單點測試。
  - [core_mouse_ui.cpp](modules_ui/core_mouse_ui/core_mouse_ui.cpp)：動作與按鍵聯動停用（`move`/`get_pos`）、整合 8x 放大鏡取點與讀取目前游標。
  - [core_keyboard_ui.cpp](modules_ui/core_keyboard_ui/core_keyboard_ui.cpp)：模式切換聯動、快捷鍵錄製與常用熱鍵下拉選單。
  - [core_capture_ui.cpp](modules_ui/core_capture_ui/core_capture_ui.cpp)：多螢幕配置縮圖可點擊選取、框選區域疊加顯示、下拉框雙向同步與截圖即時預覽。
  - [core_image_match_ui.cpp](modules_ui/core_image_match_ui/core_image_match_ui.cpp)：雙欄設計（模板卡＋縮圖、門檻滑桿雙向同步、步長、ROI 卡、測試疊圖與相似度門檻長條圖）。
  - [core_window_ui.cpp](modules_ui/core_window_ui/core_window_ui.cpp)：拖曳準星取窗、即時標題/類別篩選框、條件核取方塊與紅框測試標示。
  - [core_clipboard_ui.cpp](modules_ui/core_clipboard_ui/core_clipboard_ui.cpp)：深色模式切換與剪貼簿讀取預覽。
- **編譯與測試結果**：MSVC 0 error / 0 warning；CTest `11/11` 全數通過（`100% tests passed, 0 tests failed out of 11`）。

### U7：Engine 錯誤訊息與日誌轉送 (Q4)、總回歸與最終驗證（已完成，2026-12-05）

- **已完成項目**：
  - [engine/src/engine_session.h](engine/src/engine_session.h)、[engine/src/engine_session.cpp](engine/src/engine_session.cpp)：依 Q4 決策（不修改公開 ABI），補齊 `RPA_EVENT_NODE_FINISHED` 失敗時傳遞 `last_error_.message`，以及透過 `CtxLog` 將模塊 `exec_ctx->log_fn` 轉送為 `RPA_EVENT_LOG`。
  - [tests/test_engine/test_engine.cpp](tests/test_engine/test_engine.cpp)：新增 `q4_node_finished_carries_error_message` 驗證失敗節點事件帶回錯誤訊息。
  - 修正 [modules_ui/core_window_ui/core_window_ui.cpp](modules_ui/core_window_ui/core_window_ui.cpp) `WM_CREATE` 初始化編輯框文字的跨執行緒競態。
- **依賴隔離與總回歸結果**：
  - `dumpbin /dependents` 驗證 `WorkflowEngine.dll` 與 `modules/core.delay.dll` 僅相依 `KERNEL32.dll` 與 CRT，完全無任何 UI 函式庫依賴。
  - 全專案編譯（MSVC 19.50 x64 Debug）：0 error / 0 warning。
  - CTest `11/11` 全數通過：`test_abi`、`test_json`、`test_os_utils`、`test_manifest_gen`、`test_modules`、`test_engine`、`test_module_ui`、`test_studio`、`test_export`、`test_phase6_extensions`、`test_ui_theme`。

### 實測回饋問題修復（已完成，2026-12-05）

- **畫布拖移／拉線卡頓修復**：
  - [studio_canvas.cpp](studio/src/studio_canvas.cpp)：將背景雙層迴圈逐點繪製改為快取 `ID2D1BitmapBrush`（128x128 DIP tile 單次 `FillRectangle`）；於 `StudioCanvas`、[command_bar.cpp](studio/src/ui/command_bar.cpp)、[status_bar.cpp](studio/src/ui/status_bar.cpp) 啟用 `D2D1_PRESENT_OPTIONS_IMMEDIATELY`；[main.cpp](studio/src/main.cpp) 對 `SetCursorCallback` 進行 60ms 節流且不再於滑鼠移動時重繪命令列。
- **節點右鍵選單顯示異常修復**：
  - [studio_canvas.cpp](studio/src/studio_canvas.cpp)：補上 `WM_MEASUREITEM` 與 `WM_DRAWITEM` 轉送至 `DarkPopupMenu`。
- **滑鼠節點於 Studio 執行時點擊 (0, 0) 修復**：
  - [core_mouse.cpp](modules/core_mouse/core_mouse.cpp)：將 `position` 選填輸入端口的 `default_value` 從 `MakePointValue(0, 0)` 改為 `MakeNullValue()`（`RPA_TYPE_NULL`），避免未連線時覆寫節點組態 `x`/`y`。
  - 順手修正 [core_keyboard_ui.cpp](modules_ui/core_keyboard_ui/core_keyboard_ui.cpp) `kModes` 為 `"text"` / `"key"`，並消除 [core_window_ui.cpp](modules_ui/core_window_ui/core_window_ui.cpp) `WM_CREATE` 初始化競態。
- **驗證結果**：MSVC 0 error / 0 warning；CTest `11/11` 全數通過。

### U2：Studio 核心模型擴充與外框重構（已完成，2026-12-05）

- **已完成項目**：
  - 擴充 `studio_core`：[studio_catalog.h](studio/src/studio_catalog.h)/[studio_catalog.cpp](studio/src/studio_catalog.cpp) 補讀 `description`、`config_params` 與 `default_value`；[studio_document.h](studio/src/studio_document.h)/[studio_document.cpp](studio/src/studio_document.cpp) 新增 `DocNote`（存於 `editor_layout.notes`）、連線刪除/斷開、`input_defaults` 讀寫與片段複製貼上；新增 [studio_undo.h](studio/src/studio_undo.h)（100 步快照 Undo/Redo）。
  - 完成深色 Studio 外框與面板（`studio/src/ui/`）：[dark_menu](studio/src/ui/dark_menu.h)、[command_bar](studio/src/ui/command_bar.h)、[status_bar](studio/src/ui/status_bar.h)、[module_browser](studio/src/ui/module_browser.h)（分類樹、即時搜尋、說明卡、拖放新增）、[property_inspector](studio/src/ui/property_inspector.h)（依 Q1 僅編輯內建節點參數與未連線 `input_defaults`，外部模塊唯讀摘要＋開啟 UI DLL；含工作流變數頁籤）、[output_panel](studio/src/ui/output_panel.h)（輸出/問題雙頁籤）。
  - 更新 [studio/src/main.cpp](studio/src/main.cpp) 與 [studio/CMakeLists.txt](studio/CMakeLists.txt)：DWM 深色標題列、可拖曳分隔條、加速鍵表、`WM_DPICHANGED`、版面偏好儲存 `Studio.settings.json`。
- **編譯與測試結果**：MSVC 0 error；CTest `11/11` 全數通過（含 `test_phase6_extensions` 91/91 檢查通過）。

### U3 & U4：Direct2D 節點畫布全面重構與執行回饋整合（已完成，2026-12-05）

- **已完成項目**：
  - 重構 [studio/src/studio_canvas.h](studio/src/studio_canvas.h) 與 [studio/src/studio_canvas.cpp](studio/src/studio_canvas.cpp)：
    - 16/128 DIP 格線與 LOD（< 0.5 隱藏端口標籤、< 0.3 簡化標題卡）、動態寬度（180～320 DIP）、頂端分類色條、多形狀端口（實心/空心）、未連線預設值行內顯示、通用底部參數摘要、備註框繪製/拖曳/縮放。
    - 多選與框選（Marquee）、批次拖曳 8px 吸附（`Alt` 暫停）、`Space`/中鍵平移、游標錨點縮放、`F`/`Home` 視口聚焦、連線選取與刪除、`Alt`+點端口斷開、拖線相容性提示與空白處放開自動篩選快速新增、`Tab`/右鍵快速新增搜尋面板、深色右鍵選單、右下角可切換迷你地圖（`M`）。
    - U4 執行回饋：執行中琥珀描邊脈動＋流動虛線（僅執行期間啟用 16ms Timer）、耗時徽章（ms）、成功綠勾、失敗紅框＋錯誤氣泡、執行期間唯讀保護、驗證失敗定位節點。
  - 擴充 [tests/test_studio/test_studio.cpp](tests/test_studio/test_studio.cpp) 新增 `u3_catalog_params_edges_notes_fragment_and_undo` 驗證連線刪除、備註框序列化與匯出剝離、片段複製貼上 ID 重映射、Undo/Redo 與 `config_params` 解析。
- **編譯與測試結果**：MSVC 0 error / 0 warning；CTest `11/11` 全數通過（`100% tests passed, 0 tests failed out of 11`）。

### U7：Engine 錯誤訊息與日誌轉送 (Q4)、總回歸與最終驗證（已完成，2026-12-05）

- **已完成項目**：
  - [engine/src/engine_session.h](engine/src/engine_session.h)、[engine/src/engine_session.cpp](engine/src/engine_session.cpp)：依 Q4 決策（不修改公開 ABI），補齊 `RPA_EVENT_NODE_FINISHED` 失敗時傳遞 `last_error_.message`，以及透過 `CtxLog` 將模塊 `exec_ctx->log_fn` 轉送為 `RPA_EVENT_LOG`。
  - [tests/test_engine/test_engine.cpp](tests/test_engine/test_engine.cpp)：新增 `q4_node_finished_carries_error_message` 驗證失敗節點事件帶回錯誤訊息。
  - 修正 [modules_ui/core_window_ui/core_window_ui.cpp](modules_ui/core_window_ui/core_window_ui.cpp) `WM_CREATE` 初始化編輯框文字的跨執行緒競態。
- **依賴隔離與總回歸結果**：
  - `dumpbin /dependents` 驗證 `WorkflowEngine.dll` 與 `modules/core.delay.dll` 僅相依 `KERNEL32.dll` 與 CRT，完全無任何 UI 函式庫依賴。
  - 全專案編譯（MSVC 19.50 x64 Debug）：0 error / 0 warning。
  - CTest `11/11` 全數通過：`test_abi`、`test_json`、`test_os_utils`、`test_manifest_gen`、`test_modules`、`test_engine`、`test_module_ui`、`test_studio`、`test_export`、`test_phase6_extensions`、`test_ui_theme`。

### 實測回饋問題修復（已完成，2026-12-05）

- **畫布拖移／拉線卡頓修復**：
  - [studio_canvas.cpp](studio/src/studio_canvas.cpp)：將背景雙層迴圈逐點繪製改為快取 `ID2D1BitmapBrush`（128x128 DIP tile 單次 `FillRectangle`）；於 `StudioCanvas`、[command_bar.cpp](studio/src/ui/command_bar.cpp)、[status_bar.cpp](studio/src/ui/status_bar.cpp) 啟用 `D2D1_PRESENT_OPTIONS_IMMEDIATELY`；[main.cpp](studio/src/main.cpp) 對 `SetCursorCallback` 進行 60ms 節流且不再於滑鼠移動時重繪命令列。
- **節點右鍵選單顯示異常修復**：
  - [studio_canvas.cpp](studio/src/studio_canvas.cpp)：補上 `WM_MEASUREITEM` 與 `WM_DRAWITEM` 轉送至 `DarkPopupMenu`。
- **滑鼠節點於 Studio 執行時點擊 (0, 0) 修復**：
  - [core_mouse.cpp](modules/core_mouse/core_mouse.cpp)：將 `position` 選填輸入端口的 `default_value` 從 `MakePointValue(0, 0)` 改為 `MakeNullValue()`（`RPA_TYPE_NULL`），避免未連線時覆寫節點組態 `x`/`y`。
  - 順手修正 [core_keyboard_ui.cpp](modules_ui/core_keyboard_ui/core_keyboard_ui.cpp) `kModes` 為 `"text"` / `"key"`，並消除 [core_window_ui.cpp](modules_ui/core_window_ui/core_window_ui.cpp) `WM_CREATE` 初始化競態。
- **驗證結果**：MSVC 0 error / 0 warning；CTest `11/11` 全數通過。

### U5：Module UI 共用 Kit 與 Pickers 升級（已完成，2026-12-05）

- **已完成項目**：
  - 新增 [modules_ui/common_ui/rpa_ui_kit.h](modules_ui/common_ui/rpa_ui_kit.h) 與 [modules_ui/common_ui/rpa_ui_kit.cpp](modules_ui/common_ui/rpa_ui_kit.cpp)（編入 `rpa_ui_helpers`）：提供 `DarkDialogTheme`（DWM 深色標題列、DPI 字型、`WM_CTLCOLOR*`、自繪 Primary/Secondary/Ghost/Danger 按鈕、Header/Card/Footer 繪製）、`RunModalMessageLoop`（支援 `Esc`/`F5`）與 `QuickExecuteModule` 共用單節點測試輔助。
  - 升級 [modules_ui/common_ui/rpa_ui_pickers.cpp](modules_ui/common_ui/rpa_ui_pickers.cpp)：`PickScreenPoint` 加入 8x 像素放大鏡、十字線、座標與 `#RRGGBB` 色碼讀數、方向鍵 1px 微調；`PickScreenRect` 加入尺寸氣泡與 `Shift` 鎖定正方形；取參期間自動隱藏並恢復宿主視窗；`DrawBgraPreview` 改為深色底框。
  - 更新 [modules_ui/CMakeLists.txt](modules_ui/CMakeLists.txt)：全部 7 個 Module UI DLL 連結 `rpa_ui_helpers`。
- **編譯與測試結果**：MSVC 0 error；CTest `11/11` 全數通過。

### U6：重做全部 7 個 Module UI DLL（已完成，2026-12-05）

- **已完成項目**（嚴格保留視窗類別名稱、既有控制項 ID 與 JSON 鍵值，全數通過既有自動化測試）：
  - [core_delay_ui.cpp](modules_ui/core_delay_ui/core_delay_ui.cpp)：深色卡片外殼、毫秒/秒單位切換、`100ms/500ms/1s/3s/5s` 快速預設與單點測試。
  - [core_mouse_ui.cpp](modules_ui/core_mouse_ui/core_mouse_ui.cpp)：動作與按鍵聯動停用（`move`/`get_pos`）、整合 8x 放大鏡取點與讀取目前游標。
  - [core_keyboard_ui.cpp](modules_ui/core_keyboard_ui/core_keyboard_ui.cpp)：模式切換聯動、快捷鍵錄製與常用熱鍵下拉選單。
  - [core_capture_ui.cpp](modules_ui/core_capture_ui/core_capture_ui.cpp)：多螢幕配置縮圖可點擊選取、框選區域疊加顯示、下拉框雙向同步與截圖即時預覽。
  - [core_image_match_ui.cpp](modules_ui/core_image_match_ui/core_image_match_ui.cpp)：雙欄設計（模板卡＋縮圖、門檻滑桿雙向同步、步長、ROI 卡、測試疊圖與相似度門檻長條圖）。
  - [core_window_ui.cpp](modules_ui/core_window_ui/core_window_ui.cpp)：拖曳準星取窗、即時標題/類別篩選框、條件核取方塊與紅框測試標示。
  - [core_clipboard_ui.cpp](modules_ui/core_clipboard_ui/core_clipboard_ui.cpp)：深色模式切換與剪貼簿讀取預覽。
- **編譯與測試結果**：MSVC 0 error / 0 warning；CTest `11/11` 全數通過（`100% tests passed, 0 tests failed out of 11`）。

### U7：Engine 錯誤訊息與日誌轉送 (Q4)、總回歸與最終驗證（已完成，2026-12-05）

- **已完成項目**：
  - [engine/src/engine_session.h](engine/src/engine_session.h)、[engine/src/engine_session.cpp](engine/src/engine_session.cpp)：依 Q4 決策（不修改公開 ABI），補齊 `RPA_EVENT_NODE_FINISHED` 失敗時傳遞 `last_error_.message`，以及透過 `CtxLog` 將模塊 `exec_ctx->log_fn` 轉送為 `RPA_EVENT_LOG`。
  - [tests/test_engine/test_engine.cpp](tests/test_engine/test_engine.cpp)：新增 `q4_node_finished_carries_error_message` 驗證失敗節點事件帶回錯誤訊息。
  - 修正 [modules_ui/core_window_ui/core_window_ui.cpp](modules_ui/core_window_ui/core_window_ui.cpp) `WM_CREATE` 初始化編輯框文字的跨執行緒競態。
- **依賴隔離與總回歸結果**：
  - `dumpbin /dependents` 驗證 `WorkflowEngine.dll` 與 `modules/core.delay.dll` 僅相依 `KERNEL32.dll` 與 CRT，完全無任何 UI 函式庫依賴。
  - 全專案編譯（MSVC 19.50 x64 Debug）：0 error / 0 warning。
  - CTest `11/11` 全數通過：`test_abi`、`test_json`、`test_os_utils`、`test_manifest_gen`、`test_modules`、`test_engine`、`test_module_ui`、`test_studio`、`test_export`、`test_phase6_extensions`、`test_ui_theme`。

### 實測回饋問題修復（已完成，2026-12-05）

- **畫布拖移／拉線卡頓修復**：
  - [studio_canvas.cpp](studio/src/studio_canvas.cpp)：將背景雙層迴圈逐點繪製改為快取 `ID2D1BitmapBrush`（128x128 DIP tile 單次 `FillRectangle`）；於 `StudioCanvas`、[command_bar.cpp](studio/src/ui/command_bar.cpp)、[status_bar.cpp](studio/src/ui/status_bar.cpp) 啟用 `D2D1_PRESENT_OPTIONS_IMMEDIATELY`；[main.cpp](studio/src/main.cpp) 對 `SetCursorCallback` 進行 60ms 節流且不再於滑鼠移動時重繪命令列。
- **節點右鍵選單顯示異常修復**：
  - [studio_canvas.cpp](studio/src/studio_canvas.cpp)：補上 `WM_MEASUREITEM` 與 `WM_DRAWITEM` 轉送至 `DarkPopupMenu`。
- **滑鼠節點於 Studio 執行時點擊 (0, 0) 修復**：
  - [core_mouse.cpp](modules/core_mouse/core_mouse.cpp)：將 `position` 選填輸入端口的 `default_value` 從 `MakePointValue(0, 0)` 改為 `MakeNullValue()`（`RPA_TYPE_NULL`），避免未連線時覆寫節點組態 `x`/`y`。
  - 順手修正 [core_keyboard_ui.cpp](modules_ui/core_keyboard_ui/core_keyboard_ui.cpp) `kModes` 為 `"text"` / `"key"`，並消除 [core_window_ui.cpp](modules_ui/core_window_ui/core_window_ui.cpp) `WM_CREATE` 初始化競態。
- **驗證結果**：MSVC 0 error / 0 warning；CTest `11/11` 全數通過。

---

## Phase 6：零侵入持續擴充功能模塊與 Module UI DLL

> **零侵入驗證**：本階段**未修改 `studio/` 與 `engine/` 任何既有程式碼**，即完成全部新模塊與 UI 的自動發現、編輯配對與工作流執行。

### 已完成項目

1. **新增獨立功能模塊 DLL（`modules/`，自動產出 `.manifest.json`）**
   - [modules/core_window/core_window.cpp](modules/core_window/core_window.cpp)（`core.window.dll`，`module_id: "core.window.find"`）：透過 Win32 `EnumWindows` 搜尋視窗，輸出 `WindowHandle`、`Rect`、`found` 與 `matched_title`，支援 `"found"` / `"not_found"` 雙控制流出口。
   - [modules/core_image_match/core_image_match.cpp](modules/core_image_match/core_image_match.cpp)（`core.image_match.dll`，`module_id: "core.vision.template_match"`）：純 C++ 實作 `BGRA8` 灰階正規化絕對差相似度比對，支援選填 `template_path`（純 C++ 讀取 24/32-bit BMP）、ROI 搜尋區域（`roi_x/y/width/height`）、協作式中止與 `"found"` / `"not_found"` 雙出口。
   - [modules/core_clipboard/core_clipboard.cpp](modules/core_clipboard/core_clipboard.cpp)（`core.clipboard.dll`，`module_id: "core.clipboard"`）：透過 Win32 `OpenClipboard` / `GetClipboardData` / `SetClipboardData` 實作 UTF-8 系統剪貼簿讀寫。

2. **共用 Win32 互動取參工具與全 7 個模塊專屬 UI DLL（`modules_ui/`，自動產出 `.manifest.json`）**
   - [modules_ui/common_ui/rpa_ui_pickers.h](modules_ui/common_ui/rpa_ui_pickers.h)、[modules_ui/common_ui/rpa_ui_pickers.cpp](modules_ui/common_ui/rpa_ui_pickers.cpp)：純 Win32 + GDI 互動取參工具（全虛擬桌面十字準星取點、全虛擬桌面拖曳框選區域並以 `SetWindowPos` 覆蓋副螢幕、頂層穿透式紅框標示視窗、BMP 讀寫與影像縮圖預覽）。
   - [modules_ui/core_window_ui/core_window_ui.cpp](modules_ui/core_window_ui/core_window_ui.cpp)（`core.window.ui.dll`）：支援**拖曳準星選取視窗**、**列舉目前視窗清單**、搜尋條件核取方塊、保留手動輸入，以及「測試搜尋並標示」紅框標示目標視窗。
   - [modules_ui/core_mouse_ui/core_mouse_ui.cpp](modules_ui/core_mouse_ui/core_mouse_ui.cpp)（`core.mouse.ui.dll`）：新增**螢幕取點...**互動工具，保留讀取目前座標、手動輸入與測試執行。
   - [modules_ui/core_keyboard_ui/core_keyboard_ui.cpp](modules_ui/core_keyboard_ui/core_keyboard_ui.cpp)（`core.keyboard.ui.dll`）：新增**錄製熱鍵**、**常用熱鍵選單**、保留手動輸入與驗證設定。
   - [modules_ui/core_delay_ui/core_delay_ui.cpp](modules_ui/core_delay_ui/core_delay_ui.cpp)（`core.delay.ui.dll`）：新增快速預設按鈕（`100ms`/`500ms`/`1000ms`/`3000ms`），保留手動輸入與測試執行。
   - [modules_ui/core_capture_ui/core_capture_ui.cpp](modules_ui/core_capture_ui/core_capture_ui.cpp)（`core.capture.ui.dll`）：提供**選擇螢幕下拉選單**（`EnumDisplayMonitors` 列舉「全部螢幕 (虛擬桌面)」與各實體螢幕解析度及座標）、**螢幕框選區域...**、全部螢幕重設、手動輸入與**測試截圖即時縮圖預覽**。
   - [modules_ui/core_image_match_ui/core_image_match_ui.cpp](modules_ui/core_image_match_ui/core_image_match_ui.cpp)（`core.image_match.ui.dll`）：提供**框選擷取模板 (.bmp)...**、**瀏覽模板**、模板縮圖預覽、**框選搜尋區域 (ROI)...**、手動調整參數與**虛擬桌面全螢幕測試比對紅框結果預覽**。
   - [modules_ui/core_clipboard_ui/core_clipboard_ui.cpp](modules_ui/core_clipboard_ui/core_clipboard_ui.cpp)（`core.clipboard.ui.dll`）：提供 `get`/`set` 模式切換與讀取剪貼簿預覽。

3. **Phase 6 擴充整合測試（`tests/test_phase6_extensions/`）**
   - [tests/test_phase6_extensions/test_phase6_extensions.cpp](tests/test_phase6_extensions/test_phase6_extensions.cpp)：驗證 `NodeCatalog` 零修改自動發現全部 7 個外部模塊與 7 個 UI DLL、各新模塊單元測試（含 `template_path` BMP 與 ROI）、跨模塊視覺 RPA 端對端工作流，以及全部新增與升級 UI DLL 獨立模態視窗測試。

4. **多螢幕虛擬桌面擷取與 Per-Monitor DPI 支援修正**
   - [modules/core_capture/core_capture.cpp](modules/core_capture/core_capture.cpp)：未指定視窗且 `width <= 0 || height <= 0` 時，改用 `SM_XVIRTUALSCREEN`、`SM_YVIRTUALSCREEN`、`SM_CXVIRTUALSCREEN`、`SM_CYVIRTUALSCREEN` 擷取完整虛擬桌面（包含第二台以上螢幕與負座標區域）。
   - [studio/src/main.cpp](studio/src/main.cpp)、[tools/rpa_runner/main.cpp](tools/rpa_runner/main.cpp)：程式啟動時動態啟用 `SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2)`（並備援 `SetProcessDPIAware`），確保多螢幕不同 DPI 縮放比例下座標與截圖解析度精準。

### 實際編譯與測試執行結果（2026-12-05）

- **建置工具鏈**：MSVC 19.50.35728.0 (x64) + Ninja + CMake 4.2.1（Debug）
- **編譯結果**：全專案編譯連結成功（0 error），產出所有功能模塊、UI DLL、Engine、`Studio.exe`、`rpa_runner.exe`、`rpa_bundle_stub.exe` 與 `rpa_manifest_gen.exe`。
- **CTest 測試結果**：`100% tests passed, 0 tests failed out of 10`
  - `1/10 test_abi` — Passed
  - `2/10 test_json` — Passed
  - `3/10 test_os_utils` — Passed
  - `4/10 test_manifest_gen` — Passed
  - `5/10 test_modules` — Passed
  - `6/10 test_engine` — Passed
  - `7/10 test_module_ui` — Passed
  - `8/10 test_studio` — Passed
  - `9/10 test_export` — Passed
  - `10/10 test_phase6_extensions` — Passed

---

## UI/UX 重構與實測回饋修復（已完成，2026-12-05）

1. **設定來源優先權一致化（`Config` 與 `input_defaults`）**
   - 將可覆寫節點 `config` 的輸入端口預設值統一改為 `MakeNullValue()`（`RPA_TYPE_NULL`）：包含 [modules/core_mouse/core_mouse.cpp](modules/core_mouse/core_mouse.cpp)（`position`）、[modules/core_delay/core_delay.cpp](modules/core_delay/core_delay.cpp)（`duration_ms`）、[modules/core_capture/core_capture.cpp](modules/core_capture/core_capture.cpp)（`region`）、[modules/core_keyboard/core_keyboard.cpp](modules/core_keyboard/core_keyboard.cpp)（`interval_ms`）與 [modules/core_image_match/core_image_match.cpp](modules/core_image_match/core_image_match.cpp)（`threshold`）。
   - 未連線且未在 Studio 右側明確覆寫時，執行階段自動沿用模塊設定視窗儲存的 `config`；一旦於右側覆寫或透過資料線連入新值，則優先使用覆寫值／連線值。
   - [studio/src/ui/property_inspector.cpp](studio/src/ui/property_inspector.cpp)：當端口 `default_value` 為 `null` 時顯示留空輸入框並加上提示文字「跟隨節點設定 (留空)」；僅在實際輸入非空內容時寫入 `input_defaults`，清空時清除覆寫。

2. **對話框建立與測試穩定性修復**
   - [modules_ui/core_window_ui/core_window_ui.cpp](modules_ui/core_window_ui/core_window_ui.cpp)：移除主視窗 `CreateWindowExW` 的 `WS_VISIBLE`，改於建立完成後再呼叫 `ShowWindow(hwnd, SW_SHOW)`；並於 [tests/test_phase6_extensions/test_phase6_extensions.cpp](tests/test_phase6_extensions/test_phase6_extensions.cpp) 的 `WaitForDialog` 加入 `IsWindowVisible` 檢查，消除跨執行緒輪詢搶跑。

3. **全域執行中止熱鍵保護（`Shift+F5`）**
   - [studio/src/main.cpp](studio/src/main.cpp)：在工作流開始執行期間向系統註冊全域熱鍵 `RegisterHotKey(..., MOD_SHIFT | MOD_NOREPEAT, VK_F5)`，並搭配 `IDT_RUN_CLOCK` 計時器中的 `GetAsyncKeyState` 備援偵測，確保滑鼠離開 Studio 或視窗失去前景焦點時仍可隨時按 `Shift+F5` 立即請求中止；執行結束或關閉視窗時自動註銷 `UnregisterHotKey`。

4. **最新完整建置與 CTest 驗證結果（2026-12-05）**
   - **建置結果**：MSVC x64 + Ninja（Debug）全專案建置通過，0 errors。
   - **CTest 結果**：`100% tests passed, 0 tests failed out of 11`。

---

## Phase 5 ～ Phase 0 已完成項目摘要

- **Phase 5**：`common/archive/`、`rpa_bundle_stub.exe`、Studio 雙模式最小化匯出器（精簡資料夾＋單一 `.exe` 封裝檔）與 `test_export`（CTest 9/9 Passed）。
- **Phase 4**：`Studio.exe`（Win32 + Direct2D/DirectWrite 畫布、動態目錄掃描、端口顯示規則、右鍵選單、背景執行整合）與 `test_studio`（CTest 8/8 Passed）。
- **Phase 3**：`core.delay.ui.dll`、`core.mouse.ui.dll` 與獨立宿主測試 `test_module_ui`（CTest 7/7 Passed）。
- **Phase 2**：`WorkflowEngine.dll`、`rpa_runner.exe` 與無 UI 引擎測試 `test_engine`（CTest 6/6 Passed）。
- **Phase 1**：`core.delay.dll`、`core.mouse.dll`、`core.keyboard.dll`、`core.capture.dll` 與獨立模塊測試 `test_modules`（CTest 5/5 Passed）。
- **Phase 0**：`sdk/` 純 C ABI Header、`common/json/`、`common/os_utils/`、`rpa_manifest_gen`、`cmake/RpaHelpers.cmake`（CTest 4/4 Passed）。

---

## 已知問題與注意事項

- **建置環境**：本機 PATH 中存在 `D:\VPN\mingw64\bin`，建置時須先載入 MSVC `vcvars64.bat` 並顯式指定 `-DCMAKE_C_COMPILER=cl -DCMAKE_CXX_COMPILER=cl`。
- **非交互式／鎖定桌面環境限制**：在無交互式桌面權限的工作階段下，Windows GDI 桌面 `BitBlt`（`GetDC(nullptr)`）會回傳 `ERROR_INVALID_HANDLE (6)`，而指定真實 `HWND` 的 `PrintWindow` 視窗擷取可正常運作。

---

## 後續擴充方向（Phase 6 持續演進）

- 可依實際需求持續新增檔案讀寫（`core.file`）、HTTP/進程啟動（`core.process`）、文字/正則處理或進階視窗控制模塊與對應 UI DLL，無需更動核心引擎或 Studio。
