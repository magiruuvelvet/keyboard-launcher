include(CheckCXXSourceCompiles)
include(CMakePushCheckState)

function(kbd_launcher_setup_sanitizers)
    set(requested ${KBD_LAUNCHER_SANITIZERS})
    list(REMOVE_ITEM requested "")
    list(REMOVE_DUPLICATES requested)
    list(SORT requested)

    # exported for sub-build stamps; empty means no sanitizers
    set(KBD_LAUNCHER_SANITIZER_FLAGS "" PARENT_SCOPE)
    if(NOT requested)
        return()
    endif()

    if(MSVC)
        message(FATAL_ERROR "kbd-launcher: KBD_LAUNCHER_SANITIZERS isn't supported with MSVC yet")
    endif()

    foreach(name IN LISTS requested)
        if(NOT name MATCHES "^(address|undefined|thread)$")
            message(FATAL_ERROR "kbd-launcher: unknown sanitizer '${name}' in KBD_LAUNCHER_SANITIZERS; known are address, undefined and thread")
        endif()
    endforeach()

    if("address" IN_LIST requested AND "thread" IN_LIST requested)
        message(FATAL_ERROR "kbd-launcher: KBD_LAUNCHER_SANITIZERS can't combine address and thread; use 'address;undefined' or 'thread'")
    endif()

    list(JOIN requested "," joined)
    set(flags
        -fsanitize=${joined}
        -fno-omit-frame-pointer
        -fno-sanitize-recover=all
    )
    if("undefined" IN_LIST requested)
        # vptr needs RTTI
        list(APPEND flags -fno-sanitize=vptr)
    endif()

    # keyed by the set, which reprobes when the list changes; the fingerprint guard covers compiler changes
    string(REPLACE "," "_" probe_suffix "${joined}")
    set(probe_var "KBD_LAUNCHER_SANITIZER_PROBE_${probe_suffix}")

    cmake_push_check_state(RESET)
    list(JOIN flags " " CMAKE_REQUIRED_FLAGS)
    set(CMAKE_REQUIRED_LINK_OPTIONS ${flags})

    check_cxx_source_compiles([[
        #include <cstdlib>
        int main() {
            void *p = std::malloc(16);
            std::free(p);
            return 0;
        }
    ]] ${probe_var})

    cmake_pop_check_state()

    if(NOT ${probe_var})
        list(JOIN flags " " flags_text)
        message(FATAL_ERROR
            "kbd-launcher: the toolchain can't link a program with '${flags_text}'. "
            "Its compiler-rt build probably lacks these sanitizer runtimes; "
            "details are in CMakeFiles/CMakeConfigureLog.yaml."
        )
    endif()

    add_compile_options(${flags})
    add_link_options(${flags})
    message(STATUS "kbd-launcher: sanitizers ${joined}")
    set(KBD_LAUNCHER_SANITIZER_FLAGS ${flags} PARENT_SCOPE)
endfunction()

kbd_launcher_setup_sanitizers()
