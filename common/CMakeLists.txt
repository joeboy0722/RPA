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
