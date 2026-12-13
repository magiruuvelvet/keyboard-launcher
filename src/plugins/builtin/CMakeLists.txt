# host-internal sources, linked into the host rather than loaded as a plugin library
add_library(kbd_launcher_builtin STATIC
    builtin.cpp
)
target_include_directories(kbd_launcher_builtin PUBLIC "${PROJECT_SOURCE_DIR}/src")
target_link_libraries(kbd_launcher_builtin PRIVATE
    kbd_launcher_first_party
    kbd_launcher_core
)

kbd_launcher_example_snippet(1000 example.yaml)
