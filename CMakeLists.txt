cmake_minimum_required(VERSION 3.20)

project(RPA_Automation_System
    VERSION 0.1.0
    DESCRIPTION "輕量化模組化自動化腳本系統"
    LANGUAGES C CXX
)

# 語言標準：純 C11 與 C++17，嚴格禁止非標準擴充
set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_C_EXTENSIONS OFF)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

# 統一輸出目錄結構，確保建置後即可直接執行與測試
set(RPA_BIN_DIR "${CMAKE_BINARY_DIR}/bin")
set(RPA_MODULES_DIR "${RPA_BIN_DIR}/modules")
set(RPA_MODULES_UI_DIR "${RPA_BIN_DIR}/modules_ui")

set(CMAKE_RUNTIME_OUTPUT_DIRECTORY "${RPA_BIN_DIR}")
set(CMAKE_LIBRARY_OUTPUT_DIRECTORY "${RPA_BIN_DIR}")
set(CMAKE_ARCHIVE_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/lib")

# 編譯器警告與 UTF-8 編碼設定
if(MSVC)
    add_compile_options(/W4 /utf-8 /permissive-)
    add_compile_definitions(_CRT_SECURE_NO_WARNINGS NOMINMAX UNICODE _UNICODE)
else()
    add_compile_options(-Wall -Wextra -Wpedantic)
endif()

# 啟用 CTest
enable_testing()

# 載入專案建置與依賴隔離輔助巨集
list(APPEND CMAKE_MODULE_PATH "${CMAKE_CURRENT_SOURCE_DIR}/cmake")
include(RpaHelpers)

# 依分層順序加入子目錄
add_subdirectory(sdk)
add_subdirectory(common)
add_subdirectory(engine)
add_subdirectory(tools/rpa_manifest_gen)
add_subdirectory(tools/rpa_runner)
add_subdirectory(tools/rpa_bundle_stub)
add_subdirectory(modules)
add_subdirectory(modules_ui)
add_subdirectory(studio)
add_subdirectory(tests)
