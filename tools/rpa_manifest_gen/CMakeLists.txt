add_executable(rpa_manifest_gen
    main.cpp
)

target_link_libraries(rpa_manifest_gen PRIVATE
    rpa_sdk
    rpa_common
)
