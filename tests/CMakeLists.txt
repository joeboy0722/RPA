# tests/ — 零第三方依賴單元與整合測試

add_executable(test_abi
    test_abi/test_abi_c.c
    test_abi/test_abi_cpp.cpp
)
target_link_libraries(test_abi PRIVATE rpa_sdk)
add_test(NAME test_abi COMMAND test_abi)

add_executable(test_json
    test_json/test_json.cpp
)
target_link_libraries(test_json PRIVATE rpa_common)
add_test(NAME test_json COMMAND test_json)

add_executable(test_os_utils
    test_os_utils/test_os_utils.cpp
)
target_link_libraries(test_os_utils PRIVATE rpa_common)
add_test(NAME test_os_utils COMMAND test_os_utils)

# 透過 rpa_add_module 建置測試用範例模塊 DLL，並自動產出 .manifest.json
rpa_add_module(sample_test_module
    OUTPUT_NAME "test.sample"
    SOURCES test_manifest_gen/sample_module.cpp
)

add_executable(test_manifest_gen
    test_manifest_gen/test_manifest_gen.cpp
)
add_dependencies(test_manifest_gen sample_test_module)
target_link_libraries(test_manifest_gen PRIVATE rpa_sdk rpa_common)
target_compile_definitions(test_manifest_gen PRIVATE
    RPA_TEST_SAMPLE_DLL_PATH="$<TARGET_FILE:sample_test_module>"
    RPA_TEST_SAMPLE_MANIFEST_PATH="$<TARGET_FILE_DIR:sample_test_module>/$<TARGET_FILE_BASE_NAME:sample_test_module>.manifest.json"
)
add_test(NAME test_manifest_gen COMMAND test_manifest_gen)

add_executable(test_modules
    test_modules/test_modules.cpp
)
add_dependencies(test_modules core_delay core_mouse core_keyboard core_capture)
target_link_libraries(test_modules PRIVATE rpa_sdk rpa_common)
target_compile_definitions(test_modules PRIVATE
    RPA_MODULES_BIN_DIR="${RPA_MODULES_DIR}"
)
add_test(NAME test_modules COMMAND test_modules)

add_executable(test_engine
    test_engine/test_engine.cpp
)
add_dependencies(test_engine WorkflowEngine rpa_runner core_delay core_mouse)
target_link_libraries(test_engine PRIVATE rpa_sdk rpa_common WorkflowEngine)
target_compile_definitions(test_engine PRIVATE
    RPA_MODULES_BIN_DIR="${RPA_MODULES_DIR}"
    RPA_RUNNER_EXE_PATH="$<TARGET_FILE:rpa_runner>"
)
add_test(NAME test_engine COMMAND test_engine)

add_executable(test_module_ui
    test_module_ui/test_module_ui.cpp
)
add_dependencies(test_module_ui core_delay core_mouse core_delay_ui core_mouse_ui)
target_link_libraries(test_module_ui PRIVATE rpa_sdk rpa_common user32)
target_compile_definitions(test_module_ui PRIVATE
    RPA_MODULES_BIN_DIR="${RPA_MODULES_DIR}"
    RPA_MODULES_UI_BIN_DIR="${RPA_MODULES_UI_DIR}"
)
add_test(NAME test_module_ui COMMAND test_module_ui)

add_executable(test_studio
    test_studio/test_studio.cpp
)
add_dependencies(test_studio studio_core core_delay core_mouse core_delay_ui core_mouse_ui)
target_link_libraries(test_studio PRIVATE studio_core)
target_compile_definitions(test_studio PRIVATE
    RPA_MODULES_BIN_DIR="${RPA_MODULES_DIR}"
    RPA_MODULES_UI_BIN_DIR="${RPA_MODULES_UI_DIR}"
)
add_test(NAME test_studio COMMAND test_studio)

add_executable(test_export
    test_export/test_export.cpp
)
add_dependencies(test_export studio_core WorkflowEngine rpa_runner rpa_bundle_stub core_delay)
target_link_libraries(test_export PRIVATE studio_core)
target_compile_definitions(test_export PRIVATE
    RPA_BIN_DIR="${RPA_BIN_DIR}"
    RPA_MODULES_BIN_DIR="${RPA_MODULES_DIR}"
    RPA_MODULES_UI_BIN_DIR="${RPA_MODULES_UI_DIR}"
)
add_test(NAME test_export COMMAND test_export)

add_executable(test_phase6_extensions
    test_phase6_extensions/test_phase6_extensions.cpp
)
add_dependencies(test_phase6_extensions
    studio_core WorkflowEngine
    core_window core_image_match core_clipboard core_capture
    core_window_ui core_keyboard_ui core_capture_ui core_image_match_ui core_clipboard_ui
)
target_link_libraries(test_phase6_extensions PRIVATE studio_core user32)
target_compile_definitions(test_phase6_extensions PRIVATE
    RPA_MODULES_BIN_DIR="${RPA_MODULES_DIR}"
    RPA_MODULES_UI_BIN_DIR="${RPA_MODULES_UI_DIR}"
)
add_test(NAME test_phase6_extensions COMMAND test_phase6_extensions)

add_executable(test_ui_theme
    test_ui_theme/test_ui_theme.cpp
)
target_link_libraries(test_ui_theme PRIVATE rpa_ui_theme)
add_test(NAME test_ui_theme COMMAND test_ui_theme)
