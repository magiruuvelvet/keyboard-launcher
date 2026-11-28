include(CheckIPOSupported)

function(kbd_launcher_setup_lto)
    if(NOT KBD_LAUNCHER_LTO)
        return()
    endif()

    check_ipo_supported(RESULT supported OUTPUT output LANGUAGES C CXX)
    if(NOT supported)
        string(STRIP "${output}" output)
        message(FATAL_ERROR "kbd-launcher: KBD_LAUNCHER_LTO is ON, but the toolchain can't build with link-time optimization: ${output}")
    endif()

    set(CMAKE_INTERPROCEDURAL_OPTIMIZATION ON PARENT_SCOPE)
    message(STATUS "kbd-launcher: link-time optimization on")
endfunction()

kbd_launcher_setup_lto()
