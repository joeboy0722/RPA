# DEVELOPMENT.md — 專案開發進度與驗證紀錄

本文件持續記錄系統各開發階段（Phase 0 ～ Phase 6）的實作進度、實際編譯與測試驗證結果、已知注意事項及下一階段工作項目。所有架構規格以 [docs/ARCHITECTURE.md](docs/ARCHITECTURE.md)（v1.1）為最高依據，工程紀律以 [AGENTS.md](AGENTS.md) 為準。

---

## 當前進度總覽

- **當前階段**：Phase 6（第一批擴充已完成，核心架構 Phase 0 ～ Phase 6 全數驗證通過）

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
