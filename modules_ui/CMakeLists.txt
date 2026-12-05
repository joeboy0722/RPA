# modules_ui/ — 模塊專屬 UI DLL 集合
# 嚴格隔離：僅連結 rpa_sdk、rpa_common 與 OS 原生 UI 庫，禁止依賴 Studio 或 WorkflowEngine。

add_library(rpa_ui_helpers STATIC
    common_ui/rpa_ui_pickers.cpp
    common_ui/rpa_ui_kit.cpp
)
target_include_directories(rpa_ui_helpers PUBLIC
    "${CMAKE_CURRENT_SOURCE_DIR}/common_ui"
)
target_link_libraries(rpa_ui_helpers PUBLIC rpa_common rpa_ui_theme user32 gdi32 dwmapi)

rpa_add_module_ui(core_delay_ui
    USE_COMMON
    OUTPUT_NAME "core.delay.ui"
    SOURCES core_delay_ui/core_delay_ui.cpp
    SYS_LIBS rpa_ui_helpers user32 gdi32
)

rpa_add_module_ui(core_mouse_ui
    USE_COMMON
    OUTPUT_NAME "core.mouse.ui"
    SOURCES core_mouse_ui/core_mouse_ui.cpp
    SYS_LIBS rpa_ui_helpers user32 gdi32
)

rpa_add_module_ui(core_window_ui
    USE_COMMON
    OUTPUT_NAME "core.window.ui"
    SOURCES core_window_ui/core_window_ui.cpp
    SYS_LIBS rpa_ui_helpers user32 gdi32
)

rpa_add_module_ui(core_keyboard_ui
    USE_COMMON
    OUTPUT_NAME "core.keyboard.ui"
    SOURCES core_keyboard_ui/core_keyboard_ui.cpp
    SYS_LIBS rpa_ui_helpers user32 gdi32
)

rpa_add_module_ui(core_capture_ui
    USE_COMMON
    OUTPUT_NAME "core.capture.ui"
    SOURCES core_capture_ui/core_capture_ui.cpp
    SYS_LIBS rpa_ui_helpers user32 gdi32
)

rpa_add_module_ui(core_image_match_ui
    USE_COMMON
    OUTPUT_NAME "core.image_match.ui"
    SOURCES core_image_match_ui/core_image_match_ui.cpp
    SYS_LIBS rpa_ui_helpers user32 gdi32 comdlg32
)

rpa_add_module_ui(core_clipboard_ui
    USE_COMMON
    OUTPUT_NAME "core.clipboard.ui"
    SOURCES core_clipboard_ui/core_clipboard_ui.cpp
    SYS_LIBS rpa_ui_helpers user32 gdi32
)
