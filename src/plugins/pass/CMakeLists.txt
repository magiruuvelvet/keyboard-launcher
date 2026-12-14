add_library(kbd_launcher_plugin_pass MODULE
    pass.cpp
    pass_entry.cpp
    "${PROJECT_SOURCE_DIR}/src/core/utf8.cpp"
)

set_target_properties(kbd_launcher_plugin_pass PROPERTIES
    PREFIX ""
    OUTPUT_NAME pass
)

target_include_directories(kbd_launcher_plugin_pass PRIVATE "${PROJECT_SOURCE_DIR}/src")

# libsecret's unstable API guard covers secret-paths.h, which opens a collection by object path
target_compile_definitions(kbd_launcher_plugin_pass PRIVATE SECRET_API_SUBJECT_TO_CHANGE)
target_link_libraries(kbd_launcher_plugin_pass PRIVATE
    kbd_launcher_first_party
    PkgConfig::SECRET
)

# the GObject type system can't unregister types. unloading the plugin unloads libsecret with it,
# leaving its types registered against unmapped code, and loading it again on reload fails to
# register them anew. nodelete keeps the plugin, and through it libsecret, loaded for good
if(KBD_LAUNCHER_PLATFORM STREQUAL "LINUX" OR KBD_LAUNCHER_PLATFORM_BSD)
    target_link_options(kbd_launcher_plugin_pass PRIVATE "LINKER:-z,nodelete")
else()
    message(FATAL_ERROR "kbd-launcher: the pass plugin has no way to stay loaded across reloads on ${KBD_LAUNCHER_PLATFORM_ID}")
endif()

kbd_launcher_example_snippet(50 example.yaml)
