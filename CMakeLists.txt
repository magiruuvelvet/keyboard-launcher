cmake_minimum_required(VERSION 3.31)

# prevent in-tree configuration
file(REAL_PATH "${CMAKE_SOURCE_DIR}" _kbd_launcher_source_dir)
file(REAL_PATH "${CMAKE_BINARY_DIR}" _kbd_launcher_binary_dir)
if(_kbd_launcher_source_dir STREQUAL _kbd_launcher_binary_dir)
    message(FATAL_ERROR "kbd-launcher: configuring in the repository root is not allowed. "
        "Remove the CMakeCache.txt and CMakeFiles/ this attempt left behind, then configure "
        "into a build directory, e.g. 'cmake -B build/<name>' or 'cmake --preset <name>'")
endif()
unset(_kbd_launcher_source_dir)
unset(_kbd_launcher_binary_dir)

project(kbd_launcher LANGUAGES C CXX)

option(KBD_LAUNCHER_BUILD_TESTS "Build the Catch2 test suite" ON)
option(KBD_LAUNCHER_LTO "Link-time optimization for first-party targets and bundled dependencies" OFF)
option(KBD_LAUNCHER_DEPS_DEBUG "Build bundled dependencies as Debug instead of Release or RelWithDebInfo" OFF)
set(KBD_LAUNCHER_SANITIZERS "" CACHE STRING "Sanitizer list: empty, 'address;undefined' or 'thread'")
set(KBD_LAUNCHER_DEPS_DIR "${CMAKE_CURRENT_SOURCE_DIR}/deps" CACHE PATH "Root of the toolchain-specific sub-build install prefixes")

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_CXX_SCAN_FOR_MODULES OFF)

include("${CMAKE_CURRENT_SOURCE_DIR}/cmake/platform.cmake")
include("${CMAKE_CURRENT_SOURCE_DIR}/cmake/feature_pkg.cmake")
include("${CMAKE_CURRENT_SOURCE_DIR}/cmake/example_config.cmake")

set(_kbd_launcher_x11_default OFF)
if(KBD_LAUNCHER_PLATFORM STREQUAL "LINUX" OR KBD_LAUNCHER_PLATFORM_BSD)
    set(_kbd_launcher_x11_default ON)
endif()
option(KBD_LAUNCHER_X11 "Run as an X11 client through Qt's xcb platform, which allows placing and activating the window" ${_kbd_launcher_x11_default})
unset(_kbd_launcher_x11_default)

option(KBD_LAUNCHER_NONDUMPABLE "Keep the process from dumping core and from being traced by other processes of the user" OFF)
# OpenBSD, NetBSD and DragonFly lack a per-process switch. RLIMIT_CORE would pass on to every spawned
# process and leave tracing open
if(KBD_LAUNCHER_NONDUMPABLE AND NOT KBD_LAUNCHER_PLATFORM MATCHES "^(LINUX|FREEBSD)$")
    message(FATAL_ERROR "kbd-launcher: KBD_LAUNCHER_NONDUMPABLE needs Linux or FreeBSD; "
        "configure with -DKBD_LAUNCHER_NONDUMPABLE=OFF")
endif()

# bundled plugin options
set(KBD_LAUNCHER_PLUGIN_UNICODE "AUTO" CACHE STRING "Build the unicode plugin")
set_property(CACHE KBD_LAUNCHER_PLUGIN_UNICODE PROPERTY STRINGS AUTO ON OFF)
set(KBD_LAUNCHER_PLUGIN_CALC "AUTO" CACHE STRING "Build the calc plugin")
set_property(CACHE KBD_LAUNCHER_PLUGIN_CALC PROPERTY STRINGS AUTO ON OFF)
set(KBD_LAUNCHER_PLUGIN_DNS "AUTO" CACHE STRING "Build the dns plugin")
set_property(CACHE KBD_LAUNCHER_PLUGIN_DNS PROPERTY STRINGS AUTO ON OFF)
set(KBD_LAUNCHER_DNS_ICU "AUTO" CACHE STRING "Build the dns plugin with internationalized domain names through ICU")
set_property(CACHE KBD_LAUNCHER_DNS_ICU PROPERTY STRINGS AUTO ON OFF)
set(KBD_LAUNCHER_PLUGIN_PASS "AUTO" CACHE STRING "Build the pass plugin")
set_property(CACHE KBD_LAUNCHER_PLUGIN_PASS PROPERTY STRINGS AUTO ON OFF)
set(KBD_LAUNCHER_PLUGIN_VIRSH "AUTO" CACHE STRING "Build the virsh plugin")
set_property(CACHE KBD_LAUNCHER_PLUGIN_VIRSH PROPERTY STRINGS AUTO ON OFF)
set(KBD_LAUNCHER_PLUGIN_TOTP "AUTO" CACHE STRING "Build the totp plugin")
set_property(CACHE KBD_LAUNCHER_PLUGIN_TOTP PROPERTY STRINGS AUTO ON OFF)
set(KBD_LAUNCHER_MPV_THUMBNAILS "AUTO" CACHE STRING "Build the mpv plugin with thumbnails through libffmpegthumbnailer")
set_property(CACHE KBD_LAUNCHER_MPV_THUMBNAILS PROPERTY STRINGS AUTO ON OFF)
set(KBD_LAUNCHER_MPV_ICU "AUTO" CACHE STRING "Build the mpv plugin with the ICU collate order")
set_property(CACHE KBD_LAUNCHER_MPV_ICU PROPERTY STRINGS AUTO ON OFF)

