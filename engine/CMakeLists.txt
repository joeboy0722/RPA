# engine/ — WorkflowEngine.dll
# 嚴格隔離：僅連結 rpa_sdk 與 rpa_common，禁止依賴任何 modules/、modules_ui/ 或 studio/。

add_library(WorkflowEngine SHARED
    src/builtin_nodes.cpp
    src/module_registry.cpp
    src/workflow_parser.cpp
    src/engine_session.cpp
    src/engine_api.cpp
)

target_link_libraries(WorkflowEngine PRIVATE
    rpa_sdk
    rpa_common
)

target_compile_definitions(WorkflowEngine PRIVATE RPA_BUILDING_DLL)
