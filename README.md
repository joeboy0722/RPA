# RPA Automation System

一套基於**純 C/C++ 與零第三方套件依賴**打造的輕量化、模組化 Windows 桌面節點式自動化（RPA）腳本設計與執行平台。

本專案從底層純 C ABI、JSON 解析器、雙流工作流引擎、獨立功能模塊與介面 DLL，到 Direct2D 節點編輯器皆以原生技術獨立實作，兼顧低記憶體佔用、可攜式部署與高擴充性。

---

## 核心特色

- **純 C/C++17、零第三方依賴**：僅使用標準函式庫與 Windows 原生 API（Win32、Direct2D、DirectWrite、GDI），無外部 UI 框架或執行期依賴。
- **嚴格分層與純 C ABI 插件架構**：
  - 所有跨 DLL 介面僅透過 `sdk/` 定義的純 C ABI、定寬整數與 `struct_size` 版本相容契約溝通。
  - 建置期自動掃描產出 `.manifest.json`，**Studio 與 Workflow Engine 不需修改任何程式碼**即可自動發現並載入新功能模塊。
- **現代化深色節點式 Studio（Direct2D / DirectWrite）**：
  - 無邊框深色工作區、高 DPI / Per-Monitor DPI V2 適應、畫布縮放與平移、節點拖曳、框選與多選、Undo/Redo 與畫布備註框。
  - **執行與安全中止**：支援 `F5` 執行、`Shift+F5` 停止；工作流執行期間自動註冊**全域 `Shift+F5` 熱鍵與非同步按鍵備援偵測**，即使滑鼠點擊外部視窗或失去焦點仍可即時中止。
- **獨立 Module UI DLL**：
  - 每個功能模塊皆有專屬的原生深色設定視窗，支援螢幕十字準星取點、全虛擬桌面框選區域、視窗準星選取與清單篩選、熱鍵錄製、即時測試與結果預覽。
  - UI DLL 不綁定 Studio，亦可由任意外部宿主程式獨立載入與測試。
- **雙模式最小化匯出**：
  - 支援匯出精簡可執行資料夾（依實際使用模塊精簡打包）以及單一可執行封裝檔（`.exe`，透過 `rpa_bundle_stub` 解包執行）。

---

## 目錄結構

```text
├── sdk/                 # 純 C ABI 標頭檔與記憶體／版本契約
├── common/              # 共用基礎工具（自研 JSON Parser、OS 工具、封裝歸檔、深色 UI 主題庫）
├── engine/              # WorkflowEngine.dll（Manifest 索引、按需載入、控制流＋資料流雙流排程）
├── modules/             # 功能模塊 DLL（core.delay / mouse / keyboard / capture / window / image_match / clipboard）
├── modules_ui/          # 對應模塊獨立設定視窗 DLL（含全螢幕取點／框選／視窗標示互動工具）
├── studio/              # Studio.exe（Win32 + Direct2D/DirectWrite 視覺化節點編輯器與執行宿主）
├── tools/
│   ├── rpa_manifest_gen # 建置期自動掃描 DLL 產出 .manifest.json 工具
│   ├── rpa_runner       # 無 UI 命令列工作流執行器
│   └── rpa_bundle_stub  # 單一封裝檔執行啟動器
├── tests/               # 11 組 CTest 單元與整合測試（含 ABI、Engine、UI、Studio、匯出與擴充測試）
├── docs/                # 架構規格文件（ARCHITECTURE.md）與 UI/UX 重構計畫
├── CMakeLists.txt       # 頂層 CMake 建置設定（C11 / C++17）
└── DEVELOPMENT.md       # 各階段開發進度與驗證紀錄
```

---

## 內建與擴充功能模塊

| 模塊 ID | 檔案 | 說明 |
| :--- | :--- | :--- |
| `core.delay` | `core.delay.dll` / `core.delay.ui.dll` | 毫秒級延遲等待，支援協作式即時中止與快速預設值 |
| `core.mouse` | `core.mouse.dll` / `core.mouse.ui.dll` | 滑鼠移動、點擊與滾輪控制，支援螢幕準星取點 |
| `core.keyboard` | `core.keyboard.dll` / `core.keyboard.ui.dll` | 鍵盤按鍵與文字輸入，支援熱鍵錄製與常用快捷鍵選單 |
| `core.capture` | `core.capture.dll` / `core.capture.ui.dll` | 多螢幕虛擬桌面／指定視窗／自訂區域截圖與縮圖預覽 |
| `core.window.find` | `core.window.dll` / `core.window.ui.dll` | 依標題或類別搜尋視窗，支援準星選取與紅框測試標示 |
| `core.vision.template_match` | `core.image_match.dll` / `core.image_match.ui.dll` | `BGRA8` 模板影像比對、ROI 區域框選與結果標示預覽 |
| `core.clipboard` | `core.clipboard.dll` / `core.clipboard.ui.dll` | UTF-8 系統剪貼簿讀取與寫入 |

---

## 建置與測試

### 環境需求

- **作業系統**：Windows 10（1809 以上）或 Windows 11
- **編譯器**：Visual Studio 2022 / Build Tools（MSVC x64，支援 C11 與 C++17）
- **建置工具**：CMake 3.20 以上、Ninja（或 MSBuild）

### 使用 MSVC + Ninja 建置

請於 **x64 Native Tools Command Prompt for VS**（或先行載入 `vcvars64.bat` 的終端機）執行：

```cmd
cmake -B build -G Ninja -DCMAKE_BUILD_TYPE=Debug -DCMAKE_C_COMPILER=cl -DCMAKE_CXX_COMPILER=cl
cmake --build build
```

建置完成後，所有執行檔與外掛會輸出至 `build/bin/`：
- `build/bin/Studio.exe`：節點式工作流設計平台
- `build/bin/rpa_runner.exe`：命令列工作流執行器

### 執行自動化測試

```cmd
ctest --test-dir build --output-on-failure
```

包含以下 11 項測試：`test_abi`、`test_json`、`test_os_utils`、`test_manifest_gen`、`test_modules`、`test_engine`、`test_module_ui`、`test_studio`、`test_export`、`test_phase6_extensions`、`test_ui_theme`。

---

## 文件與授權

- 系統最高架構規格請參閱 [docs/ARCHITECTURE.md](docs/ARCHITECTURE.md)。
- 各階段開發與驗證紀錄請參閱 [DEVELOPMENT.md](DEVELOPMENT.md)。
- 本專案採用 [MIT License](LICENSE) 授權。
