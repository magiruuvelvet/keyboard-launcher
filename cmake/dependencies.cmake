set(KBD_LAUNCHER_LIBS_DIR "${PROJECT_SOURCE_DIR}/libs")

function(kbd_launcher_require_submodule name)
    if(NOT EXISTS "${KBD_LAUNCHER_LIBS_DIR}/${name}/.git")
        message(FATAL_ERROR "kbd-launcher: submodule libs/${name} is missing; run `git submodule update --init libs/${name}`")
    endif()
endfunction()

# single-header libraries
function(kbd_launcher_generate_impl_source out_var file_name content)
    set(path "${CMAKE_BINARY_DIR}/kbd_launcher_deps_impl/${file_name}")
    file(CONFIGURE OUTPUT "${path}" CONTENT "${content}" @ONLY)
    set(${out_var} "${path}" PARENT_SCOPE)
endfunction()

# static C dependency with the shared C settings
function(kbd_launcher_add_c_dependency name)
    add_library(${name} STATIC ${ARGN})
    set_target_properties(${name} PROPERTIES
        C_STANDARD 11
        C_STANDARD_REQUIRED ON
        C_EXTENSIONS OFF
    )
endfunction()

include("${CMAKE_CURRENT_LIST_DIR}/dep_fmt.cmake")
include("${CMAKE_CURRENT_LIST_DIR}/dep_rapidyaml.cmake")
include("${CMAKE_CURRENT_LIST_DIR}/dep_minizip_ng.cmake")

if(KBD_LAUNCHER_BUILD_TESTS)
    include("${CMAKE_CURRENT_LIST_DIR}/dep_catch2.cmake")
endif()
