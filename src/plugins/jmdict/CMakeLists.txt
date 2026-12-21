kbd_launcher_platform_sources(jmdict_source_sources jmdict_source
    LINUX jmdict_source_posix.cpp
    BSD jmdict_source_posix.cpp
)

add_library(kbd_launcher_plugin_jmdict MODULE
    jmdict.cpp
    jmdict_build.cpp
    jmdict_deinflect.cpp
    jmdict_format.cpp
    jmdict_index.cpp
    jmdict_lang.cpp
    jmdict_query.cpp
    jmdict_search.cpp
    jmdict_text.cpp
    jmdict_xml_kanji.cpp
    jmdict_xml_words.cpp
    ${jmdict_source_sources}
    "${PROJECT_SOURCE_DIR}/src/core/fold.cpp"
    "${PROJECT_SOURCE_DIR}/src/core/utf8.cpp"
)

set_target_properties(kbd_launcher_plugin_jmdict PROPERTIES
    PREFIX ""
    OUTPUT_NAME jmdict
)

find_package(Threads REQUIRED)

target_include_directories(kbd_launcher_plugin_jmdict PRIVATE "${PROJECT_SOURCE_DIR}/src")
target_compile_definitions(kbd_launcher_plugin_jmdict PRIVATE U_SHOW_CPLUSPLUS_API=0)
target_link_libraries(kbd_launcher_plugin_jmdict PRIVATE
    kbd_launcher_first_party
    kbd_launcher_plugin_file
    kbd_launcher_jmdict_zlib
    PkgConfig::EXPAT
    PkgConfig::ICU
    Threads::Threads
)

kbd_launcher_example_snippet(60 example.yaml)
