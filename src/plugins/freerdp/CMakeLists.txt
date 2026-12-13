add_library(kbd_launcher_plugin_freerdp MODULE
    freerdp.cpp
)

set_target_properties(kbd_launcher_plugin_freerdp PROPERTIES
    PREFIX ""
    OUTPUT_NAME freerdp
)

target_include_directories(kbd_launcher_plugin_freerdp PRIVATE "${PROJECT_SOURCE_DIR}/src")
target_link_libraries(kbd_launcher_plugin_freerdp PRIVATE kbd_launcher_first_party)

kbd_launcher_example_snippet(20 example.yaml)
