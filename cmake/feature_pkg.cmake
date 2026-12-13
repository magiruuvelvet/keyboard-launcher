# decides an optional feature built on pkg-config modules from an AUTO, ON or OFF cache option.
# AUTO follows the pkg-config outcome, ON fails the configure step when the lookup fails, OFF skips
# the lookup. out_var is set to TRUE or FALSE in the caller's scope. when TRUE, the imported target
# PkgConfig::<prefix> exists in the caller's directory and below
function(kbd_launcher_feature_pkg out_var option feature prefix)
    string(TOUPPER "${${option}}" mode)
    if(NOT mode MATCHES "^(AUTO|ON|OFF)$")
        message(FATAL_ERROR "kbd-launcher: ${option} is '${${option}}', expected AUTO, ON or OFF")
    endif()

    set(${out_var} FALSE PARENT_SCOPE)
    if(mode STREQUAL "OFF")
        message(STATUS "kbd-launcher: ${feature} off (${option}=OFF)")
        return()
    endif()

    if(mode STREQUAL "ON")
        find_package(PkgConfig REQUIRED)
        pkg_check_modules(${prefix} REQUIRED IMPORTED_TARGET ${ARGN})
    else()
        find_package(PkgConfig QUIET)
        if(PKG_CONFIG_FOUND)
            pkg_check_modules(${prefix} QUIET IMPORTED_TARGET ${ARGN})
        endif()
    endif()

    list(JOIN ARGN ", " modules)
    if(${prefix}_FOUND)
        # pkg-config sets <prefix>_VERSION for a single module, <prefix>_<module>_VERSION for several
        set(versions "")
        foreach(module IN LISTS ARGN)
            if(NOT "${${prefix}_${module}_VERSION}" STREQUAL "")
                list(APPEND versions "${module} ${${prefix}_${module}_VERSION}")
            else()
                list(APPEND versions "${module} ${${prefix}_VERSION}")
            endif()
        endforeach()
        list(JOIN versions ", " versions)
        message(STATUS "kbd-launcher: ${feature} on (${versions})")
        set(${out_var} TRUE PARENT_SCOPE)
    else()
        message(STATUS "kbd-launcher: ${feature} off (${modules} not found through pkg-config)")
    endif()
endfunction()
