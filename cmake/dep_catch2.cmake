kbd_launcher_require_submodule(Catch2)

set(CATCH_INSTALL_DOCS OFF)
set(CATCH_INSTALL_EXTRAS OFF)
set(CATCH_DEVELOPMENT_BUILD OFF)
set(CATCH_CONFIG_DISABLE_EXCEPTIONS ON)

add_subdirectory("${KBD_LAUNCHER_LIBS_DIR}/Catch2" "${CMAKE_BINARY_DIR}/libs/Catch2" EXCLUDE_FROM_ALL SYSTEM)

target_link_libraries(Catch2 PRIVATE kbd_launcher_no_exceptions)
target_link_libraries(Catch2WithMain PRIVATE kbd_launcher_no_exceptions)
