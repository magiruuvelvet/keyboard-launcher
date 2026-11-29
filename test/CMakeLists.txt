add_executable(kbd_launcher_tests
    sanitizer_options.cpp

    core/config_test.cpp
    core/env_test.cpp
    core/log_test.cpp
    core/paths_test.cpp
    core/plugin_abi_c.c
    core/plugin_abi_test.cpp
    core/trigger_test.cpp
    core/utf8_test.cpp
)

# test/ holds the shared test_ helpers
target_include_directories(kbd_launcher_tests PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
set_target_properties(kbd_launcher_tests PROPERTIES
    OUTPUT_NAME kbd-launcher-tests
    C_STANDARD 11
    C_STANDARD_REQUIRED ON
    C_EXTENSIONS OFF
)
target_link_libraries(kbd_launcher_tests PRIVATE
    kbd_launcher_first_party
    kbd_launcher_core
    Catch2::Catch2WithMain
)
