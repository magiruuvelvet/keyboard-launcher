add_library(kbd_launcher_x11 INTERFACE)

if(KBD_LAUNCHER_X11)
    # QNativeInterface::QX11Application only exists in a Qt built with xcb
    if(NOT QT_FEATURE_xcb)
        message(FATAL_ERROR "kbd-launcher: KBD_LAUNCHER_X11 needs a Qt built with the xcb feature; "
            "install Qt's xcb platform support or configure with -DKBD_LAUNCHER_X11=OFF")
    endif()

    find_package(PkgConfig REQUIRED)
    pkg_check_modules(XCB REQUIRED IMPORTED_TARGET xcb)

    target_link_libraries(kbd_launcher_x11 INTERFACE PkgConfig::XCB)
    target_compile_definitions(kbd_launcher_x11 INTERFACE KBD_LAUNCHER_X11)

    message(STATUS "kbd-launcher: X11 activation on, xcb ${XCB_VERSION}")
else()
    message(STATUS "kbd-launcher: X11 activation off")
endif()
