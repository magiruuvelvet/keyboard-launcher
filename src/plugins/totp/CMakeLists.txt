add_library(kbd_launcher_totp_core STATIC
    totp_db.cpp
    totp_otp.cpp
    totp_secret.cpp
    totp_sha1.cpp
    totp_uri.cpp
    "${PROJECT_SOURCE_DIR}/src/core/utf8.cpp"
)

set_target_properties(kbd_launcher_totp_core PROPERTIES POSITION_INDEPENDENT_CODE ON)
target_include_directories(kbd_launcher_totp_core PUBLIC "${PROJECT_SOURCE_DIR}/src")
target_link_libraries(kbd_launcher_totp_core
    PUBLIC
        PkgConfig::SODIUM
        kbd_launcher_plugin_file
    PRIVATE
        kbd_launcher_first_party
)

add_library(kbd_launcher_plugin_totp MODULE
    totp.cpp
)

set_target_properties(kbd_launcher_plugin_totp PROPERTIES
    PREFIX ""
    OUTPUT_NAME totp
)

find_package(Threads REQUIRED)

target_link_libraries(kbd_launcher_plugin_totp PRIVATE
    kbd_launcher_first_party
    kbd_launcher_totp_core
    Threads::Threads
)

kbd_launcher_example_snippet(55 example.yaml)
