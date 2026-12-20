# the text of --print-example-config: a header, then the instance snippets of every plugin that is
# built, ordered by rank. registering from the plugin's own CMakeLists.txt leaves plugins that are
# not built out of the text. ranks: mpv 10, freerdp 20, dns 30, virsh 40, pass 50, totp 55, kiten 60, unicode 70,
# status-codes 75, uuid 77, icon-lookup 78, desktop-entries 80, builtin 1000. calc takes 5, since it must come before every instance with an
# any trigger
function(kbd_launcher_example_snippet rank file)
    if(NOT rank MATCHES "^[0-9]+$" OR rank GREATER 9999)
        message(FATAL_ERROR "kbd-launcher: example snippet rank '${rank}' is not an integer from 0 to 9999")
    endif()
    # a fixed width lets a string sort order the ranks
    math(EXPR key "10000 + ${rank}")
    cmake_path(ABSOLUTE_PATH file BASE_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}" OUTPUT_VARIABLE path)
    set_property(GLOBAL APPEND PROPERTY KBD_LAUNCHER_EXAMPLE_SNIPPETS "${key}|${path}")
endfunction()

# call after every plugin directory, which adds the generated source to target
function(kbd_launcher_generate_example_config target header)
    get_property(entries GLOBAL PROPERTY KBD_LAUNCHER_EXAMPLE_SNIPPETS)
    list(SORT entries)
    set(files "${header}")
    foreach(entry IN LISTS entries)
        string(REGEX REPLACE "^[0-9]+\\|" "" path "${entry}")
        list(APPEND files "${path}")
    endforeach()

    set(text "")
    foreach(file IN LISTS files)
        file(READ "${file}" content)
        string(APPEND text "${content}")
    endforeach()
    set_property(DIRECTORY "${PROJECT_SOURCE_DIR}" APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS ${files})

    set(delimiter "kbl_example")
    string(FIND "${text}" ")${delimiter}\"" collision)
    if(NOT collision EQUAL -1)
        message(FATAL_ERROR "kbd-launcher: the example configuration contains ')${delimiter}\"', which ends its raw string literal")
    endif()
    # MSVC rejects longer string literals (C2026)
    string(LENGTH "${text}" length)
    if(length GREATER 16000)
        message(FATAL_ERROR "kbd-launcher: the example configuration is ${length} bytes long, the limit of one string literal is 16000")
    endif()

    set(source "${CMAKE_BINARY_DIR}/kbd_launcher_generated/example_config.cpp")
    file(CONFIGURE OUTPUT "${source}" CONTENT [[
#include "core/example_config.h"

std::string_view example_config_text() {
    return R"@delimiter@(@text@)@delimiter@";
}
]] @ONLY)
    target_sources(${target} PRIVATE "${source}")
endfunction()
