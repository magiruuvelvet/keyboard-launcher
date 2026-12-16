kbd_launcher_platform_sources(totp_tool_sources totp_tool
    LINUX main.cpp totp_icons.cpp
    BSD main.cpp totp_icons.cpp
)

# links the static totp units, never the plugin module
add_executable(kbd_launcher_totp_tool
    ${totp_tool_sources}
    "${PROJECT_SOURCE_DIR}/libs/wcwidth/wcwidth.c"
)
target_include_directories(kbd_launcher_totp_tool PRIVATE "${PROJECT_SOURCE_DIR}/libs")
set_target_properties(kbd_launcher_totp_tool PROPERTIES OUTPUT_NAME kbd-launcher-totp)

target_link_libraries(kbd_launcher_totp_tool PRIVATE
    kbd_launcher_first_party
    kbd_launcher_totp_core
    kbd_launcher_core
)
