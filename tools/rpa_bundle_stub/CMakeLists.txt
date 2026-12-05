add_executable(rpa_bundle_stub
    main.cpp
)

target_link_libraries(rpa_bundle_stub PRIVATE
    rpa_common
)
