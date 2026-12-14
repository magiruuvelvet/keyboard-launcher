add_library(kbd_launcher_plugin_desktop_entries MODULE
    desktop_entries.cpp
    desktop_exec.cpp
    desktop_file.cpp
    "${PROJECT_SOURCE_DIR}/src/core/utf8.cpp"
)

set_target_properties(kbd_launcher_plugin_desktop_entries PROPERTIES
    PREFIX ""
    OUTPUT_NAME desktop-entries
)

target_include_directories(kbd_launcher_plugin_desktop_entries PRIVATE "${PROJECT_SOURCE_DIR}/src")
target_link_libraries(kbd_launcher_plugin_desktop_entries PRIVATE kbd_launcher_first_party)

kbd_launcher_example_snippet(80 example.yaml)