include("${CMAKE_CURRENT_SOURCE_DIR}/cmake/fingerprint.cmake")
include("${CMAKE_CURRENT_SOURCE_DIR}/cmake/compiler_flags.cmake")
include("${CMAKE_CURRENT_SOURCE_DIR}/cmake/sanitizers.cmake")
include("${CMAKE_CURRENT_SOURCE_DIR}/cmake/lto.cmake")

# before every C++ target, the bundled dependencies included
include("${CMAKE_CURRENT_SOURCE_DIR}/cmake/stdlib.cmake")

add_subdirectory(libs)

# system packages
include("${CMAKE_CURRENT_SOURCE_DIR}/cmake/dep_qt.cmake")
include("${CMAKE_CURRENT_SOURCE_DIR}/cmake/dep_pcre2.cmake")
include("${CMAKE_CURRENT_SOURCE_DIR}/cmake/dep_icu.cmake")
include("${CMAKE_CURRENT_SOURCE_DIR}/cmake/dep_calc.cmake")
include("${CMAKE_CURRENT_SOURCE_DIR}/cmake/dep_mpv.cmake")
include("${CMAKE_CURRENT_SOURCE_DIR}/cmake/dep_dns.cmake")
include("${CMAKE_CURRENT_SOURCE_DIR}/cmake/dep_pass.cmake")
include("${CMAKE_CURRENT_SOURCE_DIR}/cmake/dep_virsh.cmake")
include("${CMAKE_CURRENT_SOURCE_DIR}/cmake/dep_totp.cmake")

# set after the dependencies, which keep their own output layout
set(CMAKE_RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin")
set(CMAKE_LIBRARY_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/lib")

add_subdirectory(src/core)
add_subdirectory(src/plugins/builtin)
add_subdirectory(src/plugins/desktop-entries)
add_subdirectory(src/plugins/freerdp)
add_subdirectory(src/plugins/status-codes)
add_subdirectory(src/plugins/mpv)
add_subdirectory(src/plugins/uuid)

if(KBD_LAUNCHER_BUILD_PLUGIN_UNICODE)
    add_subdirectory(src/plugins/unicode)
endif()

if(KBD_LAUNCHER_BUILD_PLUGIN_CALC)
    add_subdirectory(src/plugins/calc)
endif()

if(KBD_LAUNCHER_BUILD_PLUGIN_DNS)
    add_subdirectory(src/plugins/dns)
endif()

if(KBD_LAUNCHER_BUILD_PLUGIN_PASS)
    add_subdirectory(src/plugins/pass)
endif()

if(KBD_LAUNCHER_BUILD_PLUGIN_VIRSH)
    add_subdirectory(src/plugins/virsh)
endif()

if(KBD_LAUNCHER_BUILD_PLUGIN_TOTP)
    add_subdirectory(src/plugins/totp)
    add_subdirectory(src/tools/totp)
endif()

kbd_launcher_generate_example_config(kbd_launcher_core "${CMAKE_CURRENT_SOURCE_DIR}/src/core/example_config.yaml")

add_subdirectory(src/ui)

if(KBD_LAUNCHER_BUILD_TESTS)
    add_subdirectory(test)
endif()

message(STATUS "kbd-launcher: platform ${KBD_LAUNCHER_PLATFORM_ID}, toolchain ${KBD_LAUNCHER_TOOLCHAIN_FINGERPRINT}")

# must stay last, after every platform-bound source list
kbd_launcher_platform_check()
