kbd_launcher_require_submodule(minizip-ng)

set(MZ_COMPAT OFF)
set(MZ_ZLIB ON)
set(MZ_ZLIB_FLAVOR auto)
set(MZ_FETCH_LIBS OFF)
set(MZ_FORCE_FETCH_LIBS OFF)

# don't need anything besides "deflate"
set(MZ_ZSTD OFF)
set(MZ_PPMD OFF)
set(MZ_LZMA OFF)
set(MZ_BZIP2 OFF)

# don't need cryptography support
set(MZ_PKCRYPT OFF)
set(MZ_WZAES OFF)
set(MZ_OPENSSL OFF)
set(MZ_LIBBSD OFF)

set(MZ_BUILD_TESTS OFF)
set(MZ_BUILD_UNIT_TESTS OFF)
set(MZ_BUILD_FUZZ_TESTS OFF)
set(MZ_CODE_COVERAGE OFF)
set(MZ_SANITIZER OFF)

add_subdirectory("${KBD_LAUNCHER_LIBS_DIR}/minizip-ng" "${CMAKE_BINARY_DIR}/libs/minizip-ng" EXCLUDE_FROM_ALL SYSTEM)

set_target_properties(minizip-ng PROPERTIES POSITION_INDEPENDENT_CODE ON)

# force the dynamic zlib-ng library (issue in minizip-ng CMake files)
foreach(property IN ITEMS LINK_LIBRARIES INTERFACE_LINK_LIBRARIES)
    get_target_property(libraries minizip-ng ${property})
    string(REPLACE "zlib-ng::zlibstatic" "zlib-ng::zlib" libraries "${libraries}")
    set_property(TARGET minizip-ng PROPERTY ${property} "${libraries}")
endforeach()
unset(libraries)
