add_library(kbd_launcher_plugin_http_status MODULE
    http_status.cpp
)

set_target_properties(kbd_launcher_plugin_http_status PROPERTIES
    PREFIX ""
    OUTPUT_NAME http-status
)

target_include_directories(kbd_launcher_plugin_http_status PRIVATE "${PROJECT_SOURCE_DIR}/src")
target_link_libraries(kbd_launcher_plugin_http_status PRIVATE kbd_launcher_first_party)

kbd_launcher_example_snippet(75 example.yaml)
