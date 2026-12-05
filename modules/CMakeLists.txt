# modules/ — 純功能模塊 DLL 集合
# 嚴格隔離：每個模塊僅依賴 rpa_sdk、rpa_common (靜態內部工具) 與對應 Win32 系統庫。

rpa_add_module(core_delay
    USE_COMMON
    OUTPUT_NAME "core.delay"
    SOURCES core_delay/core_delay.cpp
)

rpa_add_module(core_mouse
    USE_COMMON
    OUTPUT_NAME "core.mouse"
    SOURCES core_mouse/core_mouse.cpp
    SYS_LIBS user32
)

rpa_add_module(core_keyboard
    USE_COMMON
    OUTPUT_NAME "core.keyboard"
    SOURCES core_keyboard/core_keyboard.cpp
    SYS_LIBS user32
)

rpa_add_module(core_capture
    USE_COMMON
    OUTPUT_NAME "core.capture"
    SOURCES core_capture/core_capture.cpp
    SYS_LIBS user32 gdi32
)

rpa_add_module(core_window
    USE_COMMON
    OUTPUT_NAME "core.window"
    SOURCES core_window/core_window.cpp
    SYS_LIBS user32
)

rpa_add_module(core_image_match
    USE_COMMON
    OUTPUT_NAME "core.image_match"
    SOURCES core_image_match/core_image_match.cpp
)

rpa_add_module(core_clipboard
    USE_COMMON
    OUTPUT_NAME "core.clipboard"
    SOURCES core_clipboard/core_clipboard.cpp
    SYS_LIBS user32
)
