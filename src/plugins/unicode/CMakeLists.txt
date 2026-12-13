add_library(kbd_launcher_plugin_unicode MODULE
    unicode.cpp
)

set_target_properties(kbd_launcher_plugin_unicode PROPERTIES
    PREFIX ""
    OUTPUT_NAME unicode
)

target_include_directories(kbd_launcher_plugin_unicode PRIVATE "${PROJECT_SOURCE_DIR}/src")

# the C API suffices, which keeps ICU's C++ classes out of the translation unit
target_compile_definitions(kbd_launcher_plugin_unicode PRIVATE U_SHOW_CPLUSPLUS_API=0)
target_link_libraries(kbd_launcher_plugin_unicode PRIVATE
    kbd_launcher_first_party
    PkgConfig::ICU
)

kbd_launcher_example_snippet(70 example.yaml)
