add_library(kbd_launcher_plugin_calc MODULE
    calc.cpp
    calc_parse.cpp
    calc_units.cpp
    calc_value.cpp
)

set_target_properties(kbd_launcher_plugin_calc PROPERTIES
    PREFIX ""
    OUTPUT_NAME calc
)

target_include_directories(kbd_launcher_plugin_calc PRIVATE "${PROJECT_SOURCE_DIR}/src")
target_link_libraries(kbd_launcher_plugin_calc PRIVATE
    kbd_launcher_first_party
    PkgConfig::CALC
)

kbd_launcher_example_snippet(5 example.yaml)
