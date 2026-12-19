# libkiten installs neither a CMake package nor a pkg-config module, which leaves a header and
# library lookup with the AUTO, ON and OFF semantics of kbd_launcher_feature_pkg. when it succeeds,
# the imported target kbd_launcher_kiten exists
string(TOUPPER "${KBD_LAUNCHER_PLUGIN_KITEN}" _kbd_launcher_kiten_mode)
if(NOT _kbd_launcher_kiten_mode MATCHES "^(AUTO|ON|OFF)$")
    message(FATAL_ERROR "kbd-launcher: KBD_LAUNCHER_PLUGIN_KITEN is '${KBD_LAUNCHER_PLUGIN_KITEN}', expected AUTO, ON or OFF")
endif()

set(KBD_LAUNCHER_BUILD_PLUGIN_KITEN FALSE)

if(_kbd_launcher_kiten_mode STREQUAL "OFF")
    message(STATUS "kbd-launcher: kiten plugin off (KBD_LAUNCHER_PLUGIN_KITEN=OFF)")
else()
    find_path(KBD_LAUNCHER_KITEN_INCLUDE_DIR libkiten/dictionarymanager.h)
    find_library(KBD_LAUNCHER_KITEN_LIBRARY kiten)

    if(KBD_LAUNCHER_KITEN_INCLUDE_DIR AND KBD_LAUNCHER_KITEN_LIBRARY)
        find_package(Qt6 6.9 REQUIRED COMPONENTS Core)
        add_library(kbd_launcher_kiten UNKNOWN IMPORTED)
        set_target_properties(kbd_launcher_kiten PROPERTIES
            IMPORTED_LOCATION "${KBD_LAUNCHER_KITEN_LIBRARY}"
            INTERFACE_INCLUDE_DIRECTORIES "${KBD_LAUNCHER_KITEN_INCLUDE_DIR}"
        )
        # libkiten's headers take QString, QStringList and QList throughout
        target_link_libraries(kbd_launcher_kiten INTERFACE Qt6::Core)

        # fix for when kiten_export.h is not found and this file is used as fallback
        set(_kbd_launcher_kiten_export "installed")
        if(NOT EXISTS "${KBD_LAUNCHER_KITEN_INCLUDE_DIR}/libkiten/kiten_export.h")
            set_property(TARGET kbd_launcher_kiten APPEND PROPERTY
                INTERFACE_INCLUDE_DIRECTORIES "${CMAKE_CURRENT_SOURCE_DIR}/src/plugins/kiten/compat")
            set(_kbd_launcher_kiten_export "fallback")
        endif()

        message(STATUS "kbd-launcher: kiten plugin on (${KBD_LAUNCHER_KITEN_LIBRARY}, ${_kbd_launcher_kiten_export} kiten_export.h)")
        unset(_kbd_launcher_kiten_export)
        set(KBD_LAUNCHER_BUILD_PLUGIN_KITEN TRUE)
    elseif(_kbd_launcher_kiten_mode STREQUAL "ON")
        message(FATAL_ERROR "kbd-launcher: KBD_LAUNCHER_PLUGIN_KITEN is ON, but libkiten/dictionarymanager.h "
            "or the kiten library was not found")
    else()
        message(STATUS "kbd-launcher: kiten plugin off (libkiten not found)")
    endif()
endif()

unset(_kbd_launcher_kiten_mode)
