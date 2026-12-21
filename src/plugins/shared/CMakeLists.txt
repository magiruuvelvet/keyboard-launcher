kbd_launcher_platform_sources(plugin_file_sources plugin_file
    LINUX plugin_file_posix.cpp
    BSD plugin_file_posix.cpp
)

add_library(kbd_launcher_plugin_file STATIC
    ${plugin_file_sources}
)

set_target_properties(kbd_launcher_plugin_file PROPERTIES POSITION_INDEPENDENT_CODE ON)
target_include_directories(kbd_launcher_plugin_file PUBLIC "${PROJECT_SOURCE_DIR}/src")
target_link_libraries(kbd_launcher_plugin_file PRIVATE kbd_launcher_first_party)
