add_executable(kbd_launcher_tests
    sanitizer_options.cpp

    core/probe_test.cpp
)
set_target_properties(kbd_launcher_tests PROPERTIES OUTPUT_NAME kbd-launcher-tests)
target_link_libraries(kbd_launcher_tests PRIVATE
    kbd_launcher_first_party
    kbd_launcher_core
    Catch2::Catch2WithMain
)
