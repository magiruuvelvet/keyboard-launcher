add_library(kbd_launcher_core STATIC
    probe.cpp
)
# src/ is the include root: "core/…", "ui/…"
target_include_directories(kbd_launcher_core PUBLIC "${PROJECT_SOURCE_DIR}/src")
target_link_libraries(kbd_launcher_core PRIVATE
    kbd_launcher_first_party
    kbd_launcher_pcre2
)
