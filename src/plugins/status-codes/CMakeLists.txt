add_library(kbd_launcher_plugin_status_codes MODULE
    status_codes.cpp
)

set_target_properties(kbd_launcher_plugin_status_codes PROPERTIES
    PREFIX ""
    OUTPUT_NAME status-codes
)

target_include_directories(kbd_launcher_plugin_status_codes PRIVATE "${PROJECT_SOURCE_DIR}/src")
target_link_libraries(kbd_launcher_plugin_status_codes PRIVATE kbd_launcher_first_party)

kbd_launcher_example_snippet(75 example.yaml)
