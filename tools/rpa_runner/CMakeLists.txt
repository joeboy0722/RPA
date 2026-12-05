add_executable(rpa_runner
    main.cpp
)

target_link_libraries(rpa_runner PRIVATE
    rpa_sdk
    WorkflowEngine
)
