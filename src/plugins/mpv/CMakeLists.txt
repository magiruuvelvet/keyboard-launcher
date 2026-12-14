add_library(kbd_launcher_plugin_mpv MODULE
    mpv.cpp
    mpv_ipc.cpp
    mpv_library.cpp
)

set_target_properties(kbd_launcher_plugin_mpv PROPERTIES
    PREFIX ""
    OUTPUT_NAME mpv
)

target_include_directories(kbd_launcher_plugin_mpv PRIVATE "${PROJECT_SOURCE_DIR}/src")

find_package(Threads REQUIRED)
target_link_libraries(kbd_launcher_plugin_mpv PRIVATE
    kbd_launcher_first_party
    Threads::Threads
)

if(KBD_LAUNCHER_BUILD_MPV_THUMBNAILS)
    target_sources(kbd_launcher_plugin_mpv PRIVATE mpv_thumbs.cpp)
    target_compile_definitions(kbd_launcher_plugin_mpv PRIVATE KBD_LAUNCHER_MPV_THUMBNAILS)
    target_link_libraries(kbd_launcher_plugin_mpv PRIVATE PkgConfig::MPV_THUMBNAILS)
endif()

if(KBD_LAUNCHER_BUILD_MPV_ICU)
    target_sources(kbd_launcher_plugin_mpv PRIVATE mpv_collate.cpp)
    # the C API suffices, which keeps ICU's C++ classes out of the translation unit
    target_compile_definitions(kbd_launcher_plugin_mpv PRIVATE KBD_LAUNCHER_MPV_ICU U_SHOW_CPLUSPLUS_API=0)
    target_link_libraries(kbd_launcher_plugin_mpv PRIVATE PkgConfig::MPV_ICU)
endif()

kbd_launcher_example_snippet(10 example.yaml)
