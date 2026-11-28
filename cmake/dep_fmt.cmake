kbd_launcher_require_submodule(fmt)

set(FMT_DOC OFF)
set(FMT_INSTALL OFF)
set(FMT_TEST OFF)
set(FMT_FUZZ OFF)
set(FMT_MODULE OFF)
set(FMT_OS OFF)

add_subdirectory("${KBD_LAUNCHER_LIBS_DIR}/fmt" "${CMAKE_BINARY_DIR}/libs/fmt" EXCLUDE_FROM_ALL SYSTEM)

target_link_libraries(fmt PRIVATE kbd_launcher_no_exceptions)
target_compile_definitions(fmt PUBLIC
    FMT_USE_EXCEPTIONS=0
    FMT_USE_LOCALE=0
)
