# common/ — 內部純 C/C++ 輕量基礎設施（靜態庫，不對外暴露於 ABI）
add_library(rpa_common STATIC
    json/src/rpa_json.cpp
    os_utils/src/rpa_os_utils.cpp
    archive/src/rpa_archive.cpp
)

target_include_directories(rpa_common PUBLIC
    "${CMAKE_CURRENT_SOURCE_DIR}/json/include"
    "${CMAKE_CURRENT_SOURCE_DIR}/os_utils/include"
    "${CMAKE_CURRENT_SOURCE_DIR}/archive/include"
)

target_link_libraries(rpa_common PUBLIC rpa_sdk)

# common/ui_theme — Studio 與 Module UI DLL 共用的深色設計系統靜態庫
# 嚴格隔離：僅供 UI 層使用，嚴禁由功能模塊或 WorkflowEngine 連結。
add_library(rpa_ui_theme STATIC
    ui_theme/src/rpa_dpi_utils.cpp
    ui_theme/src/rpa_d2d_primitives.cpp
)

target_include_directories(rpa_ui_theme PUBLIC
    "${CMAKE_CURRENT_SOURCE_DIR}/ui_theme/include"
)

target_link_libraries(rpa_ui_theme PUBLIC
    rpa_sdk
    d2d1
    dwrite
    dwmapi
    user32
    gdi32
)
