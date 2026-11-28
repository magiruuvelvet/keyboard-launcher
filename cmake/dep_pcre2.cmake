find_package(PkgConfig REQUIRED)
pkg_check_modules(PCRE2 REQUIRED IMPORTED_TARGET libpcre2-8)

# pcre2.h refuses to compile without a code unit width
add_library(kbd_launcher_pcre2 INTERFACE)
target_link_libraries(kbd_launcher_pcre2 INTERFACE PkgConfig::PCRE2)
target_compile_definitions(kbd_launcher_pcre2 INTERFACE PCRE2_CODE_UNIT_WIDTH=8)

message(STATUS "kbd-launcher: PCRE2 ${PCRE2_VERSION}")
