add_library(kbd_launcher_plugin_kiten MODULE
    kiten.cpp
    kiten_dict.cpp
    kiten_format.cpp
)

set_target_properties(kbd_launcher_plugin_kiten PROPERTIES
    PREFIX ""
    OUTPUT_NAME kiten
)

target_include_directories(kbd_launcher_plugin_kiten PRIVATE "${PROJECT_SOURCE_DIR}/src")
target_link_libraries(kbd_launcher_plugin_kiten PRIVATE
    kbd_launcher_first_party
    kbd_launcher_kiten
)

# libkiten pulls in KDE Frameworks and Qt Widgets, which register translators, metatypes and global
# statics with the running application at load time. unloading would leave those pointing into
# unmapped code. nodelete keeps the plugin, and through it libkiten, loaded for good
if(KBD_LAUNCHER_PLATFORM STREQUAL "LINUX" OR KBD_LAUNCHER_PLATFORM_BSD)
    target_link_options(kbd_launcher_plugin_kiten PRIVATE "LINKER:-z,nodelete")
else()
    message(FATAL_ERROR "kbd-launcher: the kiten plugin has no way to stay loaded across reloads on ${KBD_LAUNCHER_PLATFORM_ID}")
endif()

kbd_launcher_example_snippet(60 example.yaml)
