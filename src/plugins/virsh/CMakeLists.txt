add_library(kbd_launcher_plugin_virsh MODULE
    virsh.cpp
)

set_target_properties(kbd_launcher_plugin_virsh PROPERTIES
    PREFIX ""
    OUTPUT_NAME virsh
)

target_include_directories(kbd_launcher_plugin_virsh PRIVATE "${PROJECT_SOURCE_DIR}/src")
target_link_libraries(kbd_launcher_plugin_virsh PRIVATE
    kbd_launcher_first_party
    PkgConfig::VIRT
)

kbd_launcher_example_snippet(40 example.yaml)
