add_library(kbd_launcher_plugin_foo MODULE
    probe.cpp
)
set_target_properties(kbd_launcher_plugin_foo PROPERTIES
    PREFIX ""
    OUTPUT_NAME foo
)
target_include_directories(kbd_launcher_plugin_foo PRIVATE "${PROJECT_SOURCE_DIR}/src")
target_link_libraries(kbd_launcher_plugin_foo PRIVATE
    kbd_launcher_first_party
)
