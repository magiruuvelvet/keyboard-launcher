find_package(Qt6 6.9 REQUIRED COMPONENTS Gui Qml Quick)

if(KBD_LAUNCHER_X11 AND NOT QT_FEATURE_xcb)
    message(FATAL_ERROR "kbd-launcher: KBD_LAUNCHER_X11 needs a Qt built with the xcb feature; "
        "install Qt's xcb platform support or configure with -DKBD_LAUNCHER_X11=OFF")
endif()

message(STATUS "kbd-launcher: Qt ${Qt6_VERSION}, X11 ${KBD_LAUNCHER_X11}")
