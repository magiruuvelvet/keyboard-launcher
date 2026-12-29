add_library(kbd_launcher_plugin_cedict MODULE
    cedict.cpp
)

set_target_properties(kbd_launcher_plugin_cedict PROPERTIES
    PREFIX ""
    OUTPUT_NAME cedict
)

find_package(Threads REQUIRED)

target_include_directories(kbd_launcher_plugin_cedict PRIVATE "${PROJECT_SOURCE_DIR}/src")
target_link_libraries(kbd_launcher_plugin_cedict PRIVATE
    kbd_launcher_first_party
    kbd_launcher_plugin_file
    kbd_launcher_zlib
    MINIZIP::minizip-ng
    Threads::Threads
)
