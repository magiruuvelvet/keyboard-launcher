# toolchain fingerprint ${os}-${arch}-${libc}-${compiler}${major}

include(CheckSymbolExists)

# normalized target architecture
string(TOLOWER "${CMAKE_SYSTEM_PROCESSOR}" KBD_LAUNCHER_ARCH)
if(KBD_LAUNCHER_ARCH MATCHES "^(amd64|x64)$")
    set(KBD_LAUNCHER_ARCH x86_64)
elseif(KBD_LAUNCHER_ARCH STREQUAL "arm64")
    set(KBD_LAUNCHER_ARCH aarch64)
endif()

function(kbd_launcher_compute_toolchain_fingerprint out_var)
    if(KBD_LAUNCHER_PLATFORM STREQUAL "LINUX")
        unset(KBD_LAUNCHER_HAVE_GLIBC CACHE)
        set(CMAKE_REQUIRED_QUIET ON)
        check_symbol_exists(__GLIBC__ "features.h" KBD_LAUNCHER_HAVE_GLIBC)
        if(KBD_LAUNCHER_HAVE_GLIBC)
            set(libc glibc)
        else()
            set(libc musl)
        endif()
    elseif(KBD_LAUNCHER_PLATFORM STREQUAL "WINDOWS")
        set(libc msvcrt)
    else()
        set(libc ${KBD_LAUNCHER_PLATFORM_ID})
    endif()

    # CMake skips compiler identification for an existing build directory, which would
    # leave CMAKE_CXX_COMPILER_VERSION stale after an in-place compiler upgrade
    set(version "${CMAKE_CXX_COMPILER_VERSION}")
    if(CMAKE_CXX_COMPILER_FRONTEND_VARIANT STREQUAL "GNU")
        execute_process(
            COMMAND "${CMAKE_CXX_COMPILER}" -dumpversion
            OUTPUT_VARIABLE dumped_version
            OUTPUT_STRIP_TRAILING_WHITESPACE
            RESULT_VARIABLE result
        )
        if(result EQUAL 0 AND dumped_version)
            set(version "${dumped_version}")
        endif()
    endif()
    string(REGEX MATCH "^[0-9]+" major "${version}")
    string(TOLOWER "${CMAKE_CXX_COMPILER_ID}" compiler)

    set(${out_var} "${KBD_LAUNCHER_PLATFORM_ID}-${KBD_LAUNCHER_ARCH}-${libc}-${compiler}${major}" PARENT_SCOPE)
endfunction()

kbd_launcher_compute_toolchain_fingerprint(_kbd_launcher_fingerprint)

if(DEFINED CACHE{KBD_LAUNCHER_TOOLCHAIN_FINGERPRINT} AND NOT KBD_LAUNCHER_TOOLCHAIN_FINGERPRINT STREQUAL _kbd_launcher_fingerprint)
    message(FATAL_ERROR
        "kbd-launcher: build directory '${CMAKE_BINARY_DIR}' belongs to toolchain '${KBD_LAUNCHER_TOOLCHAIN_FINGERPRINT}', "
        "but the current toolchain is '${_kbd_launcher_fingerprint}'. Use another binary directory."
    )
endif()

set(KBD_LAUNCHER_TOOLCHAIN_FINGERPRINT "${_kbd_launcher_fingerprint}" CACHE INTERNAL "Toolchain this build directory belongs to")
set(KBD_LAUNCHER_DEPS_PREFIX "${KBD_LAUNCHER_DEPS_DIR}/build-${KBD_LAUNCHER_TOOLCHAIN_FINGERPRINT}")
unset(_kbd_launcher_fingerprint)
