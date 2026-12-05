# RpaHelpers.cmake — 模塊建置與分層隔離輔助函式
#
# 說明：
# 1. 本檔透過限制 target_link_libraries 與 target_include_directories，
#    在 CMake 建置層面防止功能模塊與 UI 模塊誤連結 Studio / Engine 等上層目標。
# 2. 編譯完成後自動透過 rpa_manifest_gen 產出 Sidecar Manifest (.manifest.json)。

function(rpa_add_module TARGET_NAME)
    cmake_parse_arguments(ARG
        "USE_COMMON"
        "OUTPUT_NAME"
        "SOURCES;SYS_LIBS"
        ${ARGN}
    )

    if(NOT ARG_SOURCES)
        message(FATAL_ERROR "rpa_add_module(${TARGET_NAME}): 必須提供 SOURCES")
    endif()

    add_library(${TARGET_NAME} SHARED ${ARG_SOURCES})

    if(ARG_OUTPUT_NAME)
        set_target_properties(${TARGET_NAME} PROPERTIES OUTPUT_NAME "${ARG_OUTPUT_NAME}")
    endif()

    set_target_properties(${TARGET_NAME} PROPERTIES
        RUNTIME_OUTPUT_DIRECTORY "${RPA_MODULES_DIR}"
        LIBRARY_OUTPUT_DIRECTORY "${RPA_MODULES_DIR}"
        PREFIX ""
    )

    # 僅允許依賴純 C ABI 契約層 (rpa_sdk)、可選內部基礎庫 (rpa_common) 及指定系統函式庫
    target_link_libraries(${TARGET_NAME} PRIVATE rpa_sdk)
    if(ARG_USE_COMMON)
        target_link_libraries(${TARGET_NAME} PRIVATE rpa_common)
    endif()
    if(ARG_SYS_LIBS)
        target_link_libraries(${TARGET_NAME} PRIVATE ${ARG_SYS_LIBS})
    endif()

    target_compile_definitions(${TARGET_NAME} PRIVATE RPA_BUILDING_DLL)

    # 編譯完成後自動產出 .manifest.json
    add_dependencies(${TARGET_NAME} rpa_manifest_gen)
    add_custom_command(TARGET ${TARGET_NAME} POST_BUILD
        COMMAND $<TARGET_FILE:rpa_manifest_gen>
                "$<TARGET_FILE:${TARGET_NAME}>"
                "$<TARGET_FILE_DIR:${TARGET_NAME}>/$<TARGET_FILE_BASE_NAME:${TARGET_NAME}>.manifest.json"
        COMMENT "產生功能模塊 Manifest: $<TARGET_FILE_BASE_NAME:${TARGET_NAME}>.manifest.json"
        VERBATIM
    )
endfunction()

function(rpa_add_module_ui TARGET_NAME)
    cmake_parse_arguments(ARG
        "USE_COMMON"
        "OUTPUT_NAME"
        "SOURCES;SYS_LIBS"
        ${ARGN}
    )

    if(NOT ARG_SOURCES)
        message(FATAL_ERROR "rpa_add_module_ui(${TARGET_NAME}): 必須提供 SOURCES")
    endif()

    add_library(${TARGET_NAME} SHARED ${ARG_SOURCES})

    if(ARG_OUTPUT_NAME)
        set_target_properties(${TARGET_NAME} PROPERTIES OUTPUT_NAME "${ARG_OUTPUT_NAME}")
    endif()

    set_target_properties(${TARGET_NAME} PROPERTIES
        RUNTIME_OUTPUT_DIRECTORY "${RPA_MODULES_UI_DIR}"
        LIBRARY_OUTPUT_DIRECTORY "${RPA_MODULES_UI_DIR}"
        PREFIX ""
    )

    target_link_libraries(${TARGET_NAME} PRIVATE rpa_sdk)
    if(ARG_USE_COMMON)
        target_link_libraries(${TARGET_NAME} PRIVATE rpa_common)
    endif()
    if(ARG_SYS_LIBS)
        target_link_libraries(${TARGET_NAME} PRIVATE ${ARG_SYS_LIBS})
    endif()

    target_compile_definitions(${TARGET_NAME} PRIVATE RPA_BUILDING_DLL)

    # 編譯完成後自動產出 UI .manifest.json
    add_dependencies(${TARGET_NAME} rpa_manifest_gen)
    add_custom_command(TARGET ${TARGET_NAME} POST_BUILD
        COMMAND $<TARGET_FILE:rpa_manifest_gen>
                --ui
                "$<TARGET_FILE:${TARGET_NAME}>"
                "$<TARGET_FILE_DIR:${TARGET_NAME}>/$<TARGET_FILE_BASE_NAME:${TARGET_NAME}>.manifest.json"
        COMMENT "產生模塊 UI Manifest: $<TARGET_FILE_BASE_NAME:${TARGET_NAME}>.manifest.json"
        VERBATIM
    )
endfunction()
