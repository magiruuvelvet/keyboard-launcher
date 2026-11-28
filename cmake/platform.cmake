# the only place that inspects CMAKE_SYSTEM_NAME

set(KBD_LAUNCHER_PLATFORM_SYSTEMS LINUX FREEBSD OPENBSD NETBSD DRAGONFLY WINDOWS MACOS)

if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    set(KBD_LAUNCHER_PLATFORM LINUX)
elseif(CMAKE_SYSTEM_NAME STREQUAL "FreeBSD")
    set(KBD_LAUNCHER_PLATFORM FREEBSD)
elseif(CMAKE_SYSTEM_NAME STREQUAL "OpenBSD")
    set(KBD_LAUNCHER_PLATFORM OPENBSD)
elseif(CMAKE_SYSTEM_NAME STREQUAL "NetBSD")
    set(KBD_LAUNCHER_PLATFORM NETBSD)
elseif(CMAKE_SYSTEM_NAME STREQUAL "DragonFly")
    set(KBD_LAUNCHER_PLATFORM DRAGONFLY)
elseif(CMAKE_SYSTEM_NAME STREQUAL "Windows")
    set(KBD_LAUNCHER_PLATFORM WINDOWS)
elseif(CMAKE_SYSTEM_NAME STREQUAL "Darwin")
    set(KBD_LAUNCHER_PLATFORM MACOS)
else()
    message(FATAL_ERROR "kbd-launcher: unsupported system '${CMAKE_SYSTEM_NAME}'")
endif()

string(TOLOWER "${KBD_LAUNCHER_PLATFORM}" KBD_LAUNCHER_PLATFORM_ID)

set(KBD_LAUNCHER_PLATFORM_BSD 0)
if(KBD_LAUNCHER_PLATFORM MATCHES "^(FREEBSD|OPENBSD|NETBSD|DRAGONFLY)$")
    set(KBD_LAUNCHER_PLATFORM_BSD 1)
endif()

set(KBD_LAUNCHER_PLATFORM_POSIX 0)
if(KBD_LAUNCHER_PLATFORM STREQUAL "LINUX" OR KBD_LAUNCHER_PLATFORM STREQUAL "MACOS" OR KBD_LAUNCHER_PLATFORM_BSD)
    set(KBD_LAUNCHER_PLATFORM_POSIX 1)
endif()

add_library(kbd_launcher_platform INTERFACE)
target_compile_definitions(kbd_launcher_platform INTERFACE KBD_LAUNCHER_PLATFORM_${KBD_LAUNCHER_PLATFORM})

if(KBD_LAUNCHER_PLATFORM_BSD)
    target_compile_definitions(kbd_launcher_platform INTERFACE KBD_LAUNCHER_PLATFORM_BSD)
endif()

if(KBD_LAUNCHER_PLATFORM_POSIX)
    target_compile_definitions(kbd_launcher_platform INTERFACE KBD_LAUNCHER_PLATFORM_POSIX)
endif()

# usage: kbd_launcher_platform_sources(<out_var> <module> [WHEN <option> | UNLESS <option>]
#                                      [ALL <files...>] [POSIX <files...>] [BSD <files...>]
#                                      LINUX <files...> FREEBSD <files...> ...)
# a file shared by several systems is listed under each of them, under POSIX or BSD when every
# system of that group takes it, or under ALL when every system does. a module chosen by a
# build option as much as by the system takes one call per value: WHEN applies the call only
# while the option is on and UNLESS only while it's off, and a call that doesn't apply yields
# no files and records nothing. a module without files for the current system is recorded and
# reported by kbd_launcher_platform_check()
function(kbd_launcher_platform_sources out_var module)
    cmake_parse_arguments(PARSE_ARGV 2 arg "" "WHEN;UNLESS" "ALL;POSIX;BSD;${KBD_LAUNCHER_PLATFORM_SYSTEMS}")
    if(arg_UNPARSED_ARGUMENTS)
        message(FATAL_ERROR "kbd_launcher_platform_sources(${module}): unexpected arguments '${arg_UNPARSED_ARGUMENTS}'")
    endif()
    if(DEFINED arg_WHEN AND DEFINED arg_UNLESS)
        message(FATAL_ERROR "kbd_launcher_platform_sources(${module}): WHEN and UNLESS exclude each other")
    endif()
    set(applies TRUE)
    if(DEFINED arg_WHEN OR DEFINED arg_UNLESS)
        set(option "${arg_WHEN}${arg_UNLESS}")
        if(NOT DEFINED "${option}")
            message(FATAL_ERROR "kbd_launcher_platform_sources(${module}): the option ${option} isn't defined")
        endif()
        # not named "on", which if() would read as the constant
        set(option_value FALSE)
        if(${option})
            set(option_value TRUE)
        endif()
        if((DEFINED arg_WHEN AND NOT option_value) OR (DEFINED arg_UNLESS AND option_value))
            set(applies FALSE)
        endif()
    endif()
    if(NOT applies)
        set(${out_var} "" PARENT_SCOPE)
        return()
    endif()
    set(sources ${arg_ALL} ${arg_${KBD_LAUNCHER_PLATFORM}})
    if(KBD_LAUNCHER_PLATFORM_POSIX)
        list(APPEND sources ${arg_POSIX})
    endif()
    if(KBD_LAUNCHER_PLATFORM_BSD)
        list(APPEND sources ${arg_BSD})
    endif()
    list(REMOVE_DUPLICATES sources)
    if(NOT sources)
        set_property(GLOBAL APPEND PROPERTY KBD_LAUNCHER_MISSING_PLATFORM_MODULES "${module}")
    endif()
    set(${out_var} "${sources}" PARENT_SCOPE)
endfunction()

# called once after every target is defined, which lists all missing modules at once
function(kbd_launcher_platform_check)
    get_property(missing GLOBAL PROPERTY KBD_LAUNCHER_MISSING_PLATFORM_MODULES)
    if(missing)
        list(JOIN missing ", " missing_text)
        message(FATAL_ERROR "kbd-launcher: ${CMAKE_SYSTEM_NAME} is detected but not ported yet; missing platform-bound modules: ${missing_text}")
    endif()
endfunction()
