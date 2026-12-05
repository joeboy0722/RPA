# studio/ — Studio UI (Win32 + Direct2D / DirectWrite)
# 嚴格隔離：僅依賴 rpa_sdk、rpa_common、WorkflowEngine 與 OS 原生 UI 庫，
# 不硬編碼任何模塊或控制流節點定義。

add_library(studio_core STATIC
    src/studio_catalog.cpp
    src/studio_document.cpp
    src/studio_exporter.cpp
)

target_include_directories(studio_core PUBLIC
    "${CMAKE_CURRENT_SOURCE_DIR}/src"
)

target_link_libraries(studio_core PUBLIC
    rpa_sdk
    rpa_common
    WorkflowEngine
)

add_executable(Studio WIN32
    src/main.cpp
    src/studio_canvas.cpp
)

target_link_libraries(Studio PRIVATE
    studio_core
    d2d1
    dwrite
    user32
    gdi32
    comdlg32
)
