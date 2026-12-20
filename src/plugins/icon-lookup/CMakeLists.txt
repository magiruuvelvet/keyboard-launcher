add_library(kbd_launcher_plugin_icon_lookup MODULE
    icon_lookup.c
)

set_target_properties(kbd_launcher_plugin_icon_lookup PROPERTIES
    PREFIX ""
    OUTPUT_NAME icon-lookup
    C_STANDARD 99
    C_STANDARD_REQUIRED ON
    C_EXTENSIONS OFF
)

target_include_directories(kbd_launcher_plugin_icon_lookup PRIVATE "${PROJECT_SOURCE_DIR}/src")
target_link_libraries(kbd_launcher_plugin_icon_lookup PRIVATE kbd_launcher_first_party)

kbd_launcher_example_snippet(78 example.yaml)
