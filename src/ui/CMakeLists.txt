# scoped to src/ui: AUTOMOC and Qt policies stay away from the Qt-free modules
qt_standard_project_setup(REQUIRES 6.9)

# testable files compile into the test binary directly, see test/CMakeLists.txt
qt_add_executable(kbd_launcher
    app.cpp
    clipboard.cpp
    image_provider.cpp
    key_filter.cpp
    keys.cpp
    main.cpp
    menu_place.cpp
    result_rows.cpp
)
set_target_properties(kbd_launcher PROPERTIES OUTPUT_NAME kbd-launcher)

# QML type names must start with an uppercase letter, snake_case files get theirs explicitly
set_source_files_properties(qml/main.qml PROPERTIES QT_QML_SOURCE_TYPENAME Main)
set_source_files_properties(qml/section_header.qml PROPERTIES QT_QML_SOURCE_TYPENAME SectionHeader)
set_source_files_properties(qml/diagnostic_row.qml PROPERTIES QT_QML_SOURCE_TYPENAME DiagnosticRow)
set_source_files_properties(qml/list_row.qml PROPERTIES QT_QML_SOURCE_TYPENAME ListRow)
set_source_files_properties(qml/grid_row.qml PROPERTIES QT_QML_SOURCE_TYPENAME GridRow)
set_source_files_properties(qml/key_cap.qml PROPERTIES QT_QML_SOURCE_TYPENAME KeyCap)
set_source_files_properties(qml/footer.qml PROPERTIES QT_QML_SOURCE_TYPENAME Footer)
set_source_files_properties(qml/action_menu.qml PROPERTIES QT_QML_SOURCE_TYPENAME ActionMenu)
set_source_files_properties(qml/full_text.qml PROPERTIES QT_QML_SOURCE_TYPENAME FullText)

qt_add_qml_module(kbd_launcher
    URI kbd_launcher
    VERSION 1.0
    QML_FILES
        qml/main.qml
        qml/section_header.qml
        qml/diagnostic_row.qml
        qml/list_row.qml
        qml/grid_row.qml
        qml/key_cap.qml
        qml/footer.qml
        qml/action_menu.qml
        qml/full_text.qml
    SOURCES
        menu_model.h menu_model.cpp
        query_binder.h query_binder.cpp
        result_model.h result_model.cpp
        theme.h theme.cpp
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
