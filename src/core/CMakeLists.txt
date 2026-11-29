kbd_launcher_platform_sources(core_platform_sources core
    LINUX paths_posix.cpp env_posix.cpp
    BSD paths_posix.cpp env_posix.cpp
)

add_library(kbd_launcher_core STATIC
    config.cpp
    config_yaml.cpp
    env.cpp
    log.cpp
    paths.cpp
    trigger.cpp
    utf8.cpp
    ${core_platform_sources}
)
# src/ is the include root: "core/…", "ui/…"
target_include_directories(kbd_launcher_core PUBLIC "${PROJECT_SOURCE_DIR}/src")
target_link_libraries(kbd_launcher_core
    PUBLIC
        fmt::fmt
    PRIVATE
        kbd_launcher_first_party
        kbd_launcher_pcre2
        ryml
)
