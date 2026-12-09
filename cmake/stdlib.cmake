# NOTE: this file is for the sandbox preset and kinda hardcoded to my development container
# you won't need this CMake option unless your compiler's default C++ standard library and Qt build disagree
# found after an embarrassing long time that the C++ standard library mixture within the same process crashes QtQuick
# a simple "hello world" style QtQuick application worked though, which I think is bizarre in this situation

# TODO: create a development container that builds Qt against LLVM libc++ and remove this hack

include(CheckCXXSourceCompiles)
include(CMakePushCheckState)

option(KBD_LAUNCHER_STDLIB_FROM_QT "Build C++ targets against the standard library the Qt shared libraries link" OFF)

# Qt passes standard library types through its API, such as std::function in QML type registration
# and std::map inside QMap. a mismatch builds and links (for some reason), then crashes at run time.
# the crashing is expected, but not the fact that linking works :/
function(kbd_launcher_select_stdlib_from_qt)
    find_package(Qt6 6.9 REQUIRED COMPONENTS Core)
    get_target_property(qt_core Qt6::Core LOCATION)
    if(NOT qt_core OR NOT EXISTS "${qt_core}")
        message(FATAL_ERROR "kbd-launcher: KBD_LAUNCHER_STDLIB_FROM_QT can't locate the Qt6::Core library")
    endif()

    # the dynamic section's NEEDED names sit in the string table as plain sonames
    file(STRINGS "${qt_core}" needed REGEX "^lib(std)?c\\+\\+\\.so\\.[0-9]+$")
    set(stdlib "")
    if(needed MATCHES "libstdc\\+\\+")
        set(stdlib libstdc++)
    endif()
    if(needed MATCHES "(^|;)libc\\+\\+")
        if(stdlib)
            message(FATAL_ERROR "kbd-launcher: '${qt_core}' depends on both libstdc++ and libc++ ?")
        endif()
        set(stdlib libc++)
    endif()
    if(NOT stdlib)
        message(FATAL_ERROR "kbd-launcher: KBD_LAUNCHER_STDLIB_FROM_QT finds no C++ standard library in '${qt_core}'")
    endif()

    if(NOT CMAKE_CXX_COMPILER_ID MATCHES "Clang" OR NOT CMAKE_CXX_COMPILER_FRONTEND_VARIANT STREQUAL "GNU")
        if(stdlib STREQUAL "libstdc++")
            return()
        endif()
        message(FATAL_ERROR "kbd-launcher: Qt links ${stdlib}, which only a clang with the GNU frontend selects")
    endif()

    string(REPLACE "+" "x" probe_suffix "${stdlib}")
    set(flags -stdlib=${stdlib})
    kbd_launcher_probe_stdlib("${flags}" "${stdlib}" KBD_LAUNCHER_STDLIB_PROBE_${probe_suffix})
    set(works ${KBD_LAUNCHER_STDLIB_PROBE_${probe_suffix}})

    if(NOT works AND stdlib STREQUAL "libstdc++")
        kbd_launcher_find_libstdcxx_headers(header_dirs)
        if(header_dirs)
            # these replace what -stdlib selects for compiling, which then goes unused
            set(flags "")
            foreach(dir IN LISTS header_dirs)
                list(APPEND flags "-stdlib++-isystem${dir}")
            endforeach()
            kbd_launcher_probe_stdlib("${flags}" "${stdlib}" KBD_LAUNCHER_STDLIB_PROBE_${probe_suffix}_found_headers)
            set(works ${KBD_LAUNCHER_STDLIB_PROBE_${probe_suffix}_found_headers})
        endif()
    endif()

    if(NOT works)
        message(FATAL_ERROR "kbd-launcher: Qt links ${stdlib}, but clang can't build against it. "
            "Its development headers are probably missing; details are in CMakeFiles/CMakeConfigureLog.yaml.")
    endif()

    foreach(flag IN LISTS flags)
        add_compile_options($<$<COMPILE_LANGUAGE:CXX>:${flag}>)
    endforeach()
    add_link_options($<$<LINK_LANGUAGE:CXX>:-stdlib=${stdlib}>)
    list(JOIN flags " " flags_text)
    message(STATUS "kbd-launcher: C++ standard library ${stdlib}, matching Qt (${flags_text})")
endfunction()

function(kbd_launcher_probe_stdlib flags stdlib probe_var)
    cmake_push_check_state(RESET)
    list(JOIN flags " " CMAKE_REQUIRED_FLAGS)
    set(CMAKE_REQUIRED_LINK_OPTIONS "-stdlib=${stdlib}")
    set(CMAKE_REQUIRED_QUIET ON)
    check_cxx_source_compiles([[
        #include <string>
        int main() {
            std::string s{"probe"};
            return static_cast<int>(s.size()) - 5;
        }
    ]] ${probe_var})
    cmake_pop_check_state()
endfunction()

# clang locates libstdc++ headers only through a GCC installation, which a system with just the
# libstdc++ headers lacks. detect the newest versioned header directory and its platform target directory.
function(kbd_launcher_find_libstdcxx_headers out_var)
    set(${out_var} "" PARENT_SCOPE)
    execute_process(
        COMMAND "${CMAKE_CXX_COMPILER}" -print-target-triple
        OUTPUT_VARIABLE triple
        OUTPUT_STRIP_TRAILING_WHITESPACE
        RESULT_VARIABLE result
    )
    if(NOT result EQUAL 0 OR NOT triple)
        return()
    endif()

    file(GLOB candidates LIST_DIRECTORIES true "${CMAKE_SYSROOT}/usr/include/c++/[0-9]*")
    list(SORT candidates COMPARE NATURAL ORDER DESCENDING)
    foreach(dir IN LISTS candidates)
        if(EXISTS "${dir}/string" AND EXISTS "${dir}/${triple}/bits/c++config.h")
            set(${out_var} "${dir}" "${dir}/${triple}" PARENT_SCOPE)
            return()
        endif()
    endforeach()
endfunction()

if(KBD_LAUNCHER_STDLIB_FROM_QT)
    kbd_launcher_select_stdlib_from_qt()
endif()
