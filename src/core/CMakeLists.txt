kbd_launcher_platform_sources(core_platform_sources core
    LINUX paths_posix.cpp env_posix.cpp
    BSD paths_posix.cpp env_posix.cpp
)
kbd_launcher_platform_sources(plugin_loader_sources plugin_loader
    POSIX plugin_loader_posix.cpp
)
kbd_launcher_platform_sources(spawn_sources spawn
    POSIX spawn_posix.cpp
)
kbd_launcher_platform_sources(open_sources open
    LINUX spawn_open_xdg.cpp
    BSD spawn_open_xdg.cpp
)

find_package(Threads REQUIRED)

kbd_launcher_platform_sources(wake_sources wake
    LINUX wake_linux.cpp
    BSD wake_pipe.cpp
)
kbd_launcher_platform_sources(nondumpable_sources nondumpable WHEN KBD_LAUNCHER_NONDUMPABLE
    LINUX nondumpable_linux.cpp
    FREEBSD nondumpable_freebsd.cpp
)
kbd_launcher_platform_sources(ipc_sources ipc
    LINUX ipc_posix.cpp ipc_peer_linux.cpp lock_posix.cpp
    BSD ipc_posix.cpp ipc_peer_getpeereid.cpp lock_posix.cpp
)

add_library(kbd_launcher_core STATIC
    catalog.cpp
    config.cpp
    config_yaml.cpp
    diagnostics.cpp
    env.cpp
    filter.cpp
    fold.cpp
    host.cpp
    i18n.cpp
    instance.cpp
    ipc.cpp
    log.cpp
    paths.cpp
    plugin_loader.cpp
    privileged.cpp
    results.cpp
    secret.cpp
    selection.cpp
    str.cpp
    trigger.cpp
    utf8.cpp
    ${core_platform_sources}
    ${plugin_loader_sources}
    ${spawn_sources}
    ${open_sources}
    ${wake_sources}
    ${ipc_sources}
    ${nondumpable_sources}
)

if(KBD_LAUNCHER_NONDUMPABLE)
    target_compile_definitions(kbd_launcher_core PUBLIC KBD_LAUNCHER_NONDUMPABLE)
endif()

# src/ is the include root: "core/…", "ui/…"
target_include_directories(kbd_launcher_core PUBLIC "${PROJECT_SOURCE_DIR}/src")
target_link_libraries(kbd_launcher_core
    PUBLIC
        Threads::Threads
        fmt::fmt
    PRIVATE
        ${CMAKE_DL_LIBS}
        kbd_launcher_first_party
        kbd_launcher_pcre2
        PkgConfig::ICU
        ryml
)

target_compile_definitions(kbd_launcher_core PRIVATE U_SHOW_CPLUSPLUS_API=0)
