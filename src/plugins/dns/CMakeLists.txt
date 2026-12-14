kbd_launcher_platform_sources(dns_wait_sources dns_wait
    POSIX dns_wait_posix.cpp
)

add_library(kbd_launcher_plugin_dns MODULE
    dns.cpp
    dns_text.cpp
    ${dns_wait_sources}
    "${PROJECT_SOURCE_DIR}/src/core/utf8.cpp"
)

set_target_properties(kbd_launcher_plugin_dns PROPERTIES
    PREFIX ""
    OUTPUT_NAME dns
)

target_include_directories(kbd_launcher_plugin_dns PRIVATE "${PROJECT_SOURCE_DIR}/src")
target_link_libraries(kbd_launcher_plugin_dns PRIVATE
    kbd_launcher_first_party
    PkgConfig::CARES
)

if(KBD_LAUNCHER_BUILD_DNS_ICU)
    # the C API suffices, which keeps ICU's C++ classes out of the translation unit
    target_compile_definitions(kbd_launcher_plugin_dns PRIVATE KBD_LAUNCHER_DNS_ICU U_SHOW_CPLUSPLUS_API=0)
    target_link_libraries(kbd_launcher_plugin_dns PRIVATE PkgConfig::DNS_ICU)
endif()

kbd_launcher_example_snippet(30 example.yaml)
