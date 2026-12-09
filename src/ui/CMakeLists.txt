# scoped to src/ui: AUTOMOC and Qt policies stay away from the Qt-free modules
qt_standard_project_setup(REQUIRES 6.9)

# testable files compile into the test binary directly, see test/CMakeLists.txt
qt_add_executable(kbd_launcher
    app.cpp
    clipboard.cpp
    key_filter.cpp
    main.cpp
)
set_target_properties(kbd_launcher PROPERTIES OUTPUT_NAME kbd-launcher)

# QML type names must start with an uppercase letter; snake_case files get theirs explicitly
set_source_files_properties(qml/main.qml PROPERTIES QT_QML_SOURCE_TYPENAME Main)

qt_add_qml_module(kbd_launcher
    URI kbd_launcher
    VERSION 1.0
    QML_FILES
        qml/main.qml
)

target_include_directories(kbd_launcher PRIVATE "${PROJECT_SOURCE_DIR}/src")
target_link_libraries(kbd_launcher PRIVATE
    kbd_launcher_first_party
    kbd_launcher_core
    kbd_launcher_builtin
    Qt6::Gui
    Qt6::Qml
    Qt6::Quick
)

if(KBD_LAUNCHER_X11)
    target_compile_definitions(kbd_launcher PRIVATE KBD_LAUNCHER_X11)
endif()
